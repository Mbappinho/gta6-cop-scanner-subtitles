#include "dictionary.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace copsub {

namespace {

std::string trim_sv(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() &&
           (sv[start] == ' ' || sv[start] == '\t' || sv[start] == '\r' || sv[start] == '\n')) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start &&
           (sv[end - 1] == ' ' || sv[end - 1] == '\t' || sv[end - 1] == '\r' || sv[end - 1] == '\n')) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        if (c >= 'A' && c <= 'Z') out.push_back(static_cast<char>(c + ('a' - 'A')));
        else out.push_back(static_cast<char>(c));
    }
    return out;
}

void replace_all_case_insensitive(std::string& s, std::string_view from_lower, std::string_view to) {
    if (from_lower.empty()) return;
    std::string low = to_lower_ascii(s);
    size_t pos = 0;
    while ((pos = low.find(from_lower, pos)) != std::string::npos) {
        s.replace(pos, from_lower.size(), to);
        low.replace(pos, from_lower.size(), to_lower_ascii(to));
        pos += to.size();
    }
}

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

    bool parse_bool(bool& out, std::string* err) {
        skip_ws();
        if (src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            out = true;
            return true;
        }
        if (src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            out = false;
            return true;
        }
        if (err) *err = "expected boolean true/false at offset " + std::to_string(pos_);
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
    const std::string low = to_lower_ascii(s);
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

bool compile_template(std::string_view en_pattern,
                      std::string_view fr_pattern,
                      CompiledTemplate& out,
                      std::string* err) {
    out = CompiledTemplate{};
    out.fr_pattern = std::string(fr_pattern);

    size_t pos = 0;
    while (pos <= en_pattern.size()) {
        const size_t open = en_pattern.find('{', pos);
        if (open == std::string_view::npos) {
            std::string lit = to_lower_ascii(en_pattern.substr(pos));
            out.anchor_len += lit.size();
            out.literals_lower.push_back(std::move(lit));
            break;
        }
        const size_t close = en_pattern.find('}', open + 1);
        if (close == std::string_view::npos || close == open + 1) {
            if (err) *err = "invalid placeholder in template 'en' pattern";
            return false;
        }
        std::string lit = to_lower_ascii(en_pattern.substr(pos, open - pos));
        out.anchor_len += lit.size();
        out.literals_lower.push_back(std::move(lit));
        out.slot_names.push_back(to_lower_ascii(en_pattern.substr(open + 1, close - open - 1)));
        pos = close + 1;
    }

    if (out.slot_names.empty()) {
        if (err) *err = "template 'en' pattern must contain at least one {slot}";
        return false;
    }
    return true;
}

bool match_template_rec(
    const CompiledTemplate& tmpl,
    size_t slot_idx,
    size_t cur,
    std::string_view input_orig,
    std::string_view input_low,
    const std::unordered_map<std::string, std::vector<std::string>>& slot_keys_by_len,
    std::vector<std::string_view>& captured) {
    if (slot_idx >= tmpl.slot_names.size() || slot_idx >= 8) {
        return false;
    }

    const std::string& slot_name = tmpl.slot_names[slot_idx];
    const std::string& next_lit = tmpl.literals_lower[slot_idx + 1];
    const bool is_last = (slot_idx + 1 == tmpl.slot_names.size());

    // Prefer longest-first dictionary prefix matching when the delimiter is absent or ambiguous.
    if (next_lit.empty() || next_lit == " " || next_lit == ", ") {
        const auto kit = slot_keys_by_len.find(slot_name);
        if (kit != slot_keys_by_len.end()) {
            for (const std::string& key : kit->second) {
                if (key.empty() || cur + key.size() > input_low.size()) continue;
                if (input_low.compare(cur, key.size(), key) != 0) continue;

                const size_t after_key = cur + key.size();
                if (is_last) {
                    if (next_lit.empty()) {
                        if (after_key == input_low.size()) {
                            captured[slot_idx] = input_orig.substr(cur, key.size());
                            return true;
                        }
                    } else if (after_key + next_lit.size() == input_low.size() &&
                               input_low.compare(after_key, next_lit.size(), next_lit) == 0) {
                        captured[slot_idx] = input_orig.substr(cur, key.size());
                        return true;
                    }
                } else {
                    if (next_lit.empty()) {
                        captured[slot_idx] = input_orig.substr(cur, key.size());
                        if (match_template_rec(tmpl, slot_idx + 1, after_key,
                                               input_orig, input_low, slot_keys_by_len, captured)) {
                            return true;
                        }
                    } else if (after_key + next_lit.size() <= input_low.size() &&
                               input_low.compare(after_key, next_lit.size(), next_lit) == 0) {
                        captured[slot_idx] = input_orig.substr(cur, key.size());
                        if (match_template_rec(tmpl, slot_idx + 1, after_key + next_lit.size(),
                                               input_orig, input_low, slot_keys_by_len, captured)) {
                            return true;
                        }
                    }
                }
            }
        }
    }

    // Fallback: literal anchor search with backtracking.
    if (is_last) {
        if (input_low.size() < cur + next_lit.size()) return false;
        if (!next_lit.empty()) {
            const size_t end_pos = input_low.size() - next_lit.size();
            if (end_pos <= cur) return false;
            if (input_low.compare(end_pos, next_lit.size(), next_lit) != 0) return false;
            captured[slot_idx] = input_orig.substr(cur, end_pos - cur);
        } else {
            if (cur >= input_low.size()) return false;
            captured[slot_idx] = input_orig.substr(cur);
        }
        return true;
    }

    if (next_lit.empty()) return false;
    size_t search_pos = cur + 1;
    while (search_pos < input_low.size()) {
        const size_t found = input_low.find(next_lit, search_pos);
        if (found == std::string_view::npos) break;
        captured[slot_idx] = input_orig.substr(cur, found - cur);
        if (match_template_rec(tmpl, slot_idx + 1, found + next_lit.size(),
                               input_orig, input_low, slot_keys_by_len, captured)) {
            return true;
        }
        search_pos = found + 1;
    }
    return false;
}

bool match_template(
    const CompiledTemplate& tmpl,
    std::string_view input_orig,
    std::string_view input_low,
    const std::unordered_map<std::string, std::vector<std::string>>& slot_keys_by_len,
    std::vector<std::string_view>& captured) {
    if (tmpl.slot_names.empty() || tmpl.slot_names.size() > 8) return false;
    const std::string& prefix = tmpl.literals_lower[0];
    if (input_low.size() < prefix.size() || input_low.compare(0, prefix.size(), prefix) != 0) {
        return false;
    }
    captured.assign(tmpl.slot_names.size(), {});
    return match_template_rec(tmpl, 0, prefix.size(),
                              input_orig, input_low, slot_keys_by_len, captured);
}

bool is_location_slot(std::string_view slot_name) {
    return slot_name == "location" || slot_name == "area" || slot_name == "street" ||
           slot_name == "street crossing" || slot_name == "address" || slot_name == "unit" ||
           slot_name == "in area" || slot_name == "in location" ||
           slot_name == "at location" || slot_name == "near location" ||
           slot_name == "building name on street" ||
           slot_name == "specific building" ||
           slot_name == "specific building - enterable only" ||
           slot_name == "specific building with address - enterable only" ||
           slot_name == "compound location";
}

bool starts_with_ci(std::string_view sv, std::string_view prefix_lower) {
    if (sv.size() < prefix_lower.size()) return false;
    return to_lower_ascii(sv.substr(0, prefix_lower.size())) == prefix_lower;
}

bool ends_with_ci(std::string_view sv, std::string_view suffix_lower) {
    if (sv.size() < suffix_lower.size()) return false;
    return to_lower_ascii(sv.substr(sv.size() - suffix_lower.size())) == suffix_lower;
}

bool is_french_lang(std::string_view lang) {
    return lang == "fr" || starts_with_ci(lang, "fr-") || starts_with_ci(lang, "fr_");
}

LocationRules default_french_location_rules() {
    LocationRules r;
    r.enabled = true;
    r.in_prefix = "à ";
    r.in_county_prefix = "dans le ";
    r.on_prefix = "sur ";
    r.on_the_prefix = "sur ";
    r.on_the_plural = "sur les ";
    r.at_prefix = "à ";
    r.at_the_prefix = "à ";
    r.near_prefix = "près de ";
    r.downtown = "en centre-ville";
    r.connector_on = " sur ";
    r.connector_and = " et ";
    return r;
}

void replace_location_connectors(std::string& s, const LocationRules& rules) {
    if (!rules.connector_on.empty()) {
        replace_all_case_insensitive(s, " on ", rules.connector_on);
    }
    if (!rules.connector_and.empty()) {
        replace_all_case_insensitive(s, " and ", rules.connector_and);
    }
}

std::string translate_location_value(
    std::string_view slot_name,
    std::string val,
    const std::unordered_map<std::string, std::unordered_map<std::string, std::string>>& slots,
    const LocationRules& rules) {
    if (!rules.enabled) {
        return val;
    }
    if (slot_name == "in area" || slot_name == "in location" ||
        slot_name == "at location" || slot_name == "near location") {
        const std::string trimmed = trim_sv(val);
        if (to_lower_ascii(trimmed) == "downtown" && !rules.downtown.empty()) {
            return rules.downtown;
        }
        if (starts_with_ci(trimmed, "on the ") &&
            (!rules.on_the_prefix.empty() || !rules.on_the_plural.empty())) {
            std::string place = trim_sv(std::string_view(trimmed).substr(7));
            replace_location_connectors(place, rules);
            if ((ends_with_ci(place, "islands") || ends_with_ci(place, "keys")) &&
                !rules.on_the_plural.empty()) {
                return rules.on_the_plural + place;
            }
            if (!rules.on_the_prefix.empty()) {
                return rules.on_the_prefix + place;
            }
        }
        if (starts_with_ci(trimmed, "on ") && !rules.on_prefix.empty()) {
            std::string place = trim_sv(std::string_view(trimmed).substr(3));
            replace_location_connectors(place, rules);
            return rules.on_prefix + place;
        }
        if (starts_with_ci(trimmed, "in ") &&
            (!rules.in_prefix.empty() || !rules.in_county_prefix.empty())) {
            std::string area = trim_sv(std::string_view(trimmed).substr(3));
            replace_location_connectors(area, rules);
            if (ends_with_ci(area, "county") && !rules.in_county_prefix.empty()) {
                return rules.in_county_prefix + area;
            }
            if (!rules.in_prefix.empty()) {
                return rules.in_prefix + area;
            }
        }
        if (starts_with_ci(trimmed, "at the ") && !rules.at_the_prefix.empty()) {
            const std::string rest = trim_sv(std::string_view(trimmed).substr(7));
            const std::string rest_low = to_lower_ascii(rest);

            size_t tail_pos = std::string::npos;
            for (std::string_view sep : {" in ", " on ", " at "}) {
                const size_t p = rest_low.find(sep);
                if (p != std::string::npos && (tail_pos == std::string::npos || p < tail_pos)) {
                    tail_pos = p;
                }
            }

            std::string building = (tail_pos != std::string::npos) ? trim_sv(rest.substr(0, tail_pos)) : rest;
            const std::string tail = (tail_pos != std::string::npos) ? trim_sv(rest.substr(tail_pos + 1)) : std::string{};

            bool building_translated = false;
            const auto bit = slots.find("building name");
            if (bit != slots.end()) {
                const auto bvit = bit->second.find(to_lower_ascii(building));
                if (bvit != bit->second.end()) {
                    building = bvit->second;
                    building_translated = true;
                }
            }
            if (!building_translated) {
                replace_location_connectors(building, rules);
            }

            std::string out = rules.at_the_prefix + building;
            if (!tail.empty()) {
                out.push_back(' ');
                out += translate_location_value("in area", tail, slots, rules);
            }
            return out;
        }
        if (starts_with_ci(trimmed, "at ") && !rules.at_prefix.empty()) {
            std::string place = trim_sv(std::string_view(trimmed).substr(3));
            replace_location_connectors(place, rules);
            return rules.at_prefix + place;
        }
        if (starts_with_ci(trimmed, "near ") && !rules.near_prefix.empty()) {
            std::string place = trim_sv(std::string_view(trimmed).substr(5));
            replace_location_connectors(place, rules);
            return rules.near_prefix + place;
        }
    }
    replace_location_connectors(val, rules);
    return val;
}

void cleanup_french_contractions(std::string& s) {
    replace_all_case_insensitive(s, " de un ", " d'un ");
    replace_all_case_insensitive(s, " de une ", " d'une ");
    replace_all_case_insensitive(s, " à le ", " au ");
    replace_all_case_insensitive(s, " à les ", " aux ");
    replace_all_case_insensitive(s, " de le ", " du ");
    replace_all_case_insensitive(s, " de les ", " des ");
}

std::string substitute_fr_template(std::string_view fr_pattern,
                                   const std::vector<std::string>& slot_names,
                                   const std::vector<std::string>& slot_values,
                                   bool apply_french_contractions) {
    std::string out;
    out.reserve(fr_pattern.size() + 48);
    bool has_protected_pronoun = false;

    size_t pos = 0;
    while (pos < fr_pattern.size()) {
        const size_t open = fr_pattern.find('{', pos);
        if (open == std::string_view::npos) {
            out.append(fr_pattern.substr(pos));
            break;
        }
        out.append(fr_pattern.substr(pos, open - pos));
        const size_t close = fr_pattern.find('}', open + 1);
        if (close == std::string_view::npos) {
            out.append(fr_pattern.substr(open));
            break;
        }
        const std::string key = to_lower_ascii(fr_pattern.substr(open + 1, close - open - 1));
        bool replaced = false;
        for (size_t i = 0; i < slot_names.size(); ++i) {
            if (slot_names[i] == key) {
                if (apply_french_contractions && key == "suspect object pronoun") {
                    const std::string low_val = to_lower_ascii(slot_values[i]);
                    if (low_val == "le") {
                        out.append("__COPSUB_PRON_LE__");
                        has_protected_pronoun = true;
                        replaced = true;
                        break;
                    }
                    if (low_val == "les") {
                        out.append("__COPSUB_PRON_LES__");
                        has_protected_pronoun = true;
                        replaced = true;
                        break;
                    }
                }
                out.append(slot_values[i]);
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            out.append(fr_pattern.substr(open, close - open + 1));
        }
        pos = close + 1;
    }

    std::string cleaned = cleanup_joined_text(out);
    if (apply_french_contractions) {
        cleanup_french_contractions(cleaned);
        if (has_protected_pronoun) {
            replace_all_case_insensitive(cleaned, "__copsub_pron_le__", "le");
            replace_all_case_insensitive(cleaned, "__copsub_pron_les__", "les");
        }
    }
    return cleaned;
}

}  // namespace

std::string ScannerDictionary::format_hex(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08X", v);
    return std::string(buf);
}

bool ScannerDictionary::load_from_string(std::string_view json_utf8, std::string* err_out) {
    std::string next_language = "fr";
    bool next_passthrough = false;
    bool has_location_rules = false;
    LocationRules next_loc_rules;
    std::unordered_map<uint32_t, SpeakerRole> next_voices;
    std::unordered_map<uint32_t, std::string> next_phrases;
    std::unordered_map<std::string, std::string> next_sentences;
    std::unordered_map<std::string, std::string> next_exact;
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> next_slots;
    std::vector<CompiledTemplate> next_templates;

    JsonCursor cur(json_utf8);
    if (!cur.consume('{', err_out)) return false;
    cur.skip_ws();
    if (cur.peek() != '}') {
        for (;;) {
            std::string key;
            if (!cur.parse_string(key, err_out)) return false;
            if (!cur.consume(':', err_out)) return false;

            if (key == "language") {
                std::string lang;
                if (!cur.parse_string(lang, err_out)) return false;
                lang = to_lower_ascii(trim_sv(lang));
                if (!lang.empty()) {
                    next_language = std::move(lang);
                }
            } else if (key == "passthrough") {
                if (!cur.parse_bool(next_passthrough, err_out)) return false;
            } else if (key == "location_rules") {
                has_location_rules = true;
                next_loc_rules = LocationRules{};
                next_loc_rules.enabled = true;
                if (!cur.parse_string_map(
                        [&](const std::string& k, const std::string& v) {
                            const std::string lk = to_lower_ascii(trim_sv(k));
                            if (lk == "in") next_loc_rules.in_prefix = v;
                            else if (lk == "in_county") next_loc_rules.in_county_prefix = v;
                            else if (lk == "on") next_loc_rules.on_prefix = v;
                            else if (lk == "on_the") next_loc_rules.on_the_prefix = v;
                            else if (lk == "on_the_plural") next_loc_rules.on_the_plural = v;
                            else if (lk == "at") next_loc_rules.at_prefix = v;
                            else if (lk == "at_the") next_loc_rules.at_the_prefix = v;
                            else if (lk == "near") next_loc_rules.near_prefix = v;
                            else if (lk == "downtown") next_loc_rules.downtown = v;
                            else if (lk == "connector_on") next_loc_rules.connector_on = v;
                            else if (lk == "connector_and") next_loc_rules.connector_and = v;
                        },
                        err_out)) {
                    return false;
                }
            } else if (key == "voices") {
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
            } else if (key == "exact") {
                if (!cur.parse_string_map(
                        [&](const std::string& k, const std::string& v) {
                            const std::string norm = to_lower_ascii(trim_sv(k));
                            if (!norm.empty()) {
                                next_exact[norm] = v;
                            }
                        },
                        err_out)) {
                    return false;
                }
            } else if (key == "slots") {
                if (!cur.consume('{', err_out)) return false;
                cur.skip_ws();
                if (cur.peek() != '}') {
                    for (;;) {
                        std::string slot_name;
                        if (!cur.parse_string(slot_name, err_out)) return false;
                        if (!cur.consume(':', err_out)) return false;
                        std::unordered_map<std::string, std::string> group;
                        if (!cur.parse_string_map(
                                [&](const std::string& ek, const std::string& fv) {
                                    group[to_lower_ascii(trim_sv(ek))] = fv;
                                },
                                err_out)) {
                            return false;
                        }
                        next_slots[to_lower_ascii(trim_sv(slot_name))] = std::move(group);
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
            } else if (key == "templates") {
                if (!cur.consume('[', err_out)) return false;
                cur.skip_ws();
                if (cur.peek() != ']') {
                    for (;;) {
                        std::string en_pat;
                        std::string fr_pat;
                        if (!cur.consume('{', err_out)) return false;
                        cur.skip_ws();
                        if (cur.peek() != '}') {
                            for (;;) {
                                std::string tk;
                                if (!cur.parse_string(tk, err_out)) return false;
                                if (!cur.consume(':', err_out)) return false;
                                if (tk == "en") {
                                    if (!cur.parse_string(en_pat, err_out)) return false;
                                } else if (tk == "fr") {
                                    if (!cur.parse_string(fr_pat, err_out)) return false;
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
                        CompiledTemplate ct;
                        if (!compile_template(en_pat, fr_pat, ct, err_out)) {
                            return false;
                        }
                        next_templates.push_back(std::move(ct));
                        cur.skip_ws();
                        if (cur.peek() == ',') {
                            cur.get();
                            continue;
                        }
                        if (!cur.consume(']', err_out)) return false;
                        break;
                    }
                } else {
                    cur.get();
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

    // Sort templates most-specific first (longest literal anchor length)
    std::stable_sort(next_templates.begin(), next_templates.end(),
                     [](const CompiledTemplate& a, const CompiledTemplate& b) {
                         return a.anchor_len > b.anchor_len;
                     });

    // Build descending-length key lists per slot for unambiguous adjacent multi-word matching
    std::unordered_map<std::string, std::vector<std::string>> next_slot_keys_by_len;
    for (const auto& [slot_name, group] : next_slots) {
        std::vector<std::string> keys;
        keys.reserve(group.size());
        for (const auto& [k, _] : group) {
            keys.push_back(k);
        }
        std::sort(keys.begin(), keys.end(), [](const std::string& a, const std::string& b) {
            if (a.size() != b.size()) return a.size() > b.size();
            return a < b;
        });
        next_slot_keys_by_len[slot_name] = std::move(keys);
    }

    if (!has_location_rules && is_french_lang(next_language)) {
        next_loc_rules = default_french_location_rules();
    }

    language_ = std::move(next_language);
    passthrough_ = next_passthrough;
    loc_rules_ = std::move(next_loc_rules);
    voices_ = std::move(next_voices);
    phrases_ = std::move(next_phrases);
    sentences_ = std::move(next_sentences);
    exact_ = std::move(next_exact);
    slots_ = std::move(next_slots);
    slot_keys_by_len_ = std::move(next_slot_keys_by_len);
    templates_ = std::move(next_templates);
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

std::optional<std::string> ScannerDictionary::translate_english(std::string_view en_phrase) const {
    const std::string trimmed = trim_sv(en_phrase);
    if (trimmed.empty()) return std::nullopt;

    auto try_match = [&](const std::string& candidate) -> std::optional<std::string> {
        const std::string low = to_lower_ascii(candidate);
        const auto eit = exact_.find(low);
        if (eit != exact_.end() && !eit->second.empty()) {
            return eit->second;
        }

        std::vector<std::string_view> captured;
        std::vector<std::string> values;

        for (const CompiledTemplate& tmpl : templates_) {
            if (!match_template(tmpl, candidate, low, slot_keys_by_len_, captured)) continue;

            values.clear();
            values.reserve(captured.size());
            bool all_known_slots_mapped = true;

            for (size_t i = 0; i < captured.size(); ++i) {
                const std::string& slot_name = tmpl.slot_names[i];
                std::string val = trim_sv(captured[i]);
                const std::string val_low = to_lower_ascii(val);

                const auto git = slots_.find(slot_name);
                if (git != slots_.end()) {
                    const auto vit = git->second.find(val_low);
                    if (vit != git->second.end()) {
                        values.push_back(vit->second);
                        continue;
                    }
                    // "unit name" is the only hybrid slot mixing closed air unit names with open callsigns (e.g. "7-2-4").
                    if (slot_name != "unit name") {
                        all_known_slots_mapped = false;
                        break;
                    }
                }

                if (is_location_slot(slot_name)) {
                    val = translate_location_value(slot_name, std::move(val), slots_, loc_rules_);
                }
                values.push_back(std::move(val));
            }

            if (!all_known_slots_mapped) {
                continue;
            }

            std::string result = substitute_fr_template(
                tmpl.fr_pattern, tmpl.slot_names, values, is_french_lang(language_));
            if (!result.empty()) {
                return result;
            }
        }

        return std::nullopt;
    };

    if (auto res = try_match(trimmed); res.has_value()) {
        return res;
    }

    // Some templates in the GTA 6 RAM dump omit the trailing period added at runtime.
    if (trimmed.size() > 1 && trimmed.back() == '.') {
        const std::string no_dot = trim_sv(std::string_view(trimmed).substr(0, trimmed.size() - 1));
        if (!no_dot.empty()) {
            if (auto res = try_match(no_dot); res.has_value()) {
                return res;
            }
        }
    }

    if (passthrough_) {
        std::string cleaned = cleanup_joined_text(trimmed);
        if (!cleaned.empty()) {
            return cleaned;
        }
    }

    return std::nullopt;
}

std::optional<std::string> ScannerDictionary::translate_english_list(
    const std::vector<std::string>& en_phrases) const {
    std::string joined;
    size_t non_empty = 0;
    for (const std::string& p : en_phrases) {
        const std::string t = trim_sv(p);
        if (t.empty()) continue;
        ++non_empty;
        const auto fr = translate_english(t);
        if (!fr.has_value()) {
            return std::nullopt;
        }
        if (!joined.empty()) joined.push_back(' ');
        joined += *fr;
    }
    if (non_empty == 0 || joined.empty()) return std::nullopt;
    return joined;
}

}  // namespace copsub
