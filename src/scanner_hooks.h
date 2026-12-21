#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace copsub {

enum class ScannerEventKind : uint8_t {
    PhraseResolved,
    PlaybackStarted,
    AllReportsCancelled,
    SpeechContextResolved,
    PhraseAppended,
};

struct ScannerEvent {
    ScannerEventKind kind = ScannerEventKind::AllReportsCancelled;
    uintptr_t sentence = 0;
    uint64_t sound_hash = 0;
    uint32_t voice_id = 0;
    uint32_t node_field18 = 0;
    uint32_t node_field4c = 0;
    uint32_t ctx_hash = 0;
    uint32_t ctx_category = 0;
    uint32_t prev_state = 0;
    uint32_t new_state = 0;
    uint32_t slot = 0;
    uint32_t delay_ms = 0;
    uint32_t table_cap = 0;
    uint32_t bus_mode = 0;
    uint32_t channel = 0;
    uint64_t timestamp_ms = 0;
    char text_a[256]{};  // resolved context/phrase string
    char text_b[64]{};   // voice name string
};

struct HookInstallReport {
    bool minhook_initialized = false;
    bool resolve_phrase_ok = false;
    bool start_playback_ok = false;
    bool cancel_all_ok = false;
    bool resolve_speech_ctx_ok = false;
    bool append_phrase_ok = false;
    bool update_emitter_ok = false;
    uintptr_t resolve_phrase_rva = 0;
    uintptr_t start_playback_rva = 0;
    uintptr_t cancel_all_rva = 0;
    uintptr_t resolve_speech_ctx_rva = 0;
    uintptr_t append_phrase_rva = 0;
    uintptr_t update_emitter_rva = 0;
    int resolve_phrase_matches = 0;
    int start_playback_matches = 0;
    int cancel_all_matches = 0;
    int resolve_speech_ctx_matches = 0;
    int append_phrase_matches = 0;
    int update_emitter_matches = 0;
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

    static bool has_speech_table();
    static bool has_heli_table();
    static bool is_emitter_hook_active();
    static uint64_t last_fe_active_ms();
    static uint64_t last_pos_active_ms();
    static bool dump_speech_table_to_file(const std::filesystem::path& out_path,
                                          size_t* out_entries = nullptr,
                                          size_t* out_variants = nullptr);
    static bool dump_heli_table_to_file(const std::filesystem::path& out_path,
                                        size_t* out_entries = nullptr,
                                        size_t* out_variants = nullptr);
    static bool dump_speech_table_at(uintptr_t table_ptr,
                                     const std::filesystem::path& out_path,
                                     size_t* out_entries = nullptr,
                                     size_t* out_variants = nullptr);
};

}  // namespace copsub
