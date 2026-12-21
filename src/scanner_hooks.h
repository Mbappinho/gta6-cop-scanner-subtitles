#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace copsub {

enum class ScannerEventKind : uint8_t {
    PhraseResolved,
    PlaybackStarted,
    AllReportsCancelled,
};

struct ScannerEvent {
    ScannerEventKind kind = ScannerEventKind::AllReportsCancelled;
    uintptr_t sentence = 0;
    uint32_t voice_id = 0;
    uint32_t node_field18 = 0;
    uint32_t node_field4c = 0;
    uint32_t ctx_hash = 0;
    uint32_t ctx_category = 0;
    uint32_t prev_state = 0;
    uint32_t new_state = 0;
    uint32_t slot = 0;
    uint64_t timestamp_ms = 0;
};

struct HookInstallReport {
    bool minhook_initialized = false;
    bool resolve_phrase_ok = false;
    bool start_playback_ok = false;
    bool cancel_all_ok = false;
    uintptr_t resolve_phrase_rva = 0;
    uintptr_t start_playback_rva = 0;
    uintptr_t cancel_all_rva = 0;
    int resolve_phrase_matches = 0;
    int start_playback_matches = 0;
    int cancel_all_matches = 0;
    uint32_t dropped_events = 0;
    std::string summary;
};

class ScannerHooks {
public:
    static HookInstallReport install(uintptr_t game_base);
    static void uninstall();

    // Moves all queued events into out (zero allocation inside detour callbacks).
    static void drain_events(std::vector<ScannerEvent>& out);
    static uint32_t take_dropped_count();
};

}  // namespace copsub
