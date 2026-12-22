#include <Windows.h>

#include <atomic>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "config.h"
#include "dictionary.h"
#include "scanner_hooks.h"
#include "subtitle_controller.h"
#include "vicehook_api.h"

namespace {

constexpr uint64_t kSentenceStaleMs = 30000;
constexpr uint64_t kEmitterActiveWindowMs = 500;

void read_receiver_states(uint64_t now_ms, bool& out_fe_on, bool& out_pos_on) {
    const uint64_t last_fe = copsub::ScannerHooks::last_fe_active_ms();
    const uint64_t last_pos = copsub::ScannerHooks::last_pos_active_ms();
    out_fe_on = (last_fe != 0 && now_ms >= last_fe && (now_ms - last_fe) <= kEmitterActiveWindowMs);
    out_pos_on = (last_pos != 0 && now_ms >= last_pos && (now_ms - last_pos) <= kEmitterActiveWindowMs);
}

HMODULE g_module = nullptr;
copsub::ViceHookApi g_vh;
std::atomic<bool> g_stopping{false};
std::atomic<bool> g_unloaded{false};

std::filesystem::path g_plugin_dir;
std::filesystem::path g_log_path;
std::mutex g_log_mu;
bool g_debug_log = true;

void write_log(const std::string& msg) {
    const std::string line = "[cop-scanner-subtitles] " + msg;
    if (g_vh.logLine) {
        g_vh.logLine(line.c_str());
    }
    if (!g_debug_log || g_log_path.empty()) return;

    std::lock_guard<std::mutex> lock(g_log_mu);
    std::ofstream out(g_log_path, std::ios::app | std::ios::binary);
    if (!out) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char ts[32];
    std::snprintf(ts, sizeof(ts), "[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    out << ts << msg << "\r\n";
}

std::string format_hex64(uint64_t v) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "0x%016llX", static_cast<unsigned long long>(v));
    return std::string(buf);
}

std::string to_upper_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    return out;
}

copsub::SpeakerRole role_from_voice_name(std::string_view voice_name) {
    if (voice_name.empty()) return copsub::SpeakerRole::Default;
    const std::string up = to_upper_ascii(voice_name);
    if (up.find("DISPATCH") != std::string::npos) return copsub::SpeakerRole::Dispatch;
    if (up.find("HELI") != std::string::npos || up.find("AIR") != std::string::npos) {
        return copsub::SpeakerRole::Heli;
    }
    if (up.find("COP") != std::string::npos || up.find("OFFICER") != std::string::npos ||
        up.find("POLICE") != std::string::npos || up.find("SHERIFF") != std::string::npos) {
        return copsub::SpeakerRole::Officer;
    }
    return copsub::SpeakerRole::Default;
}

std::filesystem::path get_module_dir(HMODULE mod) {
    wchar_t buf[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(mod, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return std::filesystem::current_path();
    return std::filesystem::path(buf).parent_path();
}

std::filesystem::path resolve_asset_path(const std::filesystem::path& plugin_dir,
                                         const std::string& name) {
    const std::filesystem::path p(name);
    if (p.is_absolute()) return p;
    const std::filesystem::path direct = plugin_dir / p;
    if (std::filesystem::exists(direct)) return direct;
    const std::filesystem::path sub = plugin_dir / L"cop-scanner-subtitles" / p;
    if (std::filesystem::exists(sub)) return sub;
    return direct;
}

const std::string& prefix_for_role(const copsub::ModConfig& cfg, copsub::SpeakerRole role) {
    switch (role) {
        case copsub::SpeakerRole::Dispatch: return cfg.prefix_dispatch;
        case copsub::SpeakerRole::Officer: return cfg.prefix_officer;
        case copsub::SpeakerRole::Heli: return cfg.prefix_heli;
        case copsub::SpeakerRole::Default:
        default: return cfg.prefix_default;
    }
}

struct AppendedDetail {
    uint32_t voice_hash = 0;
    uint64_t sound_hash = 0;
    uint32_t delay_ms = 0;
    uint32_t bus_mode = 0;
    uint32_t channel = 0;
    std::string voice_name;
    std::string phrase_str;
    std::string english_text;
};

struct PendingSentence {
    std::vector<copsub::PhraseEntry> phrases;
    std::vector<AppendedDetail> appended;
    uint64_t last_seen_ms = 0;
};

std::string join_english_text(const std::vector<AppendedDetail>& appended) {
    std::string out;
    for (const auto& d : appended) {
        if (d.english_text.empty()) continue;
        if (!out.empty()) out.push_back(' ');
        out += d.english_text;
    }
    return out;
}

void on_unload() {
    if (g_unloaded.exchange(true)) return;
    g_stopping.store(true, std::memory_order_release);
    copsub::ScannerHooks::uninstall();
    write_log("unloaded cleanly");
}

void script_main() {
    g_plugin_dir = get_module_dir(g_module);
    const auto ini_path = resolve_asset_path(g_plugin_dir, "cop-scanner-subtitles.ini");
    const copsub::ModConfig cfg = copsub::load_config_file(ini_path);
    g_debug_log = cfg.debug_log;
    g_log_path = g_plugin_dir / L"cop-scanner-subtitles.log";

    if (g_debug_log) {
        std::lock_guard<std::mutex> lock(g_log_mu);
        std::ofstream reset(g_log_path, std::ios::trunc | std::ios::binary);
    }

    write_log("startup v1.0.1; ini=" + ini_path.string());

    if (!cfg.enabled) {
        write_log("disabled via cop-scanner-subtitles.ini (enabled=false)");
        return;
    }

    if (!g_vh.ready_for_subtitles()) {
        write_log("WARN: ViceHook subtitle exports missing; capture/logging only");
    }

    copsub::ScannerDictionary dict;
    const auto dict_path = resolve_asset_path(g_plugin_dir, cfg.dictionary_file);
    std::string dict_err;
    if (dict.load_from_file(dict_path, &dict_err)) {
        char buf[288];
        std::snprintf(buf, sizeof(buf),
                      "dictionary loaded: lang=%s passthrough=%d voices=%zu exact=%zu templates=%zu slot_groups=%zu phrases=%zu sentences=%zu (%s)",
                      dict.language().c_str(), dict.is_passthrough() ? 1 : 0,
                      dict.voice_count(), dict.exact_count(), dict.template_count(),
                      dict.slot_group_count(), dict.phrase_count(), dict.sentence_count(),
                      dict_path.string().c_str());
        write_log(buf);
    } else {
        write_log("WARN: dictionary load failed (" + dict_path.string() + "): " + dict_err);
    }

    uintptr_t game_base = 0;
    for (int i = 0; i < 60 && !g_stopping.load(std::memory_order_relaxed); ++i) {
        game_base = g_vh.getGameBase ? static_cast<uintptr_t>(g_vh.getGameBase()) : 0;
        if (game_base != 0) break;
        g_vh.scriptWait(250);
    }
    if (g_stopping.load(std::memory_order_relaxed)) return;

    if (game_base == 0) {
        write_log("ERROR: getGameBase() returned 0; hooks not installed");
        return;
    }

    {
        char buf[128];
        char build_buf[64] = "unknown";
        if (g_vh.getGameBuildName) {
            g_vh.getGameBuildName(build_buf, static_cast<int>(sizeof(build_buf)));
        }
        std::snprintf(buf, sizeof(buf), "game base=0x%llX build=%s",
                      static_cast<unsigned long long>(game_base),
                      build_buf);
        write_log(buf);
    }

    const auto hook_report = copsub::ScannerHooks::install(game_base);
    write_log("hooks: " + hook_report.summary);

    if (!hook_report.resolve_phrase_ok && !hook_report.start_playback_ok) {
        write_log("ERROR: neither ResolvePhrase nor StartPlayback hooked; idling");
        return;
    }

    copsub::SubtitleBackend backend;
    backend.show_subtitle = [](const char* text, int32_t duration_ms) -> uint32_t {
        const uint32_t handle = g_vh.hudSubtitle ? g_vh.hudSubtitle(text, duration_ms) : 0;
        if (g_debug_log) {
            write_log("HUD_SHOW handle=" + std::to_string(handle) +
                      " dur=" + std::to_string(duration_ms) +
                      "ms text=\"" + (text ? text : "") + "\"");
        }
        return handle;
    };
    backend.clear_subtitle = [](uint32_t handle) -> int {
        const int ret = g_vh.hudSubtitleClear ? g_vh.hudSubtitleClear(handle) : 0;
        if (g_debug_log) {
            write_log("HUD_CLEAR handle=" + std::to_string(handle) +
                      " ret=" + std::to_string(ret));
        }
        return ret;
    };
    backend.get_subtitle_count = []() -> int {
        const int count = g_vh.hudSubtitleCount ? g_vh.hudSubtitleCount() : 0;
        if (g_debug_log && count > 0) {
            static uint64_t last_log_ms = 0;
            const uint64_t t = GetTickCount64();
            if (last_log_ms == 0 || (t - last_log_ms) >= 1000) {
                last_log_ms = t;
                write_log("HUD_COUNT=" + std::to_string(count));
            }
        }
        return count;
    };
    backend.is_scripted_conversation_playing = []() -> bool {
        const bool busy = g_vh.is_cutscene_playing();
        if (g_debug_log && busy) {
            static uint64_t last_log_ms = 0;
            const uint64_t t = GetTickCount64();
            if (last_log_ms == 0 || (t - last_log_ms) >= 1000) {
                last_log_ms = t;
                write_log("OFFICIAL_BUSY cutscene=1");
            }
        }
        return busy;
    };
    backend.is_audible = [cfg](uint8_t route_mask) -> bool {
        if (!cfg.only_when_audible || !copsub::ScannerHooks::is_emitter_hook_active()) {
            return true;
        }
        bool fe_on = false;
        bool pos_on = false;
        read_receiver_states(GetTickCount64(), fe_on, pos_on);
        const bool audible =
            ((route_mask & copsub::kRouteFe) != 0 && fe_on) ||
            (cfg.include_nearby_npc_radio && (route_mask & copsub::kRoutePos) != 0 && pos_on);
        if (g_debug_log && !audible) {
            write_log("AUDIBLE_BLOCK route=" + std::to_string(route_mask) +
                      " fe=" + (fe_on ? "1" : "0") +
                      " pos=" + (pos_on ? "1" : "0"));
        }
        return audible;
    };

    copsub::SubtitleController subtitles(cfg, std::move(backend));
    std::unordered_map<uintptr_t, PendingSentence> active_sentences;
    std::unordered_map<uint64_t, std::string> sound_strings;
    std::unordered_map<uint32_t, std::string> ctx_strings;
    std::vector<copsub::ScannerEvent> events;
    events.reserve(128);
    uint64_t last_prune_ms = GetTickCount64();
    bool dumped_table = false;
    bool dumped_heli_table = false;

    while (!g_stopping.load(std::memory_order_relaxed)) {
        const uint64_t now_ms = GetTickCount64();

        events.clear();
        copsub::ScannerHooks::drain_events(events);
        const uint32_t dropped = copsub::ScannerHooks::take_dropped_count();
        if (dropped > 0) {
            write_log("WARN: dropped " + std::to_string(dropped) + " scanner event(s) due to ring overflow");
        }

        for (const auto& ev : events) {
            if (ev.kind == copsub::ScannerEventKind::SpeechContextResolved) {
                if (ev.sound_hash != 0 && ev.text_a[0] != '\0') {
                    sound_strings[ev.sound_hash] = ev.text_a;
                }
                if (ev.ctx_hash != 0 && ev.text_a[0] != '\0') {
                    ctx_strings[ev.ctx_hash] = ev.text_a;
                }
                if (cfg.debug_log) {
                    std::ostringstream ss;
                    ss << "CTX ctx=" << copsub::ScannerDictionary::format_hex(ev.ctx_hash)
                       << " sound=" << format_hex64(ev.sound_hash)
                       << " str=\"" << ev.text_a << "\""
                       << " table_cap=" << ev.table_cap;
                    write_log(ss.str());
                }
            } else if (ev.kind == copsub::ScannerEventKind::PhraseResolved) {
                auto& entry = active_sentences[ev.sentence];
                entry.last_seen_ms = ev.timestamp_ms;
                copsub::PhraseEntry pe{};
                pe.voice_hash = ev.voice_id != 0 ? ev.voice_id : ev.node_field18;
                pe.context_hash = ev.ctx_hash;
                pe.category = ev.ctx_category;
                pe.flags = ev.node_field4c;
                entry.phrases.push_back(pe);
            } else if (ev.kind == copsub::ScannerEventKind::PhraseAppended) {
                auto& entry = active_sentences[ev.sentence];
                entry.last_seen_ms = ev.timestamp_ms;
                AppendedDetail d{};
                d.voice_hash = ev.voice_id;
                d.sound_hash = ev.sound_hash;
                d.delay_ms = ev.delay_ms;
                d.bus_mode = ev.bus_mode;
                d.channel = ev.channel;
                d.voice_name = ev.text_b;
                d.phrase_str = ev.text_a;
                const auto sit = sound_strings.find(ev.sound_hash);
                if (sit != sound_strings.end()) {
                    d.english_text = sit->second;
                }
                entry.appended.push_back(std::move(d));
                if (cfg.debug_log) {
                    std::ostringstream ss;
                    ss << "APPEND sentence=0x" << std::hex << std::uppercase << ev.sentence
                       << std::dec << " voice=" << copsub::ScannerDictionary::format_hex(ev.voice_id)
                       << "(\"" << ev.text_b << "\")"
                       << " sound=" << format_hex64(ev.sound_hash)
                       << " str=\"" << ev.text_a << "\""
                       << " delay=" << ev.delay_ms;
                    write_log(ss.str());
                }
            } else if (ev.kind == copsub::ScannerEventKind::PlaybackStarted) {
                auto it = active_sentences.find(ev.sentence);
                std::vector<copsub::PhraseEntry> phrases;
                std::vector<AppendedDetail> appended;
                if (it != active_sentences.end()) {
                    phrases = std::move(it->second.phrases);
                    appended = std::move(it->second.appended);
                    active_sentences.erase(it);
                }

                if (phrases.empty() && appended.empty()) {
                    continue;
                }

                uint32_t role_voice = 0;
                std::string voice_name;
                if (!appended.empty()) {
                    role_voice = appended.front().voice_hash;
                    voice_name = appended.front().voice_name;
                } else if (!phrases.empty()) {
                    role_voice = phrases.front().voice_hash;
                }

                const std::string en_full = join_english_text(appended);

                const bool feeds_fe = (ev.channel == 0) || (ev.bus_mode == 2);
                const bool feeds_pos = (ev.channel != 0);
                const uint8_t route_mask = static_cast<uint8_t>(
                    (feeds_fe ? copsub::kRouteFe : 0u) |
                    (feeds_pos ? copsub::kRoutePos : 0u));

                bool live_fe_on = false;
                bool live_pos_on = false;
                read_receiver_states(now_ms, live_fe_on, live_pos_on);
                const bool audible_now =
                    ((route_mask & copsub::kRouteFe) != 0 && live_fe_on) ||
                    (cfg.include_nearby_npc_radio && (route_mask & copsub::kRoutePos) != 0 && live_pos_on);

                if (cfg.debug_log) {
                    std::ostringstream ss;
                    ss << "PLAY sentence=0x" << std::hex << std::uppercase << ev.sentence
                       << std::dec << " prev=" << ev.prev_state << " new=" << ev.new_state
                       << " slot=" << ev.slot
                       << " bus=" << ev.bus_mode << " ch=" << ev.channel
                       << " fe=" << (live_fe_on ? 1 : 0) << " pos=" << (live_pos_on ? 1 : 0)
                       << " voice=" << copsub::ScannerDictionary::format_hex(role_voice)
                       << "(\"" << voice_name << "\")"
                       << " EN=\"" << en_full << "\""
                       << " phrases=[";
                    for (size_t i = 0; i < phrases.size(); ++i) {
                        if (i > 0) ss << ", ";
                        const auto& p = phrases[i];
                        ss << "{ctx=" << copsub::ScannerDictionary::format_hex(p.context_hash)
                           << " cat=" << copsub::ScannerDictionary::format_hex(p.category)
                           << " f4c=" << copsub::ScannerDictionary::format_hex(p.flags) << "}";
                    }
                    ss << "]";
                    write_log(ss.str());
                }

                copsub::SpeakerRole role = dict.resolve_role(role_voice);
                if (role == copsub::SpeakerRole::Default) {
                    role = role_from_voice_name(voice_name);
                }

                std::vector<std::string> en_phrases;
                en_phrases.reserve(appended.size());
                for (const auto& d : appended) {
                    if (!d.english_text.empty()) {
                        en_phrases.push_back(d.english_text);
                    }
                }

                std::optional<std::string> translated = dict.translate_english_list(en_phrases);
                if (!translated.has_value()) {
                    translated = dict.translate_sentence(phrases);
                }

                const uint32_t predelay_ms =
                    !appended.empty() ? appended.front().delay_ms
                                      : (!phrases.empty() ? phrases.front().flags : 0);

                if (translated.has_value()) {
                    std::string line;
                    if (cfg.show_speaker_prefix) {
                        const std::string& pfx = prefix_for_role(cfg, role);
                        if (!pfx.empty()) {
                            line = pfx + " ";
                        }
                    }
                    line += *translated;
                    if (cfg.debug_log) {
                        write_log("FR=\"" + line + "\" delay=" + std::to_string(predelay_ms) + "ms");
                        if (cfg.only_when_audible && copsub::ScannerHooks::is_emitter_hook_active() &&
                            !audible_now && predelay_ms == 0) {
                            std::ostringstream ss;
                            ss << "SUPPRESSED_INAUDIBLE bus=" << ev.bus_mode
                               << " ch=" << ev.channel
                               << " fe=" << (live_fe_on ? 1 : 0)
                               << " pos=" << (live_pos_on ? 1 : 0);
                            write_log(ss.str());
                        }
                    }
                    subtitles.submit_delayed(std::move(line), predelay_ms, now_ms, route_mask);
                } else {
                    if (cfg.debug_log) {
                        std::ostringstream ss;
                        ss << "[UNMAPPED] EN=\"" << en_full << "\" count=" << phrases.size();
                        for (const auto& p : phrases) {
                            ss << " " << copsub::ScannerDictionary::format_hex(p.context_hash);
                        }
                        write_log(ss.str());
                    }
                    if (cfg.debug_show_unmapped && (!phrases.empty() || !appended.empty())) {
                        std::string label = en_full;
                        if (label.empty() && !appended.empty() && !appended.front().phrase_str.empty()) {
                            label = appended.front().phrase_str;
                        }
                        if (label.empty() && !phrases.empty()) {
                            const uint32_t first_ctx = phrases.front().context_hash;
                            const auto sit = ctx_strings.find(first_ctx);
                            if (sit != ctx_strings.end() && !sit->second.empty()) {
                                label = sit->second;
                            } else {
                                label = copsub::ScannerDictionary::format_hex(first_ctx);
                            }
                        }
                        subtitles.submit_delayed(prefix_for_role(cfg, role) + " " + label,
                                                 predelay_ms, now_ms, route_mask);
                    }
                }
            } else if (ev.kind == copsub::ScannerEventKind::AllReportsCancelled) {
                active_sentences.clear();
                subtitles.on_cancel_all(now_ms);
                if (cfg.debug_log) {
                    write_log("CANCEL_ALL_REPORTS");
                }
            }
        }

        // One-shot dump of both SpeechScanner tables (Dispatch cap=1024, Heli cap=512)
        if (cfg.debug_log && !dumped_table && copsub::ScannerHooks::has_speech_table()) {
            dumped_table = true;
            const auto dump_path = g_plugin_dir / L"speech-scanner-dump.json";
            if (!std::filesystem::exists(dump_path)) {
                size_t n_entries = 0;
                size_t n_variants = 0;
                if (copsub::ScannerHooks::dump_speech_table_to_file(dump_path, &n_entries, &n_variants)) {
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "dumped speech-scanner-dump.json: entries=%zu variants=%zu",
                                  n_entries, n_variants);
                    write_log(buf);
                } else {
                    write_log("ERROR: failed to dump speech-scanner-dump.json");
                }
            }
        }
        if (cfg.debug_log && !dumped_heli_table && copsub::ScannerHooks::has_heli_table()) {
            dumped_heli_table = true;
            const auto heli_dump_path = g_plugin_dir / L"speech-scanner-dump-heli.json";
            if (!std::filesystem::exists(heli_dump_path)) {
                size_t n_entries = 0;
                size_t n_variants = 0;
                if (copsub::ScannerHooks::dump_heli_table_to_file(heli_dump_path, &n_entries, &n_variants)) {
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "dumped speech-scanner-dump-heli.json: entries=%zu variants=%zu",
                                  n_entries, n_variants);
                    write_log(buf);
                } else {
                    write_log("ERROR: failed to dump speech-scanner-dump-heli.json");
                }
            }
        }

        subtitles.tick(now_ms);

        if (now_ms - last_prune_ms >= 5000) {
            last_prune_ms = now_ms;
            for (auto it = active_sentences.begin(); it != active_sentences.end();) {
                if (now_ms - it->second.last_seen_ms > kSentenceStaleMs) {
                    it = active_sentences.erase(it);
                } else {
                    ++it;
                }
            }
        }

        g_vh.scriptWait(16);
    }

    subtitles.on_cancel_all(GetTickCount64());
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        g_module = hModule;
        g_stopping.store(false, std::memory_order_release);
        g_unloaded.store(false, std::memory_order_release);
        if (g_vh.load()) {
            if (g_vh.unloadHandlerRegister) {
                g_vh.unloadHandlerRegister(hModule, &on_unload);
            }
            g_vh.scriptRegister(hModule, &script_main);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        on_unload();
        if (g_vh.scriptUnregister) {
            g_vh.scriptUnregister(hModule);
        }
    }
    return TRUE;
}
