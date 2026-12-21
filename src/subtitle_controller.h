#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "config.h"

namespace copsub {

struct SubtitleBackend {
    std::function<uint32_t(const char*, int32_t)> show_subtitle;
    std::function<int(uint32_t)> clear_subtitle;
    std::function<int()> get_subtitle_count;
    std::function<bool()> is_scripted_conversation_playing;
};

class SubtitleController {
public:
    explicit SubtitleController(const ModConfig& cfg, SubtitleBackend backend);

    void submit(std::string text_utf8, uint64_t now_ms);
    void tick(uint64_t now_ms);
    void on_cancel_all(uint64_t now_ms);

    uint32_t active_handle() const { return active_handle_; }

private:
    static constexpr uint64_t kPendingTtlMs = 2500;

    bool is_official_busy() const;
    void clear_active();
    void display_now(const std::string& sanitized, uint64_t now_ms);
    int32_t compute_duration_ms(std::string_view sanitized) const;

    ModConfig cfg_;
    SubtitleBackend backend_;
    uint32_t active_handle_ = 0;
    uint64_t active_expires_ms_ = 0;
    std::optional<std::string> pending_text_;
    uint64_t pending_expires_ms_ = 0;
};

}  // namespace copsub
