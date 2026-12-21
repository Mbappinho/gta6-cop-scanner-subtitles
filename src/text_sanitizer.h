#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace copsub {

// Sanitizes UTF-8 text so ViceHook::hudSubtitle never rejects it:
// - replaces bytes < 0x20 and 0x7F with ASCII space
// - strips C1 control sequences (0xC2 0x80..0x9F)
// - collapses consecutive ASCII spaces and trims leading/trailing spaces
// - truncates cleanly at <= max_bytes without splitting a UTF-8 codepoint
std::string sanitize_subtitle_utf8(std::string_view input, size_t max_bytes = 510);

// Counts UTF-8 codepoints in input (ignoring continuation bytes 0x80..0xBF).
size_t count_utf8_codepoints(std::string_view input);

}  // namespace copsub
