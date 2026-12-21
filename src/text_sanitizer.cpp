#include "text_sanitizer.h"

namespace copsub {

namespace {

size_t utf8_sequence_len(unsigned char lead) {
    if ((lead & 0x80u) == 0) return 1;
    if ((lead & 0xE0u) == 0xC0u) return 2;
    if ((lead & 0xF0u) == 0xE0u) return 3;
    if ((lead & 0xF8u) == 0xF0u) return 4;
    return 0;  // unexpected continuation or invalid byte
}

}  // namespace

std::string sanitize_subtitle_utf8(std::string_view input, size_t max_bytes) {
    std::string out;
    out.reserve(input.size() < max_bytes ? input.size() : max_bytes);

    bool prev_space = true;  // trims leading spaces automatically
    size_t i = 0;
    while (i < input.size()) {
        const unsigned char b = static_cast<unsigned char>(input[i]);

        // Replace ASCII control chars and DEL with space
        if (b < 0x20u || b == 0x7Fu) {
            if (!prev_space) {
                out.push_back(' ');
                prev_space = true;
            }
            ++i;
            continue;
        }

        // Collapse ASCII spaces
        if (b == ' ') {
            if (!prev_space) {
                out.push_back(' ');
                prev_space = true;
            }
            ++i;
            continue;
        }

        // Strip UTF-8 C1 controls (U+0080..U+009F = 0xC2 0x80..0x9F)
        if (b == 0xC2u && i + 1 < input.size()) {
            const unsigned char b2 = static_cast<unsigned char>(input[i + 1]);
            if (b2 >= 0x80u && b2 <= 0x9Fu) {
                i += 2;
                continue;
            }
        }

        const size_t seq_len = utf8_sequence_len(b);
        if (seq_len == 0 || i + seq_len > input.size()) {
            // Skip stray continuation or truncated trailing sequence
            ++i;
            continue;
        }

        bool valid_cont = true;
        for (size_t k = 1; k < seq_len; ++k) {
            const unsigned char c = static_cast<unsigned char>(input[i + k]);
            if ((c & 0xC0u) != 0x80u) {
                valid_cont = false;
                break;
            }
        }
        if (!valid_cont) {
            ++i;
            continue;
        }

        out.append(input.data() + i, seq_len);
        prev_space = false;
        i += seq_len;
    }

    // Trim trailing space
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }

    // Truncate cleanly at UTF-8 codepoint boundary
    if (out.size() > max_bytes) {
        size_t cut = max_bytes;
        // Back off continuation bytes
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0u) == 0x80u) {
            --cut;
        }
        // Check if byte at cut starts a sequence that extends past max_bytes
        if (cut < out.size()) {
            const size_t need = utf8_sequence_len(static_cast<unsigned char>(out[cut]));
            if (need == 0 || cut + need > max_bytes) {
                // leave cut right before this incomplete sequence
            } else {
                cut += need;
            }
        }
        out.resize(cut);
        while (!out.empty() && out.back() == ' ') {
            out.pop_back();
        }
    }

    return out;
}

size_t count_utf8_codepoints(std::string_view input) {
    size_t count = 0;
    for (unsigned char b : input) {
        if ((b & 0xC0u) != 0x80u) {
            ++count;
        }
    }
    return count;
}

}  // namespace copsub
