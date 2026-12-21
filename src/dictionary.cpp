#include "dictionary.h"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace copsub {

namespace {

void append_utf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

class JsonCursor {
public:
    explicit JsonCursor(std::string_view src) : src_(src) {
        if (src_.size() >= 3 &&
            static_cast<unsigned char>(src_[0]) == 0xEF &&
            static_cast<unsigned char>(src_[1]) == 0xBB &&
            static_cast<unsigned char>(src_[2]) == 0xBF) {
            pos_ = 3;
        }
    }

    void skip_ws() {
        while (pos_ < src_.size() &&
               (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\r' || src_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool eof() const { return pos_ >= src_.size(); }
    char peek() const { return pos_ < src_.size() ? src_[pos_] : '\0'; }
    char get() { return pos_ < src_.size() ? src_[pos_++] : '\0'; }

    bool consume(char expected, std::string* err) {
        skip_ws();
        if (peek() != expected) {
            if (err) {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "expected '%c' at offset %zu", expected, pos_);
                *err = buf;
            }
            return false;
        }
        ++pos_;
        return true;
    }

    bool parse_hex4(uint32_t& out) {
        if (pos_ + 4 > src_.size()) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = src_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        out = v;
        return true;
    }

    bool parse_string(std::string& out, std::string* err) {
        skip_ws();
        if (peek() != '"') {
            if (err) *err = "expected '\"' for JSON string at offset " + std::to_string(pos_);
            return false;
        }
        ++pos_;
        out.clear();
        while (!eof()) {
            const char c = get();
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20u) {
                if (err) *err = "unescaped control character in JSON string";
                return false;
            }
            if (c == '\\') {
                if (eof()) {
                    if (err) *err = "unterminated escape sequence in JSON string";
                    return false;
                }
                const char esc = get();
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) {
                            if (err) *err = "invalid \\uXXXX escape in JSON string";
                            return false;
                        }
                        if (cp >= 0xD800u && cp <= 0xDBFFu) {
                            if (pos_ + 2 <= src_.size() && src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
                                pos_ += 2;
                                uint32_t low = 0;
                                if (!parse_hex4(low) || low < 0xDC00u || low > 0xDFFFu) {
                                    if (err) *err = "invalid UTF-16 surrogate pair in JSON string";
                                    return false;
                                }
                                cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                            } else {
                                if (err) *err = "unpaired high surrogate in JSON string";
                                return false;
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default:
                        if (err) *err = "invalid escape character in JSON string";
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        if (err) *err = "unterminated JSON string";
        return false;
    }

    bool skip_value(std::string* err, int depth = 0) {
        if (depth > 64) {
            if (err) *err = "JSON nesting too deep";
            return false;
        }
        skip_ws();
        if (eof()) {
            if (err) *err = "unexpected end of JSON";
            return false;
        }
        const char c = peek();
        if (c == '"') {
            std::string dummy;
            return parse_string(dummy, err);
        }
        if (c == '{') {
            ++pos_;
            skip_ws();
            if (peek() == '}') {
                ++pos_;
                return true;
            }
            for (;;) {
                std::string k;
                if (!parse_string(k, err)) return false;
                if (!consume(':', err)) return false;
                if (!skip_value(err, depth + 1)) return false;
                skip_ws();
                if (peek() == ',') {
                    ++pos_;
                    continue;
                }
                return consume('}', err);
            }
        }
        if (c == '[') {
            ++pos_;
            skip_ws();
            if (peek() == ']') {
                ++pos_;
                return true;
            }
            for (;;) {
                if (!skip_value(err, depth + 1)) return false;
                skip_ws();
                if (peek() == ',') {
                    ++pos_;
                    continue;
                }
                return consume(']', err);
            }
        }
        if (src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            return true;
        }
        if (src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            return true;
        }
        if (src_.substr(pos_, 4) == "null") {
            pos_ += 4;
            return true;
        }
        // number
        if (c == '-' || (c >= '0' && c <= '9')) {
            if (c == '-') ++pos_;
            size_t digits = 0;
            while (!eof() && src_[pos_] >= '0' && src_[pos_] <= '9') {
                ++pos_;
                ++digits;
            }
            if (digits == 0) {
                if (err) *err = "invalid JSON number";
                return false;
            }
            if (!eof() && src_[pos_] == '.') {
                ++pos_;
                while (!eof() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
            }
            if (!eof() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
                ++pos_;
                if (!eof() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
                while (!eof() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
            }
            return true;
        }
        if (err) *err = "unexpected character in JSON at offset " + std::to_string(pos_);
        return false;
    }

    template <typename Fn>
    bool parse_string_map(Fn&& on_entry, std::string* err) {
        if (!consume('{', err)) return false;
        skip_ws();
        if (peek() == '}') {
            ++pos_;
            return true;
        }
        for (;;) {
            std::string k;
            std::string v;
            if (!parse_string(k, err)) return false;
            if (!consume(':', err)) return false;
            if (!parse_string(v, err)) return false;
            on_entry(k, v);
            skip_ws();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            return consume('}', err);
        }
    }

private:
    std::string_view src_;
    size_t pos_ = 0;
};

bool parse_hex_u32(std::string_view s, uint32_t& out) {
    if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s.remove_prefix(2);
    }
    if (s.empty() || s.size() > 8) return false;
    uint32_t v = 0;
    for (char c : s) {
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
        else return false;
    }
    out = v;
    return true;
}

std::string normalize_sentence_key(std::string_view raw) {
    std::string out;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t plus = raw.find('+', pos);
        if (plus == std::string_view::npos) plus = raw.size();
        const std::string_view part = raw.substr(pos, plus - pos);
        uint32_t hash = 0;
        if (parse_hex_u32(part, hash)) {
            if (!out.empty()) out.push_back('+');
            out += ScannerDictionary::format_hex(hash);
        } else {
            return std::string(raw);
        }
        pos = plus + 1;
    }
    return out;
}

SpeakerRole parse_role(std::string_view s) {
    std::string low;
    low.reserve(s.size());
    for (char c : s) low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (low == "dispatch") return SpeakerRole::Dispatch;
    if (low == "officer" || low == "police" || low == "unit") return SpeakerRole::Officer;
    if (low == "heli" || low == "helico" || low == "air") return SpeakerRole::Heli;
    return SpeakerRole::Default;
}

std::string cleanup_joined_text(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    bool prev_space = true;
    for (size_t i = 0; i < raw.size(); ++i) {
        const char c = raw[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (!prev_space) {
                out.push_back(' ');
                prev_space = true;
            }
            continue;
        }
        // Remove space before . , ) ]
        if ((c == '.' || c == ',' || c == ')' || c == ']') && !out.empty() && out.back() == ' ') {
            out.pop_back();
        }
        out.push_back(c);
        prev_space = false;
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    if (!out.empty() && static_cast<unsigned char>(out[0]) >= 'a' && static_cast<unsigned char>(out[0]) <= 'z') {
        out[0] = static_cast<char>(out[0] - ('a' - 'A'));
    }
    return out;
}

}  // namespace

std::string ScannerDictionary::format_hex(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08X", v);
    return std::string(buf);
}

bool ScannerDictionary::load_from_string(std::string_view json_utf8, std::string* err_out) {
    std::unordered_map<uint32_t, SpeakerRole> next_voices;
    std::unordered_map<uint32_t, std::string> next_phrases;
    std::unordered_map<std::string, std::string> next_sentences;

    JsonCursor cur(json_utf8);
    if (!cur.consume('{', err_out)) return false;
    cur.skip_ws();
    if (cur.peek() != '}') {
        for (;;) {
            std::string key;
            if (!cur.parse_string(key, err_out)) return false;
            if (!cur.consume(':', err_out)) return false;

            if (key == "voices") {
                if (!cur.parse_string_map(
                        [&](const std::string& k, const std::string& v) {
                            uint32_t h = 0;
                            if (parse_hex_u32(k, h)) {
                                next_voices[h] = parse_role(v);
                            }
                        },
                        err_out)) {
                    return false;
                }
            } else if (key == "phrases") {
                if (!cur.parse_string_map(
                        [&](const std::string& k, const std::string& v) {
                            uint32_t h = 0;
                            if (parse_hex_u32(k, h)) {
                                next_phrases[h] = v;
                            }
                        },
                        err_out)) {
                    return false;
                }
            } else if (key == "sentences") {
                if (!cur.parse_string_map(
                        [&](const std::string& k, const std::string& v) {
                            next_sentences[normalize_sentence_key(k)] = v;
                        },
                        err_out)) {
                    return false;
                }
            } else {
                if (!cur.skip_value(err_out)) return false;
            }

            cur.skip_ws();
            if (cur.peek() == ',') {
                cur.get();
                continue;
            }
            if (!cur.consume('}', err_out)) return false;
            break;
        }
    } else {
        cur.get();
    }

    cur.skip_ws();
    if (!cur.eof()) {
        if (err_out) *err_out = "trailing data after JSON root object";
        return false;
    }

    voices_ = std::move(next_voices);
    phrases_ = std::move(next_phrases);
    sentences_ = std::move(next_sentences);
    return true;
}

bool ScannerDictionary::load_from_file(const std::filesystem::path& path, std::string* err_out) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        if (err_out) *err_out = "failed to open dictionary file";
        return false;
    }
    std::ostringstream ss;
    ss << file.rdbuf();
    return load_from_string(ss.str(), err_out);
}

SpeakerRole ScannerDictionary::resolve_role(uint32_t voice_hash) const {
    const auto it = voices_.find(voice_hash);
    return it != voices_.end() ? it->second : SpeakerRole::Default;
}

std::optional<std::string> ScannerDictionary::translate_sentence(
    const std::vector<PhraseEntry>& phrases) const {
    if (phrases.empty()) return std::nullopt;

    // 1. Exact sentence key from non-zero context hashes
    std::string key;
    for (const PhraseEntry& p : phrases) {
        if (p.context_hash == 0) continue;
        if (!key.empty()) key.push_back('+');
        key += format_hex(p.context_hash);
    }
    if (!key.empty()) {
        const auto it = sentences_.find(key);
        if (it != sentences_.end() && !it->second.empty()) {
            return it->second;
        }
    }

    // 2. Fragment-by-fragment fallback
    std::string joined;
    bool matched_any = false;
    for (const PhraseEntry& p : phrases) {
        if (p.context_hash == 0) continue;
        const auto it = phrases_.find(p.context_hash);
        if (it == phrases_.end() || it->second.empty()) continue;
        matched_any = true;
        if (!joined.empty()) joined.push_back(' ');
        joined += it->second;
    }
    if (!matched_any) return std::nullopt;

    std::string cleaned = cleanup_joined_text(joined);
    if (cleaned.empty()) return std::nullopt;
    return cleaned;
}

}  // namespace copsub
