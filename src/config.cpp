#include "config.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace copsub {

namespace {

std::string trim(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::string to_lower_ascii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::string unquote(std::string s) {
    if (s.size() >= 2 &&
        ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        return s.substr(1, s.size() - 2);
    }
    return s;
}

bool parse_bool(std::string_view v, bool fallback) {
    const std::string low = to_lower_ascii(trim(v));
    if (low == "true" || low == "1" || low == "yes" || low == "on" || low == "oui") return true;
    if (low == "false" || low == "0" || low == "no" || low == "off" || low == "non") return false;
    return fallback;
}

int parse_int(std::string_view v, int fallback) {
    const std::string t = trim(v);
    if (t.empty()) return fallback;
    try {
        size_t idx = 0;
        const int val = std::stoi(t, &idx);
        if (idx != t.size()) return fallback;
        return val;
    } catch (...) {
        return fallback;
    }
}

}  // namespace

ModConfig parse_config_ini(std::string_view content) {
    ModConfig cfg;

    // Strip UTF-8 BOM if present
    if (content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF) {
        content.remove_prefix(3);
    }

    size_t pos = 0;
    while (pos < content.size()) {
        size_t nl = content.find('\n', pos);
        if (nl == std::string_view::npos) nl = content.size();
        std::string line = trim(content.substr(pos, nl - pos));
        pos = nl + 1;

        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') {
            continue;
        }

        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;

        const std::string key = to_lower_ascii(trim(std::string_view(line).substr(0, eq)));
        const std::string val = unquote(trim(std::string_view(line).substr(eq + 1)));
        if (key.empty()) continue;

        if (key == "enabled") {
            cfg.enabled = parse_bool(val, cfg.enabled);
        } else if (key == "show_speaker_prefix") {
            cfg.show_speaker_prefix = parse_bool(val, cfg.show_speaker_prefix);
        } else if (key == "prefix_dispatch") {
            cfg.prefix_dispatch = val;
        } else if (key == "prefix_officer") {
            cfg.prefix_officer = val;
        } else if (key == "prefix_heli") {
            cfg.prefix_heli = val;
        } else if (key == "prefix_default") {
            cfg.prefix_default = val;
        } else if (key == "dictionary_file") {
            if (!val.empty()) cfg.dictionary_file = val;
        } else if (key == "min_duration_ms") {
            cfg.min_duration_ms = parse_int(val, cfg.min_duration_ms);
        } else if (key == "max_duration_ms") {
            cfg.max_duration_ms = parse_int(val, cfg.max_duration_ms);
        } else if (key == "ms_per_char") {
            cfg.ms_per_char = parse_int(val, cfg.ms_per_char);
        } else if (key == "only_when_audible") {
            cfg.only_when_audible = parse_bool(val, cfg.only_when_audible);
        } else if (key == "include_nearby_npc_radio") {
            cfg.include_nearby_npc_radio = parse_bool(val, cfg.include_nearby_npc_radio);
        } else if (key == "debug_log") {
            cfg.debug_log = parse_bool(val, cfg.debug_log);
        } else if (key == "debug_show_unmapped") {
            cfg.debug_show_unmapped = parse_bool(val, cfg.debug_show_unmapped);
        }
    }

    if (cfg.min_duration_ms < 500) cfg.min_duration_ms = 500;
    if (cfg.max_duration_ms < cfg.min_duration_ms) cfg.max_duration_ms = cfg.min_duration_ms;
    cfg.ms_per_char = std::clamp(cfg.ms_per_char, 20, 200);

    return cfg;
}

ModConfig load_config_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return ModConfig{};
    }
    std::ostringstream ss;
    ss << file.rdbuf();
    return parse_config_ini(ss.str());
}

}  // namespace copsub
