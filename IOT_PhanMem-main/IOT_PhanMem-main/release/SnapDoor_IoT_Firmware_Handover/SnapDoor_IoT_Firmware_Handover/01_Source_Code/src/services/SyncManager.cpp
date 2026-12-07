#include "SyncManager.h"
#include <string.h>
#include "config.h"

namespace snapdoor {

bool SyncManager::configured(const CloudEndpoint& e, const char* eventId) {
    if (!validHost(e.host) || !validToken(e.device_token) ||
        !e.root_ca || !strstr(e.root_ca, "-----BEGIN CERTIFICATE-----") ||
        !strstr(e.root_ca, "-----END CERTIFICATE-----") ||
        !PendingStore::validId(e.device_id)) return false;
    if (!eventId) return true;
    const size_t n = strlen(e.device_id);
    return strlen(eventId) > n + 1 && strncmp(eventId, e.device_id, n) == 0 && eventId[n] == '-';
}

bool SyncManager::terminal(const CloudResult& r) {
    if (r.outcome == CloudOutcome::InvalidEvent || r.outcome == CloudOutcome::NoMemory) return true;
    const HttpError e = r.metadata_http.status ? r.metadata_http.error : r.image_http.error;
    return e == HttpError::BadRequest || e == HttpError::NotFound ||
           e == HttpError::Conflict || e == HttpError::PayloadTooLarge ||
           e == HttpError::InvalidEndpoint;
}

SyncResult SyncManager::sendCloud(EventRecord& event, const CameraFrame* image,
                                  const SyncSettings& settings) {
    SyncResult out;
    const bool first = configured(settings.firebase, event.event_id);
    const bool second = configured(settings.supabase, event.event_id);
    if (!first && !second) {
        out.disposition = SyncDisposition::Unprovisioned;
        event.sync_status = SyncStatus::Unverified;
        return out;
    }
    if (!settings.wifi_connected || !settings.tls_time_valid) {
        out.disposition = SyncDisposition::Unverified;
        event.sync_status = SyncStatus::Unverified;
        return out;
    }
    event.sync_status = SyncStatus::Processing;
    if (first) {
        out.firebase_attempted = true;
        out.firebase = firebase_.send(event, image, settings.firebase, true, true);
        if (out.firebase.outcome == CloudOutcome::Committed) {
            event.storage_provider = StorageProvider::Firebase;
            event.sync_status = SyncStatus::Synced;
            out.committed_provider = StorageProvider::Firebase;
            out.disposition = SyncDisposition::Synced;
            return out;
        }
        out.partial_cloud_commit = out.firebase.image_committed;
        out.uncertain_cloud_commit = out.firebase.outcome == CloudOutcome::Unverified ||
                                      out.firebase.outcome == CloudOutcome::PartialImage;
        event.prior_cloud_partial |= out.partial_cloud_commit;
        event.prior_cloud_unverified |= out.uncertain_cloud_commit;
        if (terminal(out.firebase)) {
            event.sync_status = SyncStatus::Failed;
            out.disposition = SyncDisposition::Failed;
            return out;
        }
    }
    if (second) {
        out.supabase_attempted = true;
        out.supabase = supabase_.send(event, image, settings.supabase, true, true);
        if (out.supabase.outcome == CloudOutcome::Committed) {
            event.storage_provider = StorageProvider::Supabase;
            event.sync_status = SyncStatus::Synced;
            out.committed_provider = StorageProvider::Supabase;
            out.disposition = SyncDisposition::Synced;
            return out;
        }
        out.partial_cloud_commit |= out.supabase.image_committed;
        out.uncertain_cloud_commit |= out.supabase.outcome == CloudOutcome::Unverified ||
                                       out.supabase.outcome == CloudOutcome::PartialImage;
        event.prior_cloud_partial |= out.supabase.image_committed;
        event.prior_cloud_unverified |= out.supabase.outcome == CloudOutcome::Unverified ||
                                        out.supabase.outcome == CloudOutcome::PartialImage;
        if (terminal(out.supabase)) {
            event.sync_status = SyncStatus::Failed;
            out.disposition = SyncDisposition::Failed;
            return out;
        }
    }
    event.sync_status = out.partial_cloud_commit ? SyncStatus::Partial : SyncStatus::Unverified;
    out.disposition = SyncDisposition::Unverified;
    return out;
}

SyncResult SyncManager::deliver(EventRecord& event, const CameraFrame* image,
                                const SyncSettings& settings) {
    SyncResult out = sendCloud(event, image, settings);
    if (out.disposition == SyncDisposition::Synced ||
        out.disposition == SyncDisposition::Failed ||
        out.disposition == SyncDisposition::Unprovisioned) {
        if (out.disposition == SyncDisposition::Synced) ++counters_.new_synced;
        else if (out.disposition == SyncDisposition::Failed) ++counters_.new_failed;
        else ++counters_.degraded;
        if (out.partial_cloud_commit) ++counters_.partial;
        if (out.uncertain_cloud_commit) ++counters_.uncertain;
        return out;
    }
    const char* deviceId = configured(settings.firebase, event.event_id) ? settings.firebase.device_id :
                           configured(settings.supabase, event.event_id) ? settings.supabase.device_id : nullptr;
    if (!deviceId) {
        out.disposition = SyncDisposition::Unprovisioned;
        event.sync_status = SyncStatus::Unverified;
        ++counters_.degraded;
        return out;
    }
    out.pending = pending_.save(event, image, deviceId);
    if (out.pending == PendingResult::Ok) {
        event.storage_provider = StorageProvider::SdCard;
        event.sync_status = SyncStatus::Pending;
        out.disposition = SyncDisposition::Pending;
        ++counters_.new_pending;
    } else {
        event.sync_status = SyncStatus::Failed;
        out.disposition = SyncDisposition::Failed;
        ++counters_.new_failed;
    }
    if (out.partial_cloud_commit) ++counters_.partial;
    if (out.uncertain_cloud_commit) ++counters_.uncertain;
    return out;
}

uint32_t SyncManager::retryAfterMs(const SyncResult& r) {
    uint32_t seconds = r.firebase.image_http.retry_after_sec;
    if (r.firebase.metadata_http.retry_after_sec > seconds) seconds = r.firebase.metadata_http.retry_after_sec;
    if (r.supabase.image_http.retry_after_sec > seconds) seconds = r.supabase.image_http.retry_after_sec;
    if (r.supabase.metadata_http.retry_after_sec > seconds) seconds = r.supabase.metadata_http.retry_after_sec;
    return seconds > cfg::RETRY_MAX_DELAY_MS / 1000U ? cfg::RETRY_MAX_DELAY_MS : seconds * 1000U;
}

void SyncManager::schedule(uint32_t nowMs, uint32_t jitterWord, uint32_t retryAfter) {
    if (!retry_base_ms_) retry_base_ms_ = cfg::RETRY_INITIAL_DELAY_MS;
    const uint32_t jitter = jitterWord % (retry_base_ms_ / 4U + 1U);
    uint32_t delay = retry_base_ms_ + jitter;
    if (delay > cfg::RETRY_MAX_DELAY_MS) delay = cfg::RETRY_MAX_DELAY_MS;
    if (retryAfter > delay) delay = retryAfter;
    replay_started_ms_ = nowMs;
    replay_delay_ms_ = delay;
    retry_base_ms_ = retry_base_ms_ >= cfg::RETRY_MAX_DELAY_MS / 2U
        ? cfg::RETRY_MAX_DELAY_MS : retry_base_ms_ * 2U;
}

void SyncManager::advance(const char* id) {
    if (!id || !PendingStore::validId(id)) return;
    const size_t n = strlen(id);
    memcpy(cursor_, id, n + 1);
}

SyncResult SyncManager::replayOne(uint32_t nowMs, uint32_t jitterWord,
                                  const SyncSettings& settings) {
    SyncResult out;
    if (replay_delay_ms_ && uint32_t(nowMs - replay_started_ms_) < replay_delay_ms_) {
        out.disposition = SyncDisposition::ReplayNotDue;
        return out;
    }
    if (!configured(settings.firebase) && !configured(settings.supabase)) {
        out.disposition = SyncDisposition::Unprovisioned;
        schedule(nowMs, jitterWord, 0);
        return out;
    }
    if (!settings.wifi_connected || !settings.tls_time_valid) {
        retry_base_ms_ = 0;
        replay_delay_ms_ = 0;
        out.disposition = SyncDisposition::ReplayNotDue;
        return out;
    }
    char id[65]{};
    const PendingResult next = pending_.next(cursor_, id, sizeof(id));
    if (next == PendingResult::Missing) {
        cursor_[0] = 0;
        replay_started_ms_ = nowMs;
        replay_delay_ms_ = cfg::PENDING_SCAN_INTERVAL_MS;
        out.disposition = SyncDisposition::ReplayEmpty;
        return out;
    }
    if (id[0]) advance(id);
    if (next != PendingResult::Ok || !id[0]) {
        out.pending = next;
        out.disposition = SyncDisposition::ReplayInvalid;
        ++counters_.replay_invalid;
        if (next == PendingResult::Unavailable || next == PendingResult::ReadFailed)
            schedule(nowMs, jitterWord, 0);
        else {
            replay_started_ms_ = nowMs;
            replay_delay_ms_ = cfg::PENDING_SCAN_INTERVAL_MS;
        }
        return out;
    }
    EventRecord event;
    CameraFrame image;
    out.pending = pending_.load(id, event, image);
    if (out.pending != PendingResult::Ok || strcmp(event.event_id, id) != 0) {
        out.disposition = SyncDisposition::ReplayInvalid;
        ++counters_.replay_invalid;
        replay_started_ms_ = nowMs;
        replay_delay_ms_ = cfg::PENDING_SCAN_INTERVAL_MS;
        return out;
    }
    out = sendCloud(event, image.valid() ? &image : nullptr, settings);
    if (out.disposition == SyncDisposition::Synced) {
        out.pending = pending_.acknowledge(id, out.committed_provider);
        if (out.pending != PendingResult::Ok) {
            out.disposition = SyncDisposition::LocalAckFailed;
            ++counters_.local_ack_failed;
            schedule(nowMs, jitterWord, 0);
        } else {
            ++counters_.replay_synced;
            retry_base_ms_ = 0;
            replay_started_ms_ = nowMs;
            replay_delay_ms_ = cfg::PENDING_SCAN_INTERVAL_MS;
        }
    } else if (out.disposition == SyncDisposition::Failed) {
        ++counters_.replay_failed;
        // A deterministic schema/payload conflict must not be replayed forever.
        // Keep the .ready record and append a non-destructive block marker.
        out.pending = pending_.block(id);
        if (out.pending == PendingResult::Ok) {
            replay_started_ms_ = nowMs;
            replay_delay_ms_ = cfg::PENDING_SCAN_INTERVAL_MS;
        } else schedule(nowMs, jitterWord, 0);
    } else {
        schedule(nowMs, jitterWord, retryAfterMs(out));
    }
    return out;
}

} // namespace snapdoor
