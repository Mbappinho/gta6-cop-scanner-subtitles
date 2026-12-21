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

constexpr size_t kQueueCapacity = 256;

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
            // Drop oldest to keep latency bounded and avoid allocation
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

FnResolvePhrase g_orig_resolve_phrase = nullptr;
FnStartPlayback g_orig_start_playback = nullptr;
FnCancelAllReports g_orig_cancel_all = nullptr;

void* g_target_resolve_phrase = nullptr;
void* g_target_start_playback = nullptr;
void* g_target_cancel_all = nullptr;
bool g_mh_initialized = false;
std::atomic<bool> g_hooks_active{false};

// Pure POD / SEH-only readers (no C++ objects with destructors in SEH frames)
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

bool __fastcall hook_resolve_phrase(void* sentence, void* phrase_node, uint32_t* voice_id) {
    uint32_t vid = 0, f18 = 0, f4c = 0, ctx_hash = 0, ctx_cat = 0;
    const bool read_ok =
        g_hooks_active.load(std::memory_order_relaxed) &&
        safe_read_phrase_fields(phrase_node, voice_id, &vid, &f18, &f4c, &ctx_hash, &ctx_cat);

    const bool result = g_orig_resolve_phrase(sentence, phrase_node, voice_id);

    if (read_ok && result) {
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

    report.resolve_phrase_matches = r_resolve.match_count;
    report.start_playback_matches = r_start.match_count;
    report.cancel_all_matches = r_cancel.match_count;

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

    g_hooks_active.store(true, std::memory_order_release);

    char buf[256];
    std::snprintf(
        buf, sizeof(buf),
        "ResolvePhrase=%s(rva=0x%llX,n=%d) StartPlayback=%s(rva=0x%llX,n=%d) CancelAllReports=%s(rva=0x%llX,n=%d)",
        report.resolve_phrase_ok ? "ok" : "FAIL",
        static_cast<unsigned long long>(report.resolve_phrase_rva),
        report.resolve_phrase_matches,
        report.start_playback_ok ? "ok" : "FAIL",
        static_cast<unsigned long long>(report.start_playback_rva),
        report.start_playback_matches,
        report.cancel_all_ok ? "ok" : "FAIL",
        static_cast<unsigned long long>(report.cancel_all_rva),
        report.cancel_all_matches);
    report.summary = buf;
    return report;
}

void ScannerHooks::uninstall() {
    g_hooks_active.store(false, std::memory_order_release);

    if (g_target_resolve_phrase) {
        MH_DisableHook(g_target_resolve_phrase);
        MH_RemoveHook(g_target_resolve_phrase);
        g_target_resolve_phrase = nullptr;
        g_orig_resolve_phrase = nullptr;
    }
    if (g_target_start_playback) {
        MH_DisableHook(g_target_start_playback);
        MH_RemoveHook(g_target_start_playback);
        g_target_start_playback = nullptr;
        g_orig_start_playback = nullptr;
    }
    if (g_target_cancel_all) {
        MH_DisableHook(g_target_cancel_all);
        MH_RemoveHook(g_target_cancel_all);
        g_target_cancel_all = nullptr;
        g_orig_cancel_all = nullptr;
    }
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
