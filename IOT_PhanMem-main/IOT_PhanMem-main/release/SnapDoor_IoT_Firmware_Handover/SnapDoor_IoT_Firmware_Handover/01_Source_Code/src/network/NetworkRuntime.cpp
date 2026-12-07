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
    if (!local_http_task_) {
        xTaskCreate(localHttpTaskEntry, "local_http", 12288, this, 1, &local_http_task_);
    }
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

const CloudEndpoint& NetworkRuntime::controlEndpoint() const {
    return validHost(settings_.firebase.host) ? settings_.firebase : settings_.supabase;
}

bool NetworkRuntime::controlEndpointReady() const {
    const CloudEndpoint& e = settings_.firebase; // Only poll control-plane when primary URL is configured.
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
    const HttpResult result = control_client_.sendAck(controlEndpoint(), active_command_,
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
        const HttpResult result = control_client_.fetchCommands(controlEndpoint(), wifiConnected,
                                                                 timeValid, body, sizeof(body));
        if (result.error == HttpError::Unauthorized || result.error == HttpError::Forbidden)
            auth_blocked_ = true;
        if (result.error != HttpError::AckUnverified) return true;
        JsonDocument doc;
        if (deserializeJson(doc, body) || !doc["commands"].is<JsonArray>()) return true;
        if (doc["stream_requested"].as<bool>()) {
            if (live_stream_until_ms_ == 0) Serial.println("LIVE_STREAM_REQUESTED=1");
            live_stream_until_ms_ = now + 15000U;
        } else {
            live_stream_until_ms_ = 0;
        }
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
                if (id && device && strcmp(device, controlEndpoint().device_id) == 0 &&
                    strlen(id) < sizeof(CommandEntry::command_id) &&
                    PendingStore::validId(id)) {
                    CommandEntry rejected{};
                    strcpy(rejected.command_id, id);
                    rejected.stage = CommandStage::Finished;
                    rejected.outcome = CommandOutcome::Rejected;
                    strcpy(rejected.error_code, "MALFORMED_COMMAND");
                    const HttpResult ack = control_client_.sendAck(controlEndpoint(), rejected,
                                                                    wifiConnected, timeValid);
                    if (ack.error == HttpError::Unauthorized ||
                        ack.error == HttpError::Forbidden) auth_blocked_ = true;
                    break; // one follow-up HTTP transaction per poll
                }
                continue;
            }
            CommandEntry entry{};
            const CommandDecision decision = commands_.accept(
                command, controlEndpoint().device_id, nowUtc.valid ? nowUtc.utc : nullptr, entry);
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
                    request.deadline, request.command_id, controlEndpoint().device_id,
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
                const HttpResult ack = control_client_.sendAck(controlEndpoint(), rejected,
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
        const HttpResult result = control_client_.fetchConfig(controlEndpoint(), wifiConnected,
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
                 controlEndpoint().device_id);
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
        const HttpResult result = control_client_.sendHeartbeat(controlEndpoint(), heartbeat,
                                                                 wifiConnected, timeValid);
        if (result.error == HttpError::Unauthorized || result.error == HttpError::Forbidden)
            auth_blocked_ = true;
        Serial.printf("HEARTBEAT_HTTP=%d status=%d\n",
                      static_cast<int>(result.error), result.status);
        return true;
    }
    return false;
}

bool NetworkRuntime::pushLiveFrame(uint32_t now, bool wifiConnected, bool timeValid) {
    if (!stream_camera_ || !controlEndpointReady() || !wifiConnected || !timeValid) return false;
    last_stream_frame_ms_ = now;
    if (!stream_camera_->ready() && stream_camera_->begin() != CameraResult::Ok) {
        Serial.println("LIVE_CAM_INIT_FAILED");
        return false;
    }
    CameraFrame frame;
    if (stream_camera_->capture(frame) != CameraResult::Ok || !frame.valid() ||
        frame.size() > cfg::CAMERA_MAX_JPEG_BYTES) {
        return false;
    }
    const CloudEndpoint& ep = controlEndpoint();
    char path[180]{};
    const char* base = (ep.base_path && ep.base_path[0] == '/')
                           ? ep.base_path
                           : "";
    const int p = snprintf(path, sizeof(path), "%s/api/devices/%s/stream/frame",
                           base, ep.device_id);
    if (p <= 0 || static_cast<size_t>(p) >= sizeof(path)) return false;

    HttpRequest req{};
    req.method = HttpMethod::Post;
    req.host = ep.host;
    req.path = path;
    req.root_ca = ep.root_ca;
    req.bearer_token = ep.device_token;
    req.body_type = BodyType::Jpeg;
    req.body = frame.data();
    req.body_length = frame.size();
    char response[192]{};
    const HttpResult res = https_.request(req, response, sizeof(response), wifiConnected, timeValid);
    Serial.printf("LIVE_FRAME status=%d err=%d bytes=%u\n",
                  res.status, static_cast<int>(res.error), static_cast<unsigned>(frame.size()));
    if (res.status == 200 && response[0]) {
        JsonDocument doc;
        if (!deserializeJson(doc, response)) {
            if (doc["active"].as<bool>()) {
                live_stream_until_ms_ = millis() + 10000U;
            } else {
                live_stream_until_ms_ = 0;
            }
        }
    }
    return res.status == 200;
}

void NetworkRuntime::serviceLocalStream(uint32_t now) {
    if (!stream_camera_) return;
    if (!wifi_.connected()) {
        if (stream_client_) stream_client_.stop();
        if (stream_server_started_) {
            stream_server_.end();
            stream_server_started_ = false;
        }
        return;
    }
    if (!stream_server_started_) {
        stream_server_.begin();
        stream_server_.setNoDelay(true);
        stream_server_started_ = true;
        Serial.printf("LOCAL_STREAM_READY url=http://%s:81/stream\n",
                      WiFi.localIP().toString().c_str());
        beep_requested_.store(true);
    }
    {
        WiFiClient next = stream_server_.available();
        if (next) {
            next.setNoDelay(true);
            uint32_t waitUntil = millis() + 200U;
            while (next.connected() && !next.available() &&
                   static_cast<int32_t>(waitUntil - millis()) > 0) {
                vTaskDelay(pdMS_TO_TICKS(5));
            }
            char reqLine[160]{};
            size_t rlen = 0;
            while (next.available() && rlen + 1 < sizeof(reqLine)) {
                const int ch = next.read();
                if (ch < 0 || ch == '\n') break;
                if (ch != '\r') reqLine[rlen++] = static_cast<char>(ch);
            }
            while (next.available()) next.read();
            if (strstr(reqLine, "GET /stop_buzzer")) {
                stop_buzzer_requested_.store(true);
                next.print(
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/json\r\n"
                    "Access-Control-Allow-Origin: *\r\n"
                    "Connection: close\r\n\r\n"
                    "{\"ok\":true,\"action\":\"stop_buzzer\"}\n");
                next.stop();
                return;
            }
            if (strstr(reqLine, "GET /arm?")) {
                ControlSnapshot snap{};
                xQueuePeek(control_snapshots_, &snap, 0);
                const bool armed = strstr(reqLine, "armed=1") != nullptr ||
                                   strstr(reqLine, "armed=true") != nullptr;
                ControlRequest req{};
                req.type = ControlRequestType::ApplyConfig;
                snprintf(req.config_json, sizeof(req.config_json),
                         "{\"device_id\":\"%s\",\"armed\":%s,\"buzzer_enabled\":%s,"
                         "\"buzzer_duration\":%lu,\"notification_enabled\":%s,\"config_version\":%lu}",
                         controlEndpoint().device_id ? controlEndpoint().device_id : "SD001",
                         armed ? "true" : "false",
                         snap.applied.buzzer_enabled ? "true" : "false",
                         static_cast<unsigned long>(snap.applied.buzzer_duration_sec ? snap.applied.buzzer_duration_sec : 5),
                         snap.applied.notification_enabled ? "true" : "false",
                         static_cast<unsigned long>(snap.applied.config_version + 1));
                xQueueSend(control_requests_, &req, 0);
                next.printf(
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/json\r\n"
                    "Access-Control-Allow-Origin: *\r\n"
                    "Connection: close\r\n\r\n"
                    "{\"ok\":true,\"armed\":%s}\n",
                    armed ? "true" : "false");
                next.stop();
                return;
            }
            if (strstr(reqLine, "GET /status")) {
                ControlSnapshot snap{};
                xQueuePeek(control_snapshots_, &snap, 0);
                const bool doorOpen = (snap.door == DoorState::Open);
                next.printf(
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/json\r\n"
                    "Access-Control-Allow-Origin: *\r\n"
                    "Connection: close\r\n\r\n"
                    "{\"ok\":true,\"door_open\":%s,\"armed\":%s,\"buzzer_enabled\":%s,\"buzzer_duration\":%lu,\"notification_enabled\":%s}\n",
                    doorOpen ? "true" : "false",
                    snap.applied.mode == ArmMode::Armed ? "true" : "false",
                    snap.applied.buzzer_enabled ? "true" : "false",
                    static_cast<unsigned long>(snap.applied.buzzer_duration_sec),
                    snap.applied.notification_enabled ? "true" : "false");
                next.stop();
                return;
            }
            if (strstr(reqLine, "GET /test_buzzer")) {
                beep_requested_.store(true);
                next.print(
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/json\r\n"
                    "Access-Control-Allow-Origin: *\r\n"
                    "Connection: close\r\n\r\n"
                    "{\"ok\":true,\"action\":\"test_buzzer\"}\n");
                next.stop();
                return;
            }
            if (strstr(reqLine, "GET /test_capture")) {
                local_test_capture_requested_.store(true);
                next.print(
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/json\r\n"
                    "Access-Control-Allow-Origin: *\r\n"
                    "Connection: close\r\n\r\n"
                    "{\"ok\":true,\"action\":\"test_capture\",\"uploaded\":true}\n");
                next.stop();
                return;
            }
            if (strstr(reqLine, "GET /test_sd_offline")) {
                local_test_offline_requested_.store(true);
                next.print(
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/json\r\n"
                    "Access-Control-Allow-Origin: *\r\n"
                    "Connection: close\r\n\r\n"
                    "{\"ok\":true,\"queued\":true}\n");
                next.stop();
                return;
            }
            if (strstr(reqLine, "GET /buzzer?")) {
                ControlSnapshot snap{};
                xQueuePeek(control_snapshots_, &snap, 0);
                bool enable = snap.applied.buzzer_enabled;
                if (strstr(reqLine, "enabled=1") || strstr(reqLine, "enabled=true")) enable = true;
                else if (strstr(reqLine, "enabled=0") || strstr(reqLine, "enabled=false")) enable = false;
                uint32_t durationSec = snap.applied.buzzer_duration_sec ? snap.applied.buzzer_duration_sec : 5;
                const char* dptr = strstr(reqLine, "duration=");
                if (dptr) {
                    const long parsed = strtol(dptr + 9, nullptr, 10);
                    if (parsed >= 1 && parsed <= 60) durationSec = static_cast<uint32_t>(parsed);
                }
                bool notify = snap.applied.notification_enabled;
                if (strstr(reqLine, "notify=1") || strstr(reqLine, "notify=true")) notify = true;
                else if (strstr(reqLine, "notify=0") || strstr(reqLine, "notify=false")) notify = false;
                ControlRequest req{};
                req.type = ControlRequestType::ApplyConfig;
                snprintf(req.config_json, sizeof(req.config_json),
                         "{\"device_id\":\"%s\",\"armed\":%s,\"buzzer_enabled\":%s,"
                         "\"buzzer_duration\":%lu,\"notification_enabled\":%s,\"config_version\":%lu}",
                         controlEndpoint().device_id ? controlEndpoint().device_id : "SD001",
                         snap.applied.mode == ArmMode::Armed ? "true" : "false",
                         enable ? "true" : "false",
                         static_cast<unsigned long>(durationSec),
                         notify ? "true" : "false",
                         static_cast<unsigned long>(snap.applied.config_version + 1));
                xQueueSend(control_requests_, &req, 0);
                next.printf(
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/json\r\n"
                    "Access-Control-Allow-Origin: *\r\n"
                    "Connection: close\r\n\r\n"
                    "{\"ok\":true,\"buzzer_enabled\":%s,\"buzzer_duration\":%lu,\"notification_enabled\":%s}\n",
                    enable ? "true" : "false",
                    static_cast<unsigned long>(durationSec),
                    notify ? "true" : "false");
                next.stop();
                return;
            }
            if (stream_client_) stream_client_.stop();
            next.print(
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: multipart/x-mixed-replace; boundary=frame\r\n"
                "Access-Control-Allow-Origin: *\r\n"
                "Cache-Control: no-store, no-cache\r\n"
                "Connection: close\r\n\r\n");
            stream_client_ = next;
            stream_client_.setNoDelay(true);
            last_stream_frame_ms_ = 0;
            Serial.println("LOCAL_STREAM_CLIENT_CONNECTED");
        }
    }
    if (stream_client_ && stream_client_.connected() &&
        uint32_t(now - last_stream_frame_ms_) >= 10U) {
        last_stream_frame_ms_ = now;
        if (!stream_camera_->ready() && stream_camera_->begin() != CameraResult::Ok) {
            return;
        }
        CameraFrame frame;
        if (stream_camera_->capture(frame) == CameraResult::Ok && frame.valid() &&
            frame.size() <= cfg::CAMERA_MAX_JPEG_BYTES) {
            char hdr[96]{};
            const int hlen = snprintf(
                hdr, sizeof(hdr),
                "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
                static_cast<unsigned>(frame.size()));
            if (hlen > 0) {
                stream_client_.write(reinterpret_cast<const uint8_t*>(hdr), hlen);
                stream_client_.write(frame.data(), frame.size());
                stream_client_.write(reinterpret_cast<const uint8_t*>("\r\n"), 2);
            }
        }
    }
}

void NetworkRuntime::localHttpTaskEntry(void* arg) {
    static_cast<NetworkRuntime*>(arg)->runLocalHttp();
}

void NetworkRuntime::runLocalHttp() {
    for (;;) {
        serviceLocalStream(millis());
        vTaskDelay(pdMS_TO_TICKS((stream_client_ && stream_client_.connected()) ? 1 : 15));
    }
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
            if (request->result.disposition != SyncDisposition::Synced && wifi_.connected()) {
                vTaskDelay(pdMS_TO_TICKS(1500));
                settings_.wifi_connected = wifi_.connected();
#ifdef SNAPDOOR_HW_TEST_PROFILE
                settings_.tls_time_valid = settings_.wifi_connected;
#else
                settings_.tls_time_valid = timeValid;
#endif
                request->result = sync_.deliver(request->event, request->frame, settings_);
            }
            Serial.printf("SYNC_NEW id=%s disposition=%u partial=%u uncertain=%u pending_io=%u\n",
                          request->event.event_id,
                          static_cast<unsigned>(request->result.disposition),
                          request->result.partial_cloud_commit ? 1U : 0U,
                          request->result.uncertain_cloud_commit ? 1U : 0U,
                          static_cast<unsigned>(request->result.pending));
            xSemaphoreGive(request->complete);
        } else if (controlTick(now, wifi_.connected(),
#ifdef SNAPDOOR_HW_TEST_PROFILE
                               wifi_.connected()
#else
                               timeValid
#endif
                               )) {
            // One control-plane HTTP transaction per network iteration.
        } else {
            if (local_test_offline_requested_.exchange(false)) {
                EventRecord ev{};
                const char* devId = settings_.supabase.device_id ? settings_.supabase.device_id : "SD-1CA4E24185C8";
                snprintf(ev.event_id, sizeof(ev.event_id), "%s-OFFLINE-%08lx",
                         devId, static_cast<unsigned long>(esp_random()));
                snprintf(ev.boot_id, sizeof(ev.boot_id), "OFFLINE");
                ev.type = EventType::DoorOpen;
                ev.door = DoorState::Open;
                ev.observed_ms = now;
                ev.confirmed_ms = now;
                ev.image_ready_ms = now;
                ev.capture_requested = true;
                ev.image_status = ImageStatus::Error;
                ev.time_valid = false;
                SyncSettings off = settings_;
                off.wifi_connected = false;
                off.tls_time_valid = false;
                const SyncResult r = sync_.deliver(ev, nullptr, off);
                Serial.printf("TEST_SD_OFFLINE id=%s disposition=%u pending_io=%u\n",
                              ev.event_id, static_cast<unsigned>(r.disposition),
                              static_cast<unsigned>(r.pending));
            }
            if (local_test_capture_requested_.exchange(false) && stream_camera_ && wifi_.connected()) {
                if (stream_camera_->ready() || stream_camera_->begin() == CameraResult::Ok) {
                    for (int i = 0; i < 2; ++i) {
                        CameraFrame stale;
                        stream_camera_->capture(stale);
                        vTaskDelay(pdMS_TO_TICKS(50));
                    }
                    CameraFrame frame;
                    if (stream_camera_->capture(frame) == CameraResult::Ok && frame.valid() &&
                        frame.size() <= cfg::CAMERA_MAX_JPEG_BYTES) {
                        EventRecord ev{};
                        const char* devId = settings_.supabase.device_id ? settings_.supabase.device_id : "SD-1CA4E24185C8";
                        snprintf(ev.event_id, sizeof(ev.event_id), "%s-LOCAL-%08lx",
                                 devId, static_cast<unsigned long>(esp_random()));
                        snprintf(ev.boot_id, sizeof(ev.boot_id), "LOCAL");
                        ev.type = EventType::TestCapture;
                        ev.door = DoorState::Open;
                        ev.observed_ms = now;
                        ev.confirmed_ms = now;
                        ev.image_ready_ms = now;
                        ev.capture_requested = true;
                        ev.image_status = ImageStatus::Ok;
                        const EventTime et = time_.eventTime(now);
                        ev.time_valid = et.valid;
                        if (et.valid) strcpy(ev.timestamp_utc, et.utc);
                        settings_.wifi_connected = wifi_.connected();
                        settings_.tls_time_valid = wifi_.connected();
                        SyncResult r = sync_.deliver(ev, &frame, settings_);
                        if (r.disposition != SyncDisposition::Synced && wifi_.connected()) {
                            vTaskDelay(pdMS_TO_TICKS(1000));
                            r = sync_.deliver(ev, &frame, settings_);
                        }
                        Serial.printf("LOCAL_TEST_CAPTURE id=%s disp=%u bytes=%u\n",
                                      ev.event_id, static_cast<unsigned>(r.disposition),
                                      static_cast<unsigned>(frame.size()));
                    }
                }
            }
            if (provisioned_.load() && frame_gate_ &&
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
        }
        vTaskDelay(pdMS_TO_TICKS(cfg::NETWORK_TICK_MS));
    }
}

} // namespace snapdoor
