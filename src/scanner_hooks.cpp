#include "scanner_hooks.h"

#include <Windows.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <mutex>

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

FnResolvePhrase g_orig_resolve_phrase = nullptr;
FnStartPlayback g_orig_start_playback = nullptr;
FnCancelAllReports g_orig_cancel_all = nullptr;
FnResolveSpeechContext g_orig_resolve_speech_ctx = nullptr;
FnAppendResolvedPhrase g_orig_append_phrase = nullptr;

void* g_target_resolve_phrase = nullptr;
void* g_target_start_playback = nullptr;
void* g_target_cancel_all = nullptr;
void* g_target_resolve_speech_ctx = nullptr;
void* g_target_append_phrase = nullptr;
bool g_mh_initialized = false;
std::atomic<bool> g_hooks_active{false};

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
            // SSO inline string
            src = reinterpret_cast<const char*>(base);
            len = static_cast<size_t>(tag & 0x7Fu);
            if (len > 15) len = 15;
        } else {
            // Heap-backed string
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

bool safe_read_table_cap(void* table, uint32_t* out_cap) noexcept {
    __try {
        if (table == nullptr) return false;
        const auto* inner = *reinterpret_cast<const uint8_t* const*>(table);
        if (inner == nullptr) return false;
        *out_cap = *reinterpret_cast<const uint32_t*>(inner + 0x10);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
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

bool __fastcall hook_resolve_phrase(void* sentence, void* phrase_node, uint32_t* voice_id) {
    uint32_t vid = 0, f18 = 0, f4c = 0, ctx_hash = 0, ctx_cat = 0;
    const bool read_ok =
        g_hooks_active.load(std::memory_order_relaxed) &&
        safe_read_phrase_fields(phrase_node, voice_id, &vid, &f18, &f4c, &ctx_hash, &ctx_cat);

    const bool result = g_orig_resolve_phrase(sentence, phrase_node, voice_id);

    if (read_ok && result) {
        // Also re-read *voice_id after resolution in case the callee updated it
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
            if (new_state == 5 || (prev_state != new_state && new_state == 4)) {
                ScannerEvent ev{};
                ev.kind = ScannerEventKind::PlaybackStarted;
                ev.sentence = reinterpret_cast<uintptr_t>(sentence);
                ev.prev_state = prev_state;
                ev.new_state = new_state;
                ev.slot = new_slot;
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
        safe_read_table_cap(table, &table_cap);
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
        safe_read_voice_info(sentence, &ev.voice_id, &ev.node_field18, ev.text_b, sizeof(ev.text_b));
        safe_read_at_string(phrase_info, ev.text_a, sizeof(ev.text_a));
        ev.timestamp_ms = GetTickCount64();
        g_ring.push(ev);
    }
    g_orig_append_phrase(sentence, sound_hash, phrase_info, delay_ms);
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

    report.resolve_phrase_matches = r_resolve.match_count;
    report.start_playback_matches = r_start.match_count;
    report.cancel_all_matches = r_cancel.match_count;
    report.resolve_speech_ctx_matches = r_ctx.match_count;
    report.append_phrase_matches = r_append.match_count;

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

    g_hooks_active.store(true, std::memory_order_release);

    char buf[384];
    std::snprintf(
        buf, sizeof(buf),
        "ResolvePhrase=%s(0x%llX,n=%d) StartPlayback=%s(0x%llX,n=%d) CancelAll=%s(0x%llX,n=%d) "
        "ResolveSpeechCtx=%s(0x%llX,n=%d) AppendPhrase=%s(0x%llX,n=%d)",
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
        report.append_phrase_matches);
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

}  // namespace copsub
