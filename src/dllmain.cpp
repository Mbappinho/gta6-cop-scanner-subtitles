#include <Windows.h>

#include <atomic>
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

struct PendingSentence {
    std::vector<copsub::PhraseEntry> phrases;
    uint64_t last_seen_ms = 0;
};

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

    // Truncate previous session log when debug logging is enabled
    if (g_debug_log) {
        std::lock_guard<std::mutex> lock(g_log_mu);
        std::ofstream reset(g_log_path, std::ios::trunc | std::ios::binary);
    }

    write_log("startup v0.1.0 (Milestone 1); ini=" + ini_path.string());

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
        char buf[160];
        std::snprintf(buf, sizeof(buf), "dictionary loaded: %zu voices, %zu phrases, %zu sentences (%s)",
                      dict.voice_count(), dict.phrase_count(), dict.sentence_count(), dict_path.string().c_str());
        write_log(buf);
    } else {
        write_log("WARN: dictionary load failed (" + dict_path.string() + "): " + dict_err);
    }

    // Wait briefly for game image base to be published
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
        return g_vh.hudSubtitle ? g_vh.hudSubtitle(text, duration_ms) : 0;
    };
    backend.clear_subtitle = [](uint32_t handle) -> int {
        return g_vh.hudSubtitleClear ? g_vh.hudSubtitleClear(handle) : 0;
    };
    backend.get_subtitle_count = []() -> int {
        return g_vh.hudSubtitleCount ? g_vh.hudSubtitleCount() : 0;
    };
    backend.is_scripted_conversation_playing = []() -> bool {
        return g_vh.is_scripted_conversation_playing();
    };

    copsub::SubtitleController subtitles(cfg, std::move(backend));
    std::unordered_map<uintptr_t, PendingSentence> active_sentences;
    std::vector<copsub::ScannerEvent> events;
    events.reserve(64);
    uint64_t last_prune_ms = GetTickCount64();

    while (!g_stopping.load(std::memory_order_relaxed)) {
        const uint64_t now_ms = GetTickCount64();

        events.clear();
        copsub::ScannerHooks::drain_events(events);
        const uint32_t dropped = copsub::ScannerHooks::take_dropped_count();
        if (dropped > 0) {
            write_log("WARN: dropped " + std::to_string(dropped) + " scanner event(s) due to ring overflow");
        }

        for (const auto& ev : events) {
            if (ev.kind == copsub::ScannerEventKind::PhraseResolved) {
                auto& entry = active_sentences[ev.sentence];
                entry.last_seen_ms = ev.timestamp_ms;
                copsub::PhraseEntry pe{};
                pe.voice_hash = ev.voice_id != 0 ? ev.voice_id : ev.node_field18;
                pe.context_hash = ev.ctx_hash;
                pe.category = ev.ctx_category;
                pe.flags = ev.node_field4c;
                entry.phrases.push_back(pe);
            } else if (ev.kind == copsub::ScannerEventKind::PlaybackStarted) {
                auto it = active_sentences.find(ev.sentence);
                std::vector<copsub::PhraseEntry> phrases;
                if (it != active_sentences.end()) {
                    phrases = std::move(it->second.phrases);
                    active_sentences.erase(it);
                }

                // Log full captured sequence for Milestone 1 verification / Milestone 2 mapping
                if (cfg.debug_log) {
                    std::ostringstream ss;
                    ss << "PLAY sentence=0x" << std::hex << std::uppercase << ev.sentence
                       << std::dec << " prev=" << ev.prev_state << " new=" << ev.new_state
                       << " slot=" << ev.slot << " phrases=[";
                    for (size_t i = 0; i < phrases.size(); ++i) {
                        if (i > 0) ss << ", ";
                        const auto& p = phrases[i];
                        ss << "{voice=" << copsub::ScannerDictionary::format_hex(p.voice_hash)
                           << " ctx=" << copsub::ScannerDictionary::format_hex(p.context_hash)
                           << " cat=" << copsub::ScannerDictionary::format_hex(p.category)
                           << " f4c=" << copsub::ScannerDictionary::format_hex(p.flags) << "}";
                    }
                    ss << "]";
                    write_log(ss.str());
                }

                const uint32_t role_voice = !phrases.empty() ? phrases.front().voice_hash : 0;
                const copsub::SpeakerRole role = dict.resolve_role(role_voice);
                const auto translated = dict.translate_sentence(phrases);

                if (translated.has_value()) {
                    std::string line;
                    if (cfg.show_speaker_prefix) {
                        const std::string& pfx = prefix_for_role(cfg, role);
                        if (!pfx.empty()) {
                            line = pfx + " ";
                        }
                    }
                    line += *translated;
                    subtitles.submit(std::move(line), now_ms);
                } else {
                    if (cfg.debug_log) {
                        std::ostringstream ss;
                        ss << "[UNMAPPED] count=" << phrases.size();
                        for (const auto& p : phrases) {
                            ss << " " << copsub::ScannerDictionary::format_hex(p.context_hash);
                        }
                        write_log(ss.str());
                    }
                    if (cfg.debug_show_unmapped && !phrases.empty()) {
                        const uint32_t first_ctx = phrases.front().context_hash;
                        subtitles.submit(
                            prefix_for_role(cfg, role) + " (non traduit: " +
                                copsub::ScannerDictionary::format_hex(first_ctx) + ")",
                            now_ms);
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

        subtitles.tick(now_ms);

        // Periodic eviction of stale unresolved sentences (>30s)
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
