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

class ScannerDictionary {
public:
    bool load_from_string(std::string_view json_utf8, std::string* err_out = nullptr);
    bool load_from_file(const std::filesystem::path& path, std::string* err_out = nullptr);

    SpeakerRole resolve_role(uint32_t voice_hash) const;
    std::optional<std::string> translate_sentence(const std::vector<PhraseEntry>& phrases) const;

    size_t voice_count() const { return voices_.size(); }
    size_t phrase_count() const { return phrases_.size(); }
    size_t sentence_count() const { return sentences_.size(); }

    static std::string format_hex(uint32_t v);

private:
    std::unordered_map<uint32_t, SpeakerRole> voices_;
    std::unordered_map<uint32_t, std::string> phrases_;
    std::unordered_map<std::string, std::string> sentences_;
};

}  // namespace copsub
