#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace copsub {

struct ModConfig {
    bool enabled = true;
    bool show_speaker_prefix = true;
    std::string prefix_dispatch = "[Dispatch]";
    std::string prefix_officer = "[Police]";
    std::string prefix_heli = "[Hélico]";
    std::string prefix_default = "[Radio Police]";
    std::string dictionary_file = "cop-scanner-fr.json";
    int min_duration_ms = 2500;
    int max_duration_ms = 9000;
    int ms_per_char = 65;
    bool only_when_audible = true;
    bool include_nearby_npc_radio = false;
    bool debug_log = false;
    bool debug_show_unmapped = false;
};

ModConfig parse_config_ini(std::string_view content);
ModConfig load_config_file(const std::filesystem::path& path);

}  // namespace copsub
