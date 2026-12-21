#include "scanner_hooks.h"

#include <Windows.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string_view>

#include "../third_party/minhook/include/MinHook.h"
#include "vicehook_api.h"

namespace copsub {

namespace {

// Verified unique patterns on GTA 6 1.0.2.1 (game_scarlett_master.exe)
constexpr const char* kPatResolvePhrase =
    "41 57 41 56 56 57 53 48 81 EC 80 00 00 00 4D 89 C7 48 89 D7 48 89 CE 48 8D 4C 24 50";
constexpr const char* kPatStartPlayback =
    "56 48 83 EC 20 48 89 CE E8 ?? ?? ?? ?? 8B 46 54 FF C8 83 F8 04 77 77 48 8D 0D ?? ?? ?? ??";
constexpr const char* kPatCancelAllReports =
    "56 57 53 48 83 EC 20 48 8D B1 08 54 00 00 48 89 CF 48 89 F1 E8 ?? ?? ?? ?? 0F B7 9F 98 53 00 00";
constexpr const char* kPatResolveSpeechContext =
    "41 57 41 56 56 57 53 48 83 EC 40 4C 89 C7 48 89 D6 48 89 CB 48 8D 4C 24 20 31 D2 45";
constexpr const char* kPatAppendResolvedPhrase =
    "41 57 41 56 56 57 53 48 81 EC 10 02 00 00 48 83 B9 C8 00 00 00 00 0F 84 28 01 00 00";
constexpr const char* kPatUpdateScannerEmitter =
    "41 57 41 56 41 55 41 54 56 57 55 53 48 81 EC 08 04 00 00 48 8B 41 08 48 89 CE 48 85 C0 0F 84 90";

constexpr size_t kQueueCapacity = 512;

struct EventRing {
    std::mutex mu;
    std::array<ScannerEvent, kQueueCapacity> buf{};
    size_t head = 0;
    size_t tail = 0;
    size_t count = 0;
    uint32_t dropped = 0;

    void push(const ScannerEvent& ev) noexcept {
        std::lock_guard<std::mutex> lock(mu);
        if (count == kQueueCapacity) {
            head = (head + 1) % kQueueCapacity;
            --count;
            ++dropped;
        }
        buf[tail] = ev;
        tail = (tail + 1) % kQueueCapacity;
        ++count;
    }

    void drain(std::vector<ScannerEvent>& out) {
        std::lock_guard<std::mutex> lock(mu);
        while (count > 0) {
            out.push_back(buf[head]);
            head = (head + 1) % kQueueCapacity;
            --count;
        }
    }

    uint32_t take_dropped() {
        std::lock_guard<std::mutex> lock(mu);
        const uint32_t d = dropped;
        dropped = 0;
        return d;
    }

    void reset() {
        std::lock_guard<std::mutex> lock(mu);
        head = 0;
        tail = 0;
        count = 0;
        dropped = 0;
    }
};

EventRing g_ring;

using FnResolvePhrase = bool(__fastcall*)(void* sentence, void* phrase_node, uint32_t* voice_id);
using FnStartPlayback = uint32_t(__fastcall*)(void* sentence);
using FnCancelAllReports = void(__fastcall*)(void* scanner_mgr);
using FnResolveSpeechContext = bool(__fastcall*)(void* table,
                                                 uint64_t* out_sound_hash,
                                                 void* out_at_string,
                                                 const void* query_ctx);
using FnAppendResolvedPhrase = void(__fastcall*)(void* sentence,
                                                 uint64_t sound_hash,
                                                 const void* phrase_info,
                                                 uint32_t delay_ms);
using FnUpdateScannerEmitter = void(__fastcall*)(void* emitter,
                                                 void* audio_entity,
                                                 uint8_t is_player_fe,
                                                 uint8_t flag);

FnResolvePhrase g_orig_resolve_phrase = nullptr;
FnStartPlayback g_orig_start_playback = nullptr;
FnCancelAllReports g_orig_cancel_all = nullptr;
FnResolveSpeechContext g_orig_resolve_speech_ctx = nullptr;
FnAppendResolvedPhrase g_orig_append_phrase = nullptr;
FnUpdateScannerEmitter g_orig_update_scanner_emitter = nullptr;

void* g_target_resolve_phrase = nullptr;
void* g_target_start_playback = nullptr;
void* g_target_cancel_all = nullptr;
void* g_target_resolve_speech_ctx = nullptr;
void* g_target_append_phrase = nullptr;
void* g_target_update_emitter = nullptr;
bool g_mh_initialized = false;
std::atomic<bool> g_hooks_active{false};
std::atomic<bool> g_emitter_hook_installed{false};
std::atomic<uint64_t> g_last_fe_active_ms{0};
std::atomic<uint64_t> g_last_pos_active_ms{0};
std::atomic<uintptr_t> g_speech_table_ptr{0};
std::atomic<uintptr_t> g_heli_table_ptr{0};
constexpr uintptr_t kHeliTableOffsetFromDispatch = 0x1A8;

// Pure POD / SEH-only readers (no C++ objects with destructors in SEH frames)
bool safe_read_cstr(const char* src, char* out, size_t out_cap) noexcept {
    if (out_cap == 0) return false;
    out[0] = '\0';
    if (src == nullptr) return false;
    __try {
        size_t i = 0;
        for (; i + 1 < out_cap; ++i) {
            const char c = src[i];
            if (c == '\0') break;
            out[i] = c;
        }
        out[i] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = '\0';
        return false;
    }
}

bool safe_read_at_string(const void* at_str, char* out, size_t out_cap) noexcept {
    if (out_cap == 0) return false;
    out[0] = '\0';
    if (at_str == nullptr) return false;
    __try {
        const auto* base = static_cast<const uint8_t*>(at_str);
        const uint8_t tag = base[0x0F];
        const char* src = nullptr;
        size_t len = 0;
        if ((tag & 0x80u) != 0) {
            src = reinterpret_cast<const char*>(base);
            len = static_cast<size_t>(tag & 0x7Fu);
            if (len > 15) len = 15;
        } else {
            src = *reinterpret_cast<const char* const*>(base);
            len = static_cast<size_t>(*reinterpret_cast<const uint16_t*>(base + 0x08));
        }
        if (src == nullptr || len == 0) return true;
        if (len >= out_cap) len = out_cap - 1;
        size_t i = 0;
        for (; i < len; ++i) {
            const char c = src[i];
            if (c == '\0') break;
            out[i] = c;
        }
        out[i] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = '\0';
        return false;
    }
}

bool safe_read_u32(const uint32_t* ptr, uint32_t* out) noexcept {
    if (ptr == nullptr) return false;
    __try {
        *out = *ptr;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool safe_read_u64(const uint64_t* ptr, uint64_t* out) noexcept {
    if (ptr == nullptr) return false;
    __try {
        *out = *ptr;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool safe_read_phrase_fields(void* phrase_node,
                             uint32_t* voice_id,
                             uint32_t* out_voice_id,
                             uint32_t* out_f18,
                             uint32_t* out_f4c,
                             uint32_t* out_ctx_hash,
                             uint32_t* out_ctx_cat) noexcept {
    __try {
        if (voice_id != nullptr) {
            *out_voice_id = *voice_id;
        }
        if (phrase_node != nullptr) {
            const auto* base = static_cast<const uint8_t*>(phrase_node);
            *out_f18 = *reinterpret_cast<const uint32_t*>(base + 0x18);
            *out_f4c = *reinterpret_cast<const uint32_t*>(base + 0x4C);
            const auto* ptr50 = *reinterpret_cast<const uint8_t* const*>(base + 0x50);
            if (ptr50 != nullptr) {
                *out_ctx_hash = *reinterpret_cast<const uint32_t*>(ptr50 + 0x00);
                *out_ctx_cat = *reinterpret_cast<const uint32_t*>(ptr50 + 0x14);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool safe_read_sentence_fields(void* sentence, uint32_t* out_state, uint32_t* out_slot) noexcept {
    __try {
        if (sentence == nullptr) return false;
        const auto* base = static_cast<const uint8_t*>(sentence);
        *out_state = *reinterpret_cast<const uint32_t*>(base + 0x54);
        *out_slot = *reinterpret_cast<const uint32_t*>(base + 0x5C);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool safe_read_sentence_routing(const void* sentence,
                                uint32_t* out_bus_mode,
                                uint32_t* out_channel) noexcept {
    *out_bus_mode = 0;
    *out_channel = 0;
    __try {
        if (sentence == nullptr) return false;
        const auto* base = static_cast<const uint8_t*>(sentence);
        *out_bus_mode = *reinterpret_cast<const uint32_t*>(base + 0xB4);
        *out_channel = *reinterpret_cast<const uint32_t*>(base + 0xC0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out_bus_mode = 0;
        *out_channel = 0;
        return false;
    }
}

// Matches GTA 6 1.0.2.1 handle validity check at 0x144DA31B0
bool is_sound_handle_valid_raw(const uint8_t* h) noexcept {
    if ((h[6] & 0x0Fu) == 0x0Fu) return false;
    if ((*reinterpret_cast<const uint16_t*>(h + 4) & 0x07FFu) == 0x07FFu) return false;
    if (*reinterpret_cast<const uint32_t*>(h) == 0) return false;
    return true;
}

bool safe_read_emitter_handles(const void* emitter,
                               bool* out_pos_active,
                               bool* out_fe_active) noexcept {
    *out_pos_active = false;
    *out_fe_active = false;
    __try {
        if (emitter == nullptr) return false;
        const auto* base = static_cast<const uint8_t*>(emitter);
        *out_pos_active = is_sound_handle_valid_raw(base + 0x10);
        *out_fe_active = is_sound_handle_valid_raw(base + 0x18);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out_pos_active = false;
        *out_fe_active = false;
        return false;
    }
}

bool safe_read_table_header(uintptr_t table_ptr,
                            uint32_t* out_slot_cap,
                            uintptr_t* out_slot_entries,
                            uint32_t* out_cap,
                            uintptr_t* out_entries) noexcept {
    if (out_slot_cap) *out_slot_cap = 0;
    if (out_slot_entries) *out_slot_entries = 0;
    if (out_cap) *out_cap = 0;
    if (out_entries) *out_entries = 0;
    if (table_ptr == 0) return false;
    __try {
        const auto* inner = *reinterpret_cast<const uint8_t* const*>(table_ptr);
        if (inner == nullptr) return false;
        if (out_slot_cap) *out_slot_cap = *reinterpret_cast<const uint32_t*>(inner + 0x00);
        if (out_slot_entries) {
            *out_slot_entries = reinterpret_cast<uintptr_t>(
                *reinterpret_cast<const uint8_t* const*>(inner + 0x08));
        }
        if (out_cap) *out_cap = *reinterpret_cast<const uint32_t*>(inner + 0x10);
        if (out_entries) {
            *out_entries = reinterpret_cast<uintptr_t>(
                *reinterpret_cast<const uint8_t* const*>(inner + 0x18));
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (out_slot_cap) *out_slot_cap = 0;
        if (out_slot_entries) *out_slot_entries = 0;
        if (out_cap) *out_cap = 0;
        if (out_entries) *out_entries = 0;
        return false;
    }
}

bool safe_read_slot_entry(uintptr_t slot_ptr,
                          uint32_t* out_key_hash,
                          char* out_name,
                          size_t name_cap,
                          uint8_t* out_optional,
                          uint32_t* out_target_hash) noexcept {
    *out_key_hash = 0;
    *out_optional = 0;
    *out_target_hash = 0;
    if (name_cap > 0) out_name[0] = '\0';
    if (slot_ptr == 0) return false;
    __try {
        const auto* s = reinterpret_cast<const uint8_t*>(slot_ptr);
        *out_key_hash = *reinterpret_cast<const uint32_t*>(s + 0x00);
        if (*out_key_hash == 0) return true;
        safe_read_at_string(s + 0x08, out_name, name_cap);
        *out_optional = s[0x18];
        *out_target_hash = *reinterpret_cast<const uint32_t*>(s + 0x20);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out_key_hash = 0;
        *out_optional = 0;
        *out_target_hash = 0;
        if (name_cap > 0) out_name[0] = '\0';
        return false;
    }
}

bool safe_read_token(uintptr_t token_ptr,
                     char* out_lit,
                     size_t lit_cap,
                     uint32_t* out_slot_ref_hash) noexcept {
    if (lit_cap > 0) out_lit[0] = '\0';
    *out_slot_ref_hash = 0;
    if (token_ptr == 0) return false;
    __try {
        const auto* t = reinterpret_cast<const uint8_t*>(token_ptr);
        safe_read_at_string(t + 0x00, out_lit, lit_cap);
        *out_slot_ref_hash = *reinterpret_cast<const uint32_t*>(t + 0x10);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (lit_cap > 0) out_lit[0] = '\0';
        *out_slot_ref_hash = 0;
        return false;
    }
}

bool safe_read_table_entry(uintptr_t entry_ptr,
                           uint32_t* out_key_hash,
                           char* out_name,
                           size_t name_cap,
                           uintptr_t* out_variants,
                           uint16_t* out_variant_count) noexcept {
    *out_key_hash = 0;
    *out_variants = 0;
    *out_variant_count = 0;
    if (name_cap > 0) out_name[0] = '\0';
    if (entry_ptr == 0) return false;
    __try {
        const auto* e = reinterpret_cast<const uint8_t*>(entry_ptr);
        *out_key_hash = *reinterpret_cast<const uint32_t*>(e + 0x00);
        if (*out_key_hash == 0) return true;
        safe_read_at_string(e + 0x10, out_name, name_cap);
        *out_variants = reinterpret_cast<uintptr_t>(
            *reinterpret_cast<const uint8_t* const*>(e + 0x20));
        *out_variant_count = *reinterpret_cast<const uint16_t*>(e + 0x28);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out_key_hash = 0;
        *out_variants = 0;
        *out_variant_count = 0;
        if (name_cap > 0) out_name[0] = '\0';
        return false;
    }
}

bool safe_read_variant_header(uintptr_t variant_ptr,
                              uintptr_t* out_tokens,
                              uint16_t* out_token_count) noexcept {
    *out_tokens = 0;
    *out_token_count = 0;
    if (variant_ptr == 0) return false;
    __try {
        const auto* v = reinterpret_cast<const uint8_t*>(variant_ptr);
        *out_tokens = reinterpret_cast<uintptr_t>(
            *reinterpret_cast<const uint8_t* const*>(v + 0x00));
        *out_token_count = *reinterpret_cast<const uint16_t*>(v + 0x08);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out_tokens = 0;
        *out_token_count = 0;
        return false;
    }
}

bool safe_read_voice_info(void* sentence,
                          uint32_t* out_voice_hash,
                          uint32_t* out_voice_var,
                          char* out_voice_name,
                          size_t out_cap) noexcept {
    out_voice_name[0] = '\0';
    __try {
        if (sentence == nullptr) return false;
        const auto* voice_info = *reinterpret_cast<const uint8_t* const*>(
            static_cast<const uint8_t*>(sentence) + 0xC8);
        if (voice_info == nullptr) return false;
        *out_voice_hash = *reinterpret_cast<const uint32_t*>(voice_info + 0x04);
        *out_voice_var = *reinterpret_cast<const uint32_t*>(voice_info + 0x08);
        safe_read_cstr(reinterpret_cast<const char*>(voice_info + 0x0D), out_voice_name, out_cap);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out_voice_name[0] = '\0';
        return false;
    }
}

void write_json_string(std::ostream& out, std::string_view sv) {
    out.put('"');
    for (unsigned char c : sv) {
        switch (c) {
            case '"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\b': out << "\\b"; break;
            case '\f': out << "\\f"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            default:
                if (c < 0x20u) {
                    char esc[8];
                    std::snprintf(esc, sizeof(esc), "\\u%04X", c);
                    out << esc;
                } else {
                    out.put(static_cast<char>(c));
                }
                break;
        }
    }
    out.put('"');
}

bool __fastcall hook_resolve_phrase(void* sentence, void* phrase_node, uint32_t* voice_id) {
    uint32_t vid = 0, f18 = 0, f4c = 0, ctx_hash = 0, ctx_cat = 0;
    const bool read_ok =
        g_hooks_active.load(std::memory_order_relaxed) &&
        safe_read_phrase_fields(phrase_node, voice_id, &vid, &f18, &f4c, &ctx_hash, &ctx_cat);

    const bool result = g_orig_resolve_phrase(sentence, phrase_node, voice_id);

    if (read_ok && result) {
        uint32_t post_vid = vid;
        if (safe_read_u32(voice_id, &post_vid) && post_vid != 0) {
            vid = post_vid;
        }
        ScannerEvent ev{};
        ev.kind = ScannerEventKind::PhraseResolved;
        ev.sentence = reinterpret_cast<uintptr_t>(sentence);
        ev.voice_id = vid;
        ev.node_field18 = f18;
        ev.node_field4c = f4c;
        ev.ctx_hash = ctx_hash;
        ev.ctx_category = ctx_cat;
        ev.timestamp_ms = GetTickCount64();
        g_ring.push(ev);
    }
    return result;
}

uint32_t __fastcall hook_start_playback(void* sentence) {
    uint32_t prev_state = 0, prev_slot = 0;
    const bool pre_ok =
        g_hooks_active.load(std::memory_order_relaxed) &&
        safe_read_sentence_fields(sentence, &prev_state, &prev_slot);

    const uint32_t ret = g_orig_start_playback(sentence);

    if (pre_ok) {
        uint32_t new_state = 0, new_slot = prev_slot;
        if (safe_read_sentence_fields(sentence, &new_state, &new_slot)) {
            if (prev_state != 5 && new_state == 5) {
                ScannerEvent ev{};
                ev.kind = ScannerEventKind::PlaybackStarted;
                ev.sentence = reinterpret_cast<uintptr_t>(sentence);
                ev.prev_state = prev_state;
                ev.new_state = new_state;
                ev.slot = new_slot;
                safe_read_sentence_routing(sentence, &ev.bus_mode, &ev.channel);
                ev.timestamp_ms = GetTickCount64();
                g_ring.push(ev);
            }
        }
    }
    return ret;
}

void __fastcall hook_cancel_all(void* scanner_mgr) {
    if (g_hooks_active.load(std::memory_order_relaxed)) {
        ScannerEvent ev{};
        ev.kind = ScannerEventKind::AllReportsCancelled;
        ev.timestamp_ms = GetTickCount64();
        g_ring.push(ev);
    }
    g_orig_cancel_all(scanner_mgr);
}

bool __fastcall hook_resolve_speech_ctx(void* table,
                                        uint64_t* out_sound_hash,
                                        void* out_at_string,
                                        const void* query_ctx) {
    const bool active = g_hooks_active.load(std::memory_order_relaxed);
    uint32_t ctx_hash = 0;
    uint32_t table_cap = 0;
    if (active) {
        safe_read_u32(static_cast<const uint32_t*>(query_ctx), &ctx_hash);
        uintptr_t unused_entries = 0;
        safe_read_table_header(reinterpret_cast<uintptr_t>(table), nullptr, nullptr, &table_cap, &unused_entries);
        if (table != nullptr) {
            if (table_cap == 512 && g_heli_table_ptr.load(std::memory_order_relaxed) == 0) {
                uintptr_t expected = 0;
                g_heli_table_ptr.compare_exchange_strong(
                    expected, reinterpret_cast<uintptr_t>(table), std::memory_order_release);
            } else if (table_cap != 512 && g_speech_table_ptr.load(std::memory_order_relaxed) == 0) {
                uintptr_t expected = 0;
                g_speech_table_ptr.compare_exchange_strong(
                    expected, reinterpret_cast<uintptr_t>(table), std::memory_order_release);
            }
        }
    }

    const bool ok = g_orig_resolve_speech_ctx(table, out_sound_hash, out_at_string, query_ctx);

    if (active && ok) {
        ScannerEvent ev{};
        ev.kind = ScannerEventKind::SpeechContextResolved;
        ev.ctx_hash = ctx_hash;
        ev.table_cap = table_cap;
        safe_read_u64(out_sound_hash, &ev.sound_hash);
        safe_read_at_string(out_at_string, ev.text_a, sizeof(ev.text_a));
        ev.timestamp_ms = GetTickCount64();
        g_ring.push(ev);
    }
    return ok;
}

void __fastcall hook_append_phrase(void* sentence,
                                   uint64_t sound_hash,
                                   const void* phrase_info,
                                   uint32_t delay_ms) {
    if (g_hooks_active.load(std::memory_order_relaxed)) {
        ScannerEvent ev{};
        ev.kind = ScannerEventKind::PhraseAppended;
        ev.sentence = reinterpret_cast<uintptr_t>(sentence);
        ev.sound_hash = sound_hash;
        ev.delay_ms = delay_ms;
        safe_read_sentence_routing(sentence, &ev.bus_mode, &ev.channel);
        safe_read_voice_info(sentence, &ev.voice_id, &ev.node_field18, ev.text_b, sizeof(ev.text_b));
        safe_read_at_string(phrase_info, ev.text_a, sizeof(ev.text_a));
        ev.timestamp_ms = GetTickCount64();
        g_ring.push(ev);
    }
    g_orig_append_phrase(sentence, sound_hash, phrase_info, delay_ms);
}

void __fastcall hook_update_scanner_emitter(void* emitter,
                                            void* audio_entity,
                                            uint8_t is_player_fe,
                                            uint8_t flag) {
    g_orig_update_scanner_emitter(emitter, audio_entity, is_player_fe, flag);
    if (!g_hooks_active.load(std::memory_order_relaxed)) return;

    bool pos_active = false;
    bool fe_active = false;
    if (safe_read_emitter_handles(emitter, &pos_active, &fe_active) && (pos_active || fe_active)) {
        const uint64_t now = GetTickCount64();
        if (fe_active) {
            g_last_fe_active_ms.store(now, std::memory_order_relaxed);
        }
        if (pos_active) {
            g_last_pos_active_ms.store(now, std::memory_order_relaxed);
        }
    }
}

bool install_one(void* target, void* detour, void** orig_out) {
    if (!target) return false;
    if (MH_CreateHook(target, detour, orig_out) != MH_OK) return false;
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        *orig_out = nullptr;
        return false;
    }
    return true;
}

void remove_one(void*& target, void** orig_ptr) {
    if (target) {
        MH_DisableHook(target);
        MH_RemoveHook(target);
        target = nullptr;
        *orig_ptr = nullptr;
    }
}

}  // namespace

HookInstallReport ScannerHooks::install(uintptr_t game_base) {
    HookInstallReport report{};
    g_ring.reset();
    g_emitter_hook_installed.store(false, std::memory_order_release);
    g_last_fe_active_ms.store(0, std::memory_order_release);
    g_last_pos_active_ms.store(0, std::memory_order_release);
    g_speech_table_ptr.store(0, std::memory_order_release);
    g_heli_table_ptr.store(0, std::memory_order_release);

    if (!g_mh_initialized) {
        const MH_STATUS st = MH_Initialize();
        if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
            report.summary = "MH_Initialize failed";
            return report;
        }
        g_mh_initialized = true;
    }
    report.minhook_initialized = true;

    const auto r_resolve = scan_text_section(game_base, kPatResolvePhrase);
    const auto r_start = scan_text_section(game_base, kPatStartPlayback);
    const auto r_cancel = scan_text_section(game_base, kPatCancelAllReports);
    const auto r_ctx = scan_text_section(game_base, kPatResolveSpeechContext);
    const auto r_append = scan_text_section(game_base, kPatAppendResolvedPhrase);
    const auto r_emitter = scan_text_section(game_base, kPatUpdateScannerEmitter);

    report.resolve_phrase_matches = r_resolve.match_count;
    report.start_playback_matches = r_start.match_count;
    report.cancel_all_matches = r_cancel.match_count;
    report.resolve_speech_ctx_matches = r_ctx.match_count;
    report.append_phrase_matches = r_append.match_count;
    report.update_emitter_matches = r_emitter.match_count;

    if (r_resolve.address != 0 && r_resolve.match_count == 1) {
        report.resolve_phrase_rva = r_resolve.address - game_base;
        g_target_resolve_phrase = reinterpret_cast<void*>(r_resolve.address);
        report.resolve_phrase_ok = install_one(
            g_target_resolve_phrase,
            reinterpret_cast<void*>(&hook_resolve_phrase),
            reinterpret_cast<void**>(&g_orig_resolve_phrase));
    }

    if (r_start.address != 0 && r_start.match_count == 1) {
        report.start_playback_rva = r_start.address - game_base;
        g_target_start_playback = reinterpret_cast<void*>(r_start.address);
        report.start_playback_ok = install_one(
            g_target_start_playback,
            reinterpret_cast<void*>(&hook_start_playback),
            reinterpret_cast<void**>(&g_orig_start_playback));
    }

    if (r_cancel.address != 0 && r_cancel.match_count == 1) {
        report.cancel_all_rva = r_cancel.address - game_base;
        g_target_cancel_all = reinterpret_cast<void*>(r_cancel.address);
        report.cancel_all_ok = install_one(
            g_target_cancel_all,
            reinterpret_cast<void*>(&hook_cancel_all),
            reinterpret_cast<void**>(&g_orig_cancel_all));
    }

    if (r_ctx.address != 0 && r_ctx.match_count == 1) {
        report.resolve_speech_ctx_rva = r_ctx.address - game_base;
        g_target_resolve_speech_ctx = reinterpret_cast<void*>(r_ctx.address);
        report.resolve_speech_ctx_ok = install_one(
            g_target_resolve_speech_ctx,
            reinterpret_cast<void*>(&hook_resolve_speech_ctx),
            reinterpret_cast<void**>(&g_orig_resolve_speech_ctx));
    }

    if (r_append.address != 0 && r_append.match_count == 1) {
        report.append_phrase_rva = r_append.address - game_base;
        g_target_append_phrase = reinterpret_cast<void*>(r_append.address);
        report.append_phrase_ok = install_one(
            g_target_append_phrase,
            reinterpret_cast<void*>(&hook_append_phrase),
            reinterpret_cast<void**>(&g_orig_append_phrase));
    }

    if (r_emitter.address != 0 && r_emitter.match_count == 1) {
        report.update_emitter_rva = r_emitter.address - game_base;
        g_target_update_emitter = reinterpret_cast<void*>(r_emitter.address);
        report.update_emitter_ok = install_one(
            g_target_update_emitter,
            reinterpret_cast<void*>(&hook_update_scanner_emitter),
            reinterpret_cast<void**>(&g_orig_update_scanner_emitter));
        g_emitter_hook_installed.store(report.update_emitter_ok, std::memory_order_release);
    }

    g_hooks_active.store(true, std::memory_order_release);

    char buf[512];
    std::snprintf(
        buf, sizeof(buf),
        "ResolvePhrase=%s(0x%llX,n=%d) StartPlayback=%s(0x%llX,n=%d) CancelAll=%s(0x%llX,n=%d) "
        "ResolveSpeechCtx=%s(0x%llX,n=%d) AppendPhrase=%s(0x%llX,n=%d) UpdateEmitter=%s(0x%llX,n=%d)",
        report.resolve_phrase_ok ? "ok" : "FAIL",
        static_cast<unsigned long long>(report.resolve_phrase_rva),
        report.resolve_phrase_matches,
        report.start_playback_ok ? "ok" : "FAIL",
        static_cast<unsigned long long>(report.start_playback_rva),
        report.start_playback_matches,
        report.cancel_all_ok ? "ok" : "FAIL",
        static_cast<unsigned long long>(report.cancel_all_rva),
        report.cancel_all_matches,
        report.resolve_speech_ctx_ok ? "ok" : "FAIL",
        static_cast<unsigned long long>(report.resolve_speech_ctx_rva),
        report.resolve_speech_ctx_matches,
        report.append_phrase_ok ? "ok" : "FAIL",
        static_cast<unsigned long long>(report.append_phrase_rva),
        report.append_phrase_matches,
        report.update_emitter_ok ? "ok" : "FAIL",
        static_cast<unsigned long long>(report.update_emitter_rva),
        report.update_emitter_matches);
    report.summary = buf;
    return report;
}

void ScannerHooks::uninstall() {
    g_hooks_active.store(false, std::memory_order_release);

    remove_one(g_target_resolve_phrase, reinterpret_cast<void**>(&g_orig_resolve_phrase));
    remove_one(g_target_start_playback, reinterpret_cast<void**>(&g_orig_start_playback));
    remove_one(g_target_cancel_all, reinterpret_cast<void**>(&g_orig_cancel_all));
    remove_one(g_target_resolve_speech_ctx, reinterpret_cast<void**>(&g_orig_resolve_speech_ctx));
    remove_one(g_target_append_phrase, reinterpret_cast<void**>(&g_orig_append_phrase));
    remove_one(g_target_update_emitter, reinterpret_cast<void**>(&g_orig_update_scanner_emitter));

    g_emitter_hook_installed.store(false, std::memory_order_release);
    g_last_fe_active_ms.store(0, std::memory_order_release);
    g_last_pos_active_ms.store(0, std::memory_order_release);
    g_speech_table_ptr.store(0, std::memory_order_release);
    g_heli_table_ptr.store(0, std::memory_order_release);

    if (g_mh_initialized) {
        MH_Uninitialize();
        g_mh_initialized = false;
    }
}

void ScannerHooks::drain_events(std::vector<ScannerEvent>& out) {
    g_ring.drain(out);
}

uint32_t ScannerHooks::take_dropped_count() {
    return g_ring.take_dropped();
}

bool ScannerHooks::has_speech_table() {
    return g_speech_table_ptr.load(std::memory_order_acquire) != 0;
}

bool ScannerHooks::has_heli_table() {
    if (g_heli_table_ptr.load(std::memory_order_acquire) != 0) return true;
    return g_speech_table_ptr.load(std::memory_order_acquire) != 0;
}

bool ScannerHooks::is_emitter_hook_active() {
    return g_emitter_hook_installed.load(std::memory_order_acquire);
}

uint64_t ScannerHooks::last_fe_active_ms() {
    return g_last_fe_active_ms.load(std::memory_order_relaxed);
}

uint64_t ScannerHooks::last_pos_active_ms() {
    return g_last_pos_active_ms.load(std::memory_order_relaxed);
}

bool ScannerHooks::dump_speech_table_to_file(const std::filesystem::path& out_path,
                                             size_t* out_entries,
                                             size_t* out_variants) {
    return dump_speech_table_at(g_speech_table_ptr.load(std::memory_order_acquire),
                                out_path, out_entries, out_variants);
}

bool ScannerHooks::dump_heli_table_to_file(const std::filesystem::path& out_path,
                                           size_t* out_entries,
                                           size_t* out_variants) {
    uintptr_t ptr = g_heli_table_ptr.load(std::memory_order_acquire);
    if (ptr == 0) {
        const uintptr_t dispatch_ptr = g_speech_table_ptr.load(std::memory_order_acquire);
        if (dispatch_ptr != 0) {
            ptr = dispatch_ptr + kHeliTableOffsetFromDispatch;
        }
    }
    return dump_speech_table_at(ptr, out_path, out_entries, out_variants);
}

bool ScannerHooks::dump_speech_table_at(uintptr_t table_ptr,
                                        const std::filesystem::path& out_path,
                                        size_t* out_entries,
                                        size_t* out_variants) {
    if (out_entries) *out_entries = 0;
    if (out_variants) *out_variants = 0;

    if (table_ptr == 0) return false;

    uint32_t slot_cap = 0;
    uintptr_t slot_entries_ptr = 0;
    uint32_t cap = 0;
    uintptr_t entries_ptr = 0;
    if (!safe_read_table_header(table_ptr, &slot_cap, &slot_entries_ptr, &cap, &entries_ptr) ||
        cap == 0 || entries_ptr == 0) {
        return false;
    }
    if (cap > 16384) cap = 16384;
    if (slot_cap > 16384) slot_cap = 16384;

    std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
    if (!out) return false;

    out << "{\n  \"schema\": \"speech-scanner-dump.v2\",\n  \"capacity\": " << cap
        << ",\n  \"slot_capacity\": " << slot_cap
        << ",\n  \"slots_meta\": [\n";

    char name_buf[256]{};
    char tok_buf[256]{};

    size_t slot_count = 0;
    if (slot_entries_ptr != 0 && slot_cap > 0) {
        for (uint32_t i = 0; i < slot_cap; ++i) {
            uint32_t key_hash = 0;
            uint8_t optional_flag = 0;
            uint32_t target_hash = 0;
            if (!safe_read_slot_entry(slot_entries_ptr + static_cast<size_t>(i) * 0x28,
                                      &key_hash, name_buf, sizeof(name_buf),
                                      &optional_flag, &target_hash)) {
                continue;
            }
            if (key_hash == 0) continue;

            if (slot_count > 0) out << ",\n";
            ++slot_count;

            char key_hex[16];
            char target_hex[16];
            std::snprintf(key_hex, sizeof(key_hex), "0x%08X", key_hash);
            std::snprintf(target_hex, sizeof(target_hex), "0x%08X", target_hash);

            out << "    {\"key_hash\": ";
            write_json_string(out, key_hex);
            out << ", \"name\": ";
            write_json_string(out, name_buf);
            out << ", \"optional\": " << (optional_flag != 0 ? "true" : "false")
                << ", \"target_hash\": ";
            write_json_string(out, target_hex);
            out << "}";
        }
    }

    out << "\n  ],\n  \"entries\": [\n";

    size_t entry_count = 0;
    size_t variant_total = 0;

    for (uint32_t i = 0; i < cap; ++i) {
        uint32_t key_hash = 0;
        uintptr_t variants_ptr = 0;
        uint16_t variant_count = 0;
        if (!safe_read_table_entry(entries_ptr + static_cast<size_t>(i) * 0x48,
                                   &key_hash, name_buf, sizeof(name_buf),
                                   &variants_ptr, &variant_count)) {
            continue;
        }
        if (key_hash == 0) continue;

        if (entry_count > 0) out << ",\n";
        ++entry_count;

        char key_hex[16];
        std::snprintf(key_hex, sizeof(key_hex), "0x%08X", key_hash);

        out << "    {\"key_hash\": ";
        write_json_string(out, key_hex);
        out << ", \"name\": ";
        write_json_string(out, name_buf);
        out << ", \"variants\": [";

        if (variants_ptr != 0 && variant_count > 0) {
            const uint32_t vlim = variant_count > 512 ? 512 : variant_count;
            size_t emitted_v = 0;
            for (uint32_t j = 0; j < vlim; ++j) {
                uintptr_t tokens_ptr = 0;
                uint16_t token_count = 0;
                if (!safe_read_variant_header(variants_ptr + static_cast<size_t>(j) * 0x20,
                                              &tokens_ptr, &token_count)) {
                    continue;
                }
                if (emitted_v > 0) out << ", ";
                ++emitted_v;
                ++variant_total;

                out << "[";
                if (tokens_ptr != 0 && token_count > 0) {
                    const uint32_t tlim = token_count > 64 ? 64 : token_count;
                    for (uint32_t k = 0; k < tlim; ++k) {
                        if (k > 0) out << ", ";
                        uint32_t slot_ref_hash = 0;
                        safe_read_token(tokens_ptr + static_cast<size_t>(k) * 0x18,
                                        tok_buf, sizeof(tok_buf), &slot_ref_hash);
                        if (tok_buf[0] != '\0') {
                            write_json_string(out, tok_buf);
                        } else if (slot_ref_hash != 0) {
                            char ref_buf[16];
                            std::snprintf(ref_buf, sizeof(ref_buf), "@0x%08X", slot_ref_hash);
                            write_json_string(out, ref_buf);
                        } else {
                            write_json_string(out, "");
                        }
                    }
                }
                out << "]";
            }
        }
        out << "]}";
    }

    out << "\n  ]\n}\n";
    out.flush();

    if (out_entries) *out_entries = entry_count;
    if (out_variants) *out_variants = variant_total;
    return out.good();
}

}  // namespace copsub
