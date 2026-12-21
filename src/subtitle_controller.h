#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "config.h"

namespace copsub {

constexpr uint8_t kRouteFe = 0x01u;
constexpr uint8_t kRoutePos = 0x02u;
constexpr uint8_t kRouteAny = 0xFFu;

struct SubtitleBackend {
    std::function<uint32_t(const char*, int32_t)> show_subtitle;
    std::function<int(uint32_t)> clear_subtitle;
    std::function<int()> get_subtitle_count;
    std::function<bool()> is_scripted_conversation_playing;
    std::function<bool(uint8_t)> is_audible;
};

class SubtitleController {
public:
    explicit SubtitleController(const ModConfig& cfg, SubtitleBackend backend);

    void submit(std::string text_utf8, uint64_t now_ms);
    void submit_delayed(std::string text_utf8,
                        uint32_t delay_ms,
                        uint64_t now_ms,
                        uint8_t route_mask = kRouteAny);
    void tick(uint64_t now_ms);
    void on_cancel_all(uint64_t now_ms);

    uint32_t active_handle() const { return active_handle_; }
    size_t scheduled_count() const { return scheduled_.size(); }

private:
    struct ScheduledSubtitle {
        std::string text;
        uint64_t show_at_ms = 0;
        uint8_t route_mask = kRouteAny;
    };

    static constexpr uint64_t kPendingTtlMs = 2500;
    static constexpr size_t kMaxScheduled = 8;
    static constexpr uint32_t kMaxPreDelayMs = 15000;

    bool is_official_busy() const;
    void clear_active();
    void display_now(const std::string& sanitized, uint64_t now_ms);
    void submit_immediate_sanitized(const std::string& sanitized,
                                    uint64_t now_ms,
                                    uint8_t route_mask);
    int32_t compute_duration_ms(std::string_view sanitized) const;

    ModConfig cfg_;
    SubtitleBackend backend_;
    uint32_t active_handle_ = 0;
    uint64_t active_expires_ms_ = 0;
    std::optional<std::string> pending_text_;
    uint64_t pending_expires_ms_ = 0;
    uint8_t pending_route_mask_ = kRouteAny;
    std::vector<ScheduledSubtitle> scheduled_;
};

}  // namespace copsub
