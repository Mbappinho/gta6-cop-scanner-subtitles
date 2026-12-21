#include "subtitle_controller.h"

#include <algorithm>
#include <utility>

#include "text_sanitizer.h"

namespace copsub {

SubtitleController::SubtitleController(const ModConfig& cfg, SubtitleBackend backend)
    : cfg_(cfg), backend_(std::move(backend)) {}

bool SubtitleController::is_official_busy() const {
    if (backend_.is_scripted_conversation_playing && backend_.is_scripted_conversation_playing()) {
        return true;
    }
    if (backend_.get_subtitle_count) {
        const int count = backend_.get_subtitle_count();
        if (active_handle_ == 0 && count > 0) return true;
        if (active_handle_ != 0 && count > 1) return true;
    }
    return false;
}

void SubtitleController::clear_active() {
    if (active_handle_ != 0) {
        if (backend_.clear_subtitle) {
            backend_.clear_subtitle(active_handle_);
        }
        active_handle_ = 0;
        active_expires_ms_ = 0;
    }
}

int32_t SubtitleController::compute_duration_ms(std::string_view sanitized) const {
    const size_t chars = count_utf8_codepoints(sanitized);
    const int64_t raw = 1200 + static_cast<int64_t>(chars) * static_cast<int64_t>(cfg_.ms_per_char);
    return static_cast<int32_t>(
        std::clamp<int64_t>(raw, cfg_.min_duration_ms, cfg_.max_duration_ms));
}

void SubtitleController::display_now(const std::string& sanitized, uint64_t now_ms) {
    clear_active();
    if (!backend_.show_subtitle) return;
    const int32_t duration_ms = compute_duration_ms(sanitized);
    const uint32_t handle = backend_.show_subtitle(sanitized.c_str(), duration_ms);
    if (handle != 0) {
        active_handle_ = handle;
        active_expires_ms_ = now_ms + static_cast<uint64_t>(duration_ms);
    }
}

void SubtitleController::submit_immediate_sanitized(const std::string& sanitized,
                                                    uint64_t now_ms,
                                                    uint8_t route_mask) {
    if (backend_.is_audible && !backend_.is_audible(route_mask)) {
        return;
    }

    if (is_official_busy()) {
        // Defer instead of overwriting official mission/cutscene dialogue
        if (active_handle_ != 0 &&
            backend_.is_scripted_conversation_playing &&
            backend_.is_scripted_conversation_playing()) {
            clear_active();
        }
        pending_text_ = sanitized;
        pending_expires_ms_ = now_ms + kPendingTtlMs;
        pending_route_mask_ = route_mask;
        return;
    }

    pending_text_.reset();
    pending_expires_ms_ = 0;
    pending_route_mask_ = kRouteAny;
    display_now(sanitized, now_ms);
}

void SubtitleController::submit(std::string text_utf8, uint64_t now_ms) {
    submit_delayed(std::move(text_utf8), 0, now_ms, kRouteAny);
}

void SubtitleController::submit_delayed(std::string text_utf8,
                                        uint32_t delay_ms,
                                        uint64_t now_ms,
                                        uint8_t route_mask) {
    const std::string sanitized = sanitize_subtitle_utf8(text_utf8);
    if (sanitized.empty()) return;

    if (delay_ms == 0) {
        submit_immediate_sanitized(sanitized, now_ms, route_mask);
        return;
    }

    const uint32_t clamped_delay = std::min<uint32_t>(delay_ms, kMaxPreDelayMs);
    if (scheduled_.size() >= kMaxScheduled) {
        scheduled_.erase(scheduled_.begin());
    }
    scheduled_.push_back(ScheduledSubtitle{
        sanitized,
        now_ms + static_cast<uint64_t>(clamped_delay),
        route_mask,
    });
}

void SubtitleController::tick(uint64_t now_ms) {
    if (active_handle_ != 0) {
        if (backend_.is_scripted_conversation_playing &&
            backend_.is_scripted_conversation_playing()) {
            clear_active();
        } else if (now_ms >= active_expires_ms_) {
            active_handle_ = 0;
            active_expires_ms_ = 0;
        }
    }

    // Flush any scheduled subtitles that have reached their audio start time.
    // If multiple are due on the same tick, show only the latest one.
    bool has_due = false;
    uint64_t latest_show_at = 0;
    uint8_t latest_due_route_mask = kRouteAny;
    std::string latest_due_text;
    for (auto it = scheduled_.begin(); it != scheduled_.end();) {
        if (it->show_at_ms <= now_ms) {
            if (!has_due || it->show_at_ms >= latest_show_at) {
                has_due = true;
                latest_show_at = it->show_at_ms;
                latest_due_route_mask = it->route_mask;
                latest_due_text = std::move(it->text);
            }
            it = scheduled_.erase(it);
        } else {
            ++it;
        }
    }
    if (has_due) {
        submit_immediate_sanitized(latest_due_text, now_ms, latest_due_route_mask);
    }

    if (pending_text_.has_value()) {
        if (now_ms > pending_expires_ms_) {
            pending_text_.reset();
            pending_expires_ms_ = 0;
            pending_route_mask_ = kRouteAny;
            return;
        }
        if (!is_official_busy()) {
            if (backend_.is_audible && !backend_.is_audible(pending_route_mask_)) {
                pending_text_.reset();
                pending_expires_ms_ = 0;
                pending_route_mask_ = kRouteAny;
                return;
            }
            const std::string to_show = std::move(*pending_text_);
            pending_text_.reset();
            pending_expires_ms_ = 0;
            pending_route_mask_ = kRouteAny;
            display_now(to_show, now_ms);
        }
    }
}

void SubtitleController::on_cancel_all(uint64_t /*now_ms*/) {
    scheduled_.clear();
    pending_text_.reset();
    pending_expires_ms_ = 0;
    pending_route_mask_ = kRouteAny;
    clear_active();
}

}  // namespace copsub
