#include "TimeService.h"
#include <time.h>
#include <stdlib.h>
#include <esp_sntp.h>
#include "config.h"

namespace snapdoor {

void TimeService::tick(uint32_t nowMs, bool wifiConnected) {
    portENTER_CRITICAL(&mux_);
    clock_.expire(nowMs);
    const bool needs = clock_.needsResync(nowMs);
    const ClockEstimate expected = clock_.estimate(nowMs);
    portEXIT_CRITICAL(&mux_);
    if (!wifiConnected) { sync_pending_ = false; return; }
    if (sync_pending_) {
        if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
            const time_t nowUtc = time(nullptr);
            portENTER_CRITICAL(&mux_);
            const bool validSync = clock_.onNtpSync(static_cast<int64_t>(nowUtc), nowMs);
            portEXIT_CRITICAL(&mux_);
            sync_pending_ = false;
            retry_started_ms_ = nowMs;
            retry_delay_ms_ = validSync ? 0 : cfg::RETRY_INITIAL_DELAY_MS;
            return;
        }
        if (uint32_t(nowMs - sync_started_ms_) < cfg::NTP_TIMEOUT_MS) return;
        sync_pending_ = false;
        retry_started_ms_ = nowMs;
        retry_delay_ms_ = cfg::RETRY_INITIAL_DELAY_MS;
    }
    if (expected.valid) {
        const int64_t actual = static_cast<int64_t>(time(nullptr));
        if (llabs(actual - expected.epoch_seconds) > cfg::NTP_CLOCK_DRIFT_TOLERANCE_SEC) {
            portENTER_CRITICAL(&mux_);
            clock_.invalidate();
            portEXIT_CRITICAL(&mux_);
            retry_delay_ms_ = cfg::RETRY_INITIAL_DELAY_MS;
            retry_started_ms_ = nowMs;
            return;
        }
    }
    if (!needs || uint32_t(nowMs - retry_started_ms_) < retry_delay_ms_) return;
    configTime(0, 0, cfg::NTP_SERVER, "time.google.com", "time.cloudflare.com");
    sync_pending_ = true;
    sync_started_ms_ = nowMs;
}

EventTime TimeService::eventTime(uint32_t eventMs) {
    ClockEstimate estimate;
    portENTER_CRITICAL(&mux_);
    estimate = clock_.estimate(eventMs);
    portEXIT_CRITICAL(&mux_);
    EventTime out;
    if (!estimate.valid) return out;
    const time_t utc = static_cast<time_t>(estimate.epoch_seconds);
    struct tm broken{};
    if (!gmtime_r(&utc, &broken)) return out;
    if (strftime(out.utc, sizeof(out.utc), "%Y-%m-%dT%H:%M:%SZ", &broken) != 20) return EventTime{};
    out.valid = true;
    return out;
}

bool TimeService::valid(uint32_t nowMs) {
    portENTER_CRITICAL(&mux_);
    const bool result = clock_.estimate(nowMs).valid;
    portEXIT_CRITICAL(&mux_);
    return result;
}

uint32_t TimeService::rollbacks() {
    portENTER_CRITICAL(&mux_);
    const uint32_t result = clock_.rollbacks();
    portEXIT_CRITICAL(&mux_);
    return result;
}

} // namespace snapdoor
