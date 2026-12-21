#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace copsub {

enum class SpeakerRole {
    Default,
    Dispatch,
    Officer,
    Heli,
};

struct PhraseEntry {
    uint32_t voice_hash = 0;
    uint32_t context_hash = 0;
    uint32_t category = 0;
    uint32_t flags = 0;
};

struct CompiledTemplate {
    std::vector<std::string> literals_lower;  // size == slots.size() + 1
    std::vector<std::string> slot_names;
    std::string fr_pattern;
    size_t anchor_len = 0;
};

struct LocationRules {
    bool enabled = false;
    std::string in_prefix;          // e.g. "à "
    std::string in_county_prefix;   // e.g. "dans le "
    std::string on_prefix;          // e.g. "sur "
    std::string on_the_prefix;      // e.g. "sur "
    std::string on_the_plural;      // e.g. "sur les "
    std::string at_prefix;          // e.g. "à "
    std::string at_the_prefix;      // e.g. "à "
    std::string near_prefix;        // e.g. "près de "
    std::string downtown;           // e.g. "en centre-ville"
    std::string connector_on;       // e.g. " sur "
    std::string connector_and;      // e.g. " et "
};

class ScannerDictionary {
public:
    bool load_from_string(std::string_view json_utf8, std::string* err_out = nullptr);
    bool load_from_file(const std::filesystem::path& path, std::string* err_out = nullptr);

    SpeakerRole resolve_role(uint32_t voice_hash) const;
    std::optional<std::string> translate_sentence(const std::vector<PhraseEntry>& phrases) const;

    std::optional<std::string> translate_english(std::string_view en_phrase) const;
    std::optional<std::string> translate_english_list(const std::vector<std::string>& en_phrases) const;

    size_t voice_count() const { return voices_.size(); }
    size_t phrase_count() const { return phrases_.size(); }
    size_t sentence_count() const { return sentences_.size(); }
    size_t exact_count() const { return exact_.size(); }
    size_t template_count() const { return templates_.size(); }
    size_t slot_group_count() const { return slots_.size(); }
    const std::string& language() const { return language_; }
    bool is_passthrough() const { return passthrough_; }

    static std::string format_hex(uint32_t v);

private:
    std::string language_ = "fr";
    bool passthrough_ = false;
    LocationRules loc_rules_;

    std::unordered_map<uint32_t, SpeakerRole> voices_;
    std::unordered_map<uint32_t, std::string> phrases_;
    std::unordered_map<std::string, std::string> sentences_;

    // v2 EN -> FR tables
    std::unordered_map<std::string, std::string> exact_;
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> slots_;
    std::unordered_map<std::string, std::vector<std::string>> slot_keys_by_len_;
    std::vector<CompiledTemplate> templates_;
};

}  // namespace copsub
