#include "NetworkRuntime.h"
#include "config.h"
#include <ArduinoJson.h>
#include <string.h>

#if __has_include("secrets.h")
#include "secrets.h"
#define SNAPDOOR_HAS_LOCAL_SECRETS 1
#else
#define SNAPDOOR_HAS_LOCAL_SECRETS 0
#endif

namespace snapdoor {

bool NetworkRuntime::configureCloud(const CloudEndpoint& firebase, const CloudEndpoint& supabase) {
    if (task_ || requests_ || frame_gate_) return false;
    const CloudEndpoint* endpoints[] = {&firebase, &supabase};
    bool any = false;
    for (const CloudEndpoint* e : endpoints) {
        if (!validHost(e->host) || !validToken(e->device_token) ||
            !e->root_ca || !strstr(e->root_ca, "-----BEGIN CERTIFICATE-----") ||
            !strstr(e->root_ca, "-----END CERTIFICATE-----") ||
            !PendingStore::validId(e->device_id))
            continue;
#if defined(ARDUINO) && !defined(SNAPDOOR_TEST_PROFILE)
        if (strncmp(e->device_token, "MOCK-ONLY-", 10) == 0) continue;
#endif
        any = true;
    }
    if (!any) return false;
    settings_.firebase = firebase;
    settings_.supabase = supabase;
    provisioned_.store(true);
    return true;
}

bool NetworkRuntime::ready() const {
    return provisioned_.load() && task_ && requests_ && frame_gate_;
}

bool NetworkRuntime::readyFor(const EventRecord& event) const {
    if (!ready()) return false;
    const CloudEndpoint* endpoints[] = {&settings_.firebase, &settings_.supabase};
    for (const CloudEndpoint* e : endpoints) {
        if (!validHost(e->host) || !validToken(e->device_token) ||
            !e->root_ca || !strstr(e->root_ca, "-----BEGIN CERTIFICATE-----") ||
            !strstr(e->root_ca, "-----END CERTIFICATE-----") ||
            !PendingStore::validId(e->device_id)) continue;
        const size_t n = strlen(e->device_id);
        if (strlen(event.event_id) > n + 1 &&
            strncmp(event.event_id, e->device_id, n) == 0 && event.event_id[n] == '-')
            return true;
    }
    return false;
}

bool NetworkRuntime::reserve() {
    return ready() && xSemaphoreTake(frame_gate_, portMAX_DELAY) == pdTRUE;
}

void NetworkRuntime::release() {
    if (frame_gate_) xSemaphoreGive(frame_gate_);
}

HandoffResult NetworkRuntime::submit(EventRecord& event, const CameraFrame* frame) {
    if (!ready()) return HandoffResult::Unavailable;
    SemaphoreHandle_t complete = xSemaphoreCreateBinary();
    if (!complete) return HandoffResult::Failed;
    Request request{event, frame, complete, {}};
    Request* pointer = &request;
    if (xQueueSend(requests_, &pointer, 0) != pdTRUE) {
        vSemaphoreDelete(complete);
        return HandoffResult::Failed;
    }
    // No caller timeout: the frame and request are stack-owned until the
    // network task has stopped reading both and signals completion.
    xSemaphoreTake(complete, portMAX_DELAY);
    vSemaphoreDelete(complete);
    event = request.event;
    return request.result.disposition == SyncDisposition::Synced ||
           request.result.disposition == SyncDisposition::Pending ? HandoffResult::Accepted :
           request.result.pending == PendingResult::NoSpace ||
           request.result.pending == PendingResult::WriteFailed ||
           request.result.pending == PendingResult::Unavailable ? HandoffResult::StorageError :
           HandoffResult::Failed;
}

bool NetworkRuntime::begin() {
    if (task_) return true;
    if (!requests_) requests_ = xQueueCreate(cfg::NETWORK_HANDOFF_QUEUE_SIZE, sizeof(Request*));
    if (!control_requests_)
        control_requests_ = xQueueCreate(cfg::CONTROL_REQUEST_QUEUE_SIZE, sizeof(ControlRequest));
    if (!control_results_)
        control_results_ = xQueueCreate(cfg::CONTROL_RESULT_QUEUE_SIZE, sizeof(ControlResult));
    if (!control_snapshots_)
        control_snapshots_ = xQueueCreate(1, sizeof(ControlSnapshot));
    if (!remote_completions_)
        remote_completions_ = xQueueCreate(1, sizeof(RemoteCaptureCompletion));
    if (!frame_gate_) {
        frame_gate_ = xSemaphoreCreateBinary();
        if (frame_gate_) xSemaphoreGive(frame_gate_);
    }
    if (!requests_ || !frame_gate_ || !control_requests_ || !control_results_ ||
        !control_snapshots_ || !remote_completions_) return false;
    ledger_ready_ = ledger_.begin();
    if (!ledger_ready_) Serial.println("COMMAND_LEDGER_UNAVAILABLE: remote commands blocked");
    return xTaskCreate(taskEntry, "network", cfg::NETWORK_TASK_STACK_BYTES,
                       this, cfg::NETWORK_TASK_PRIORITY, &task_) == pdPASS;
}

bool NetworkRuntime::completeRemoteCapture(const RemoteCaptureCompletion& result) {
    return remote_completions_ && xQueueSend(remote_completions_, &result, 0) == pdTRUE;
}

bool NetworkRuntime::takeControlRequest(ControlRequest& request) {
    return control_requests_ && xQueueReceive(control_requests_, &request, 0) == pdTRUE;
}

bool NetworkRuntime::submitControlResult(const ControlResult& result) {
    return control_results_ && xQueueSend(control_results_, &result, 0) == pdTRUE;
}

void NetworkRuntime::publishControlSnapshot(const ControlSnapshot& snapshot) {
    if (control_snapshots_) xQueueOverwrite(control_snapshots_, &snapshot);
}

bool NetworkRuntime::controlEndpointReady() const {
    const CloudEndpoint& e = settings_.firebase; // Config authority: Firebase only (P-014).
    if (!provisioned_.load() || !validHost(e.host) || !validToken(e.device_token) ||
        !e.root_ca || !strstr(e.root_ca, "-----BEGIN CERTIFICATE-----") ||
        !strstr(e.root_ca, "-----END CERTIFICATE-----") ||
        !PendingStore::validId(e.device_id)) return false;
#if defined(ARDUINO) && !defined(SNAPDOOR_TEST_PROFILE)
    if (strncmp(e.device_token, "MOCK-ONLY-", 10) == 0) return false;
#endif
    return true;
}

void NetworkRuntime::finishCommand(CommandOutcome outcome, const char* errorCode) {
    if (!command_active_) return;
    if (!commands_.finish(active_command_, outcome, errorCode)) {
        // The persisted IN_PROGRESS marker prevents re-execution after reset.
        if (!commands_.recover(active_command_))
            Serial.println("COMMAND_LEDGER_WRITE_FAILED: ACK deferred");
    }
    capture_queued_ = false;
}

void NetworkRuntime::sendCommandAck(bool wifiConnected, bool timeValid) {
    if (!command_active_ || active_command_.stage == CommandStage::InProgress ||
        active_command_.stage == CommandStage::Acked || !controlEndpointReady()) return;
    const HttpResult result = control_client_.sendAck(settings_.firebase, active_command_,
                                                       wifiConnected, timeValid);
    if (result.error == HttpError::None) {
        if (commands_.markAcked(active_command_)) command_active_ = false;
    } else if (result.error == HttpError::Unauthorized || result.error == HttpError::Forbidden) {
        auth_blocked_ = true;
    }
}

bool NetworkRuntime::controlTick(uint32_t now, bool wifiConnected, bool timeValid) {
    ControlResult response{};
    if (control_results_ && xQueueReceive(control_results_, &response, 0) == pdTRUE) {
        if (response.type == ControlResultType::ConfigApplied) {
            config_inflight_ = false;
            config_stale_ = response.config_apply != ConfigApply::Applied &&
                            response.config_apply != ConfigApply::Unchanged;
            Serial.printf("REMOTE_CONFIG_APPLY=%u\n", static_cast<unsigned>(response.config_apply));
        } else if (command_active_ &&
                   strcmp(response.command_id, active_command_.command_id) == 0) {
            if (response.type == ControlResultType::CaptureQueued) capture_queued_ = true;
            else finishCommand(response.outcome, response.error_code);
        }
    }
    RemoteCaptureCompletion capture{};
    if (remote_completions_ &&
        xQueueReceive(remote_completions_, &capture, 0) == pdTRUE &&
        command_active_ && capture_queued_ &&
        strcmp(capture.command_id, active_command_.command_id) == 0) {
        if (capture.error_code[0])
            finishCommand(CommandOutcome::Rejected, capture.error_code);
        else if (capture.process == CaptureProcessResult::Accepted &&
            capture.image == ImageStatus::Ok &&
            (capture.sync == SyncStatus::Synced || capture.sync == SyncStatus::Pending))
            finishCommand(CommandOutcome::Executed, nullptr);
        else
            finishCommand(CommandOutcome::Failed,
                          capture.image == ImageStatus::Error ? "CAMERA_ERROR" : "STORAGE_ERROR");
    }
    if (!controlEndpointReady() || auth_blocked_ || !wifiConnected || !timeValid) {
        config_stale_ = true;
        return false;
    }
    if (command_active_ && active_command_.stage != CommandStage::InProgress &&
        uint32_t(now - last_ack_ms_) >= cfg::RETRY_INITIAL_DELAY_MS) {
        last_ack_ms_ = now;
        sendCommandAck(wifiConnected, timeValid);
        return true;
    }
    // Poll commands before config/replay, while event uploads are handled above.
    if (!command_active_ && ledger_ready_ &&
        uint32_t(now - last_command_ms_) >= cfg::COMMAND_POLL_INTERVAL_MS) {
        last_command_ms_ = now;
        char body[cfg::HTTP_MAX_RESPONSE_BYTES + 1]{};
        const HttpResult result = control_client_.fetchCommands(settings_.firebase, wifiConnected,
                                                                 timeValid, body, sizeof(body));
        if (result.error == HttpError::Unauthorized || result.error == HttpError::Forbidden)
            auth_blocked_ = true;
        if (result.error != HttpError::AckUnverified) return true;
        JsonDocument doc;
        if (deserializeJson(doc, body) || !doc["commands"].is<JsonArray>()) return true;
        const uint32_t receivedMs = millis();
        const EventTime nowUtc = time_.eventTime(receivedMs);
        unsigned examined = 0;
        for (JsonVariantConst item : doc["commands"].as<JsonArrayConst>()) {
            if (++examined > cfg::COMMANDS_PER_POLL_LIMIT) break;
            char serialized[513]{};
            if (serializeJson(item, serialized, sizeof(serialized)) == 0) continue;
            RemoteCommand command{};
            if (!CommandManager::parse(serialized, command)) {
                JsonObjectConst malformed = item.as<JsonObjectConst>();
                const char* id = malformed["command_id"].as<const char*>();
                const char* device = malformed["device_id"].as<const char*>();
                if (id && device && strcmp(device, settings_.firebase.device_id) == 0 &&
                    strlen(id) < sizeof(CommandEntry::command_id) &&
                    PendingStore::validId(id)) {
                    CommandEntry rejected{};
                    strcpy(rejected.command_id, id);
                    rejected.stage = CommandStage::Finished;
                    rejected.outcome = CommandOutcome::Rejected;
                    strcpy(rejected.error_code, "MALFORMED_COMMAND");
                    const HttpResult ack = control_client_.sendAck(settings_.firebase, rejected,
                                                                    wifiConnected, timeValid);
                    if (ack.error == HttpError::Unauthorized ||
                        ack.error == HttpError::Forbidden) auth_blocked_ = true;
                    break; // one follow-up HTTP transaction per poll
                }
                continue;
            }
            CommandEntry entry{};
            const CommandDecision decision = commands_.accept(
                command, settings_.firebase.device_id, nowUtc.valid ? nowUtc.utc : nullptr, entry);
            if (decision == CommandDecision::Accepted) {
                active_command_ = entry;
                command_active_ = true;
                ControlRequest request{};
                request.type = command.type == CommandType::TestBuzzer
                    ? ControlRequestType::TestBuzzer : ControlRequestType::TestCapture;
                strcpy(request.command_id, command.command_id);
                if (!CommandManager::makeDeadline(command, nowUtc.valid ? nowUtc.utc : nullptr,
                                                  receivedMs, request.deadline)) {
                    finishCommand(CommandOutcome::Rejected, "CLOCK_INVALID");
                    break;
                }
                const uint32_t queuedMs = millis();
                const EventTime queuedUtc = time_.eventTime(queuedMs);
                const ExecutionDecision due = CommandManager::checkExecution(
                    request.deadline, request.command_id, settings_.firebase.device_id,
                    queuedUtc.valid ? queuedUtc.utc : nullptr, queuedMs, true);
                if (due != ExecutionDecision::Allowed) {
                    finishCommand(CommandOutcome::Rejected, CommandManager::executionError(due));
                    break;
                }
                if (xQueueSend(control_requests_, &request, 0) != pdTRUE)
                    finishCommand(CommandOutcome::Failed, "QUEUE_FULL");
                break;
            }
            if (decision == CommandDecision::Duplicate) {
                if (entry.stage == CommandStage::Acked) continue;
                if (entry.stage == CommandStage::InProgress && !commands_.recover(entry)) continue;
                active_command_ = entry;
                command_active_ = true;
                break;
            }
            if (decision == CommandDecision::Expired || decision == CommandDecision::WrongDevice ||
                decision == CommandDecision::Conflict || decision == CommandDecision::ClockInvalid) {
                CommandEntry rejected{};
                strcpy(rejected.command_id, command.command_id);
                rejected.stage = CommandStage::Finished;
                rejected.outcome = CommandOutcome::Rejected;
                snprintf(rejected.error_code, sizeof(rejected.error_code), "%s",
                         decision == CommandDecision::Expired ? "EXPIRED" :
                         decision == CommandDecision::WrongDevice ? "WRONG_DEVICE" :
                         decision == CommandDecision::Conflict ? "ID_CONFLICT" : "CLOCK_INVALID");
                const HttpResult ack = control_client_.sendAck(settings_.firebase, rejected,
                                                               wifiConnected, timeValid);
                if (ack.error == HttpError::Unauthorized || ack.error == HttpError::Forbidden)
                    auth_blocked_ = true;
                break;
            }
        }
        return true;
    }
    if (!config_inflight_ &&
        uint32_t(now - last_config_ms_) >= cfg::CONFIG_POLL_INTERVAL_MS) {
        last_config_ms_ = now;
        char body[ConfigManager::kMaxStoredBytes]{};
        const HttpResult result = control_client_.fetchConfig(settings_.firebase, wifiConnected,
                                                               timeValid, body, sizeof(body));
        if (result.error == HttpError::Unauthorized || result.error == HttpError::Forbidden)
            auth_blocked_ = true;
        if (result.error == HttpError::AckUnverified) {
            ControlRequest request{};
            request.type = ControlRequestType::ApplyConfig;
            strcpy(request.config_json, body);
            config_inflight_ = xQueueSend(control_requests_, &request, 0) == pdTRUE;
        } else config_stale_ = true;
        return true;
    }
    if (uint32_t(now - last_heartbeat_ms_) >= cfg::HEARTBEAT_INTERVAL_MS) {
        last_heartbeat_ms_ = now;
        ControlSnapshot snapshot{};
        if (xQueuePeek(control_snapshots_, &snapshot, 0) != pdTRUE) return false;
        HeartbeatSnapshot heartbeat{};
        snprintf(heartbeat.device_id, sizeof(heartbeat.device_id), "%s",
                 settings_.firebase.device_id);
        strcpy(heartbeat.boot_id, snapshot.boot_id);
        heartbeat.uptime_ms = now;
        heartbeat.door = snapshot.door;
        heartbeat.applied = snapshot.applied;
        heartbeat.config_stale = config_stale_;
        heartbeat.wifi_connected = wifiConnected;
        const EventTime utc = time_.eventTime(now);
        heartbeat.time_valid = utc.valid;
        if (utc.valid) strcpy(heartbeat.timestamp_utc, utc.utc);
        if (sd_.begin() == SdInitResult::Ok) {
            const RecoveryReport recovery = sd_.recover();
            heartbeat.sd_verified = recovery.complete;
            if (recovery.complete) heartbeat.pending_count = recovery.ready;
        }
        const HttpResult result = control_client_.sendHeartbeat(settings_.firebase, heartbeat,
                                                                 wifiConnected, timeValid);
        if (result.error == HttpError::Unauthorized || result.error == HttpError::Forbidden)
            auth_blocked_ = true;
        Serial.printf("HEARTBEAT_HTTP=%d status=%d\n",
                      static_cast<int>(result.error), result.status);
        return true;
    }
    return false;
}

void NetworkRuntime::taskEntry(void* arg) { static_cast<NetworkRuntime*>(arg)->run(); }

void NetworkRuntime::run() {
#if SNAPDOOR_HAS_LOCAL_SECRETS
    wifi_.begin(SECRET_WIFI_SSID, SECRET_WIFI_PASSWORD, millis());
#else
    wifi_.begin(nullptr, nullptr, millis());
#endif
    WifiPhase previous = wifi_.phase();
    bool previousTimeValid = false;
    for (;;) {
        const uint32_t now = millis();
        wifi_.tick(now);
        time_.tick(now, wifi_.connected());
        if (wifi_.phase() != previous) {
            previous = wifi_.phase();
            const WifiCounters count = wifi_.counters();
            Serial.printf("WIFI_PHASE=%u attempts=%lu losses=%lu retries=%lu timeouts=%lu\n",
                          static_cast<unsigned>(previous),
                          static_cast<unsigned long>(count.attempts),
                          static_cast<unsigned long>(count.losses),
                          static_cast<unsigned long>(count.retries),
                          static_cast<unsigned long>(count.timeouts));
        }
        const bool timeValid = time_.valid(now);
        if (timeValid != previousTimeValid) {
            previousTimeValid = timeValid;
            Serial.printf("TIME_VALID=%u rollback_count=%lu\n", timeValid ? 1U : 0U,
                          static_cast<unsigned long>(time_.rollbacks()));
        }
        Request* request = nullptr;
        if (requests_ && xQueueReceive(requests_, &request, 0) == pdTRUE && request) {
            settings_.wifi_connected = wifi_.connected();
#ifdef SNAPDOOR_HW_TEST_PROFILE
            settings_.tls_time_valid = settings_.wifi_connected;
#else
            settings_.tls_time_valid = timeValid;
#endif
            request->result = sync_.deliver(request->event, request->frame, settings_);
            Serial.printf("SYNC_NEW id=%s disposition=%u partial=%u uncertain=%u pending_io=%u\n",
                          request->event.event_id,
                          static_cast<unsigned>(request->result.disposition),
                          request->result.partial_cloud_commit ? 1U : 0U,
                          request->result.uncertain_cloud_commit ? 1U : 0U,
                          static_cast<unsigned>(request->result.pending));
            xSemaphoreGive(request->complete);
        } else if (controlTick(now, wifi_.connected(), timeValid)) {
            // One control-plane HTTP transaction per network iteration.
        } else if (provisioned_.load() && frame_gate_ &&
                   uxQueueMessagesWaiting(requests_) == 0 &&
                   xSemaphoreTake(frame_gate_, 0) == pdTRUE) {
            settings_.wifi_connected = wifi_.connected();
#ifdef SNAPDOOR_HW_TEST_PROFILE
            settings_.tls_time_valid = settings_.wifi_connected;
#else
            settings_.tls_time_valid = timeValid;
#endif
            const SyncResult replay = sync_.replayOne(now, esp_random(), settings_);
            if (replay.disposition != SyncDisposition::ReplayNotDue &&
                replay.disposition != SyncDisposition::ReplayEmpty) {
                Serial.printf("SYNC_REPLAY id=%s disposition=%u provider=%u pending_io=%u\n",
                              sync_.replayCursor(), static_cast<unsigned>(replay.disposition),
                              static_cast<unsigned>(replay.committed_provider),
                              static_cast<unsigned>(replay.pending));
            }
            xSemaphoreGive(frame_gate_);
        }
        vTaskDelay(pdMS_TO_TICKS(cfg::NETWORK_TICK_MS));
    }
}

} // namespace snapdoor
