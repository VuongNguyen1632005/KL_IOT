#include "RemoteControl.h"
#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>
#include "config.h"

namespace snapdoor {
namespace {

bool copyText(const char* src, char* dst, size_t capacity) {
    if (!src) return false;
    const size_t n = strlen(src);
    if (!n || n >= capacity) return false;
    memcpy(dst, src, n + 1);
    return true;
}

bool safeId(const char* text) {
    if (!text || !*text) return false;
    for (const char* p = text; *p; ++p) {
        const char c = *p;
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
    }
    return true;
}

uint32_t hashText(uint32_t value, const char* text) {
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p; ++p)
        value = (value ^ *p) * 16777619UL;
    return (value ^ 0xffU) * 16777619UL;
}

bool leap(int year) { return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0); }
bool digit(char c) { return c >= '0' && c <= '9'; }
int number(const char* p, unsigned n) {
    int result = 0;
    while (n--) { if (!digit(*p)) return -1; result = result * 10 + (*p++ - '0'); }
    return result;
}

// Strict UTC microseconds, independent of host locale/timezone. The draft Mock
// uses fractional seconds; TimeService currently supplies whole seconds.
bool utcSeconds(const char* iso, int64_t& result) {
    if (!iso) return false;
    const size_t length = strlen(iso);
    if (length < 20 || length > 27 || iso[4] != '-' || iso[7] != '-' ||
        iso[10] != 'T' || iso[13] != ':' || iso[16] != ':' || iso[length-1] != 'Z')
        return false;
    int micros = 0;
    if (length != 20) {
        if (iso[19] != '.' || length < 22) return false;
        for (size_t i = 20; i < length-1; ++i) {
            if (!digit(iso[i])) return false;
            micros = micros * 10 + (iso[i] - '0');
        }
        for (size_t i = length-1; i < 26; ++i) micros *= 10;
    }
    int y = number(iso, 4), m = number(iso + 5, 2), d = number(iso + 8, 2);
    int h = number(iso + 11, 2), min = number(iso + 14, 2), s = number(iso + 17, 2);
    if (y < 2020 || y > 2100 || m < 1 || m > 12 || h < 0 || h > 23 ||
        min < 0 || min > 59 || s < 0 || s > 59) return false;
    static const int monthDays[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    const int maxDay = monthDays[m - 1] + (m == 2 && leap(y) ? 1 : 0);
    if (d < 1 || d > maxDay) return false;
    int64_t days = 0;
    for (int year = 1970; year < y; ++year) days += leap(year) ? 366 : 365;
    for (int month = 1; month < m; ++month)
        days += monthDays[month - 1] + (month == 2 && leap(y) ? 1 : 0);
    days += d - 1;
    result = (((days * 24 + h) * 60 + min) * 60 + s) * 1000000 + micros;
    return true;
}

const char* ackStatus(CommandOutcome outcome) {
    return outcome == CommandOutcome::Executed ? "EXECUTED" :
           outcome == CommandOutcome::Rejected ? "REJECTED" : "FAILED";
}

HttpResult unverified(HttpResult result) { result.error = HttpError::AckUnverified; return result; }

} // namespace

bool CommandManager::parse(const char* json, RemoteCommand& out) {
    if (!json || strlen(json) > cfg::COMMAND_MAX_JSON_BYTES) return false;
    JsonDocument doc;
    if (deserializeJson(doc, json) || !doc.is<JsonObject>()) return false;
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    if (obj.size() < 5 || obj.size() > 6 ||
        !obj["command_id"].is<const char*>() || !obj["device_id"].is<const char*>() ||
        !obj["type"].is<const char*>() || !obj["issued_at"].is<const char*>() ||
        !obj["expires_at"].is<const char*>()) return false;
    RemoteCommand parsed;
    if (!copyText(obj["command_id"].as<const char*>(), parsed.command_id, sizeof(parsed.command_id)) ||
        !copyText(obj["device_id"].as<const char*>(), parsed.device_id, sizeof(parsed.device_id)) ||
        !copyText(obj["issued_at"].as<const char*>(), parsed.issued_at, sizeof(parsed.issued_at)) ||
        !copyText(obj["expires_at"].as<const char*>(), parsed.expires_at, sizeof(parsed.expires_at)) ||
        !safeId(parsed.command_id) || !safeId(parsed.device_id)) return false;
    const char* type = obj["type"].as<const char*>();
    if (strcmp(type, "TEST_BUZZER") == 0) parsed.type = CommandType::TestBuzzer;
    else if (strcmp(type, "TEST_CAPTURE") == 0) parsed.type = CommandType::TestCapture;
    else return false;
    if (obj.size() == 6 &&
        (!obj["payload"].is<JsonObjectConst>() || obj["payload"].as<JsonObjectConst>().size()))
        return false; // No command parameters in the current draft.
    int64_t issued = 0, expires = 0;
    if (!utcSeconds(parsed.issued_at, issued) ||
        !utcSeconds(parsed.expires_at, expires) || expires <= issued ||
        expires - issued > int64_t(cfg::COMMAND_EXPIRY_SEC) * 1000000) return false;
    uint32_t hash = hashText(2166136261UL, parsed.device_id);
    hash = hashText(hash, type);
    hash = hashText(hash, parsed.issued_at);
    parsed.fingerprint = hashText(hash, parsed.expires_at);
    out = parsed;
    return true;
}

CommandDecision CommandManager::accept(const RemoteCommand& command, const char* expectedDevice,
                                       const char* trustedUtc, CommandEntry& entry) {
    if (!memchr(command.command_id, 0, sizeof(command.command_id)) ||
        !memchr(command.device_id, 0, sizeof(command.device_id)))
        return CommandDecision::Invalid;
    if (!expectedDevice || strcmp(command.device_id, expectedDevice) != 0)
        return CommandDecision::WrongDevice;
    if (!safeId(command.command_id) || !command.fingerprint) return CommandDecision::Invalid;
    const LedgerRead known = ledger_.find(command.command_id, entry);
    if (known == LedgerRead::Error) return CommandDecision::LedgerError;
    if (known == LedgerRead::Found)
        return entry.fingerprint == command.fingerprint ? CommandDecision::Duplicate
                                                        : CommandDecision::Conflict;
    int64_t now = 0, issued = 0, expires = 0;
    if (!utcSeconds(trustedUtc, now)) return CommandDecision::ClockInvalid;
    if (!utcSeconds(command.issued_at, issued) ||
        !utcSeconds(command.expires_at, expires)) return CommandDecision::Invalid;
    // Coarse local UTC is rounded up for expiry: never execute inside an
    // uncertain final fractional second.
    if (now < issued || now + 999999 >= expires) return CommandDecision::Expired;
    if (ledger_.full()) return CommandDecision::LedgerFull;
    entry = CommandEntry{};
    copyText(command.command_id, entry.command_id, sizeof(entry.command_id));
    entry.fingerprint = command.fingerprint;
    entry.stage = CommandStage::InProgress;
    return ledger_.save(entry) ? CommandDecision::Accepted : CommandDecision::LedgerError;
}

bool CommandManager::makeDeadline(const RemoteCommand& command, const char* trustedUtc,
                                  uint32_t acceptedMs, CommandDeadline& out) {
    int64_t now = 0, issued = 0, expires = 0;
    if (!memchr(command.command_id, 0, sizeof(command.command_id)) ||
        !memchr(command.device_id, 0, sizeof(command.device_id)) ||
        !memchr(command.issued_at, 0, sizeof(command.issued_at)) ||
        !memchr(command.expires_at, 0, sizeof(command.expires_at)) ||
        !utcSeconds(trustedUtc, now) || !utcSeconds(command.issued_at, issued) ||
        !utcSeconds(command.expires_at, expires) || now < issued ||
        now + 999999 >= expires || expires - issued > int64_t(cfg::COMMAND_EXPIRY_SEC) * 1000000 ||
        !safeId(command.command_id) || !safeId(command.device_id) || !command.fingerprint)
        return false;
    const int64_t remainingMs = (expires - (now + 999999)) / 1000;
    if (remainingMs <= 0 || remainingMs > int64_t(cfg::COMMAND_EXPIRY_SEC) * 1000) return false;
    CommandDeadline next{};
    strcpy(next.command_id, command.command_id);
    strcpy(next.device_id, command.device_id);
    next.fingerprint = command.fingerprint;
    next.accepted_ms = acceptedMs;
    next.valid_for_ms = static_cast<uint32_t>(remainingMs);
    next.accepted_utc_us = now;
    next.expires_utc_us = expires;
    out = next;
    return true;
}

ExecutionDecision CommandManager::checkExecution(const CommandDeadline& deadline,
                                                 const char* commandId, const char* expectedDevice,
                                                 const char* trustedUtc, uint32_t nowMs,
                                                 bool policyAllowed) {
    if (!memchr(deadline.command_id, 0, sizeof(deadline.command_id)) ||
        !memchr(deadline.device_id, 0, sizeof(deadline.device_id)) ||
        !safeId(deadline.command_id) || !safeId(deadline.device_id) ||
        !deadline.fingerprint || !commandId ||
        strcmp(deadline.command_id, commandId) != 0 || !deadline.valid_for_ms ||
        deadline.valid_for_ms > cfg::COMMAND_EXPIRY_SEC * 1000UL ||
        deadline.expires_utc_us <= deadline.accepted_utc_us)
        return ExecutionDecision::Invalid;
    if (!expectedDevice || strcmp(deadline.device_id, expectedDevice) != 0)
        return ExecutionDecision::WrongDevice;
    int64_t now = 0;
    if (!utcSeconds(trustedUtc, now) || now < deadline.accepted_utc_us)
        return ExecutionDecision::ClockInvalid;
    if (uint32_t(nowMs - deadline.accepted_ms) >= deadline.valid_for_ms ||
        now + 999999 >= deadline.expires_utc_us)
        return ExecutionDecision::Expired;
    return policyAllowed ? ExecutionDecision::Allowed : ExecutionDecision::PolicyBlocked;
}

const char* CommandManager::executionError(ExecutionDecision decision) {
    switch (decision) {
        case ExecutionDecision::Expired: return "EXPIRED";
        case ExecutionDecision::ClockInvalid: return "CLOCK_INVALID";
        case ExecutionDecision::WrongDevice: return "WRONG_DEVICE";
        case ExecutionDecision::PolicyBlocked: return "POLICY_BLOCKED";
        default: return "INVALID_COMMAND";
    }
}

bool CommandManager::finish(CommandEntry& entry, CommandOutcome outcome, const char* errorCode) {
    CommandEntry next = entry;
    next.stage = CommandStage::Finished;
    next.outcome = outcome;
    if (errorCode && *errorCode && !copyText(errorCode, next.error_code, sizeof(next.error_code)))
        return false;
    if (!ledger_.save(next)) return false;
    entry = next;
    return true;
}

bool CommandManager::markAcked(CommandEntry& entry) {
    if (entry.stage != CommandStage::Finished && entry.stage != CommandStage::Unverified)
        return false;
    CommandEntry next = entry;
    next.stage = CommandStage::Acked;
    if (!ledger_.save(next)) return false;
    entry = next;
    return true;
}

bool CommandManager::recover(CommandEntry& entry) {
    if (entry.stage != CommandStage::InProgress) return true;
    CommandEntry next = entry;
    next.stage = CommandStage::Unverified;
    next.outcome = CommandOutcome::Failed;
    copyText("UNVERIFIED_REBOOT", next.error_code, sizeof(next.error_code));
    if (!ledger_.save(next)) return false;
    entry = next;
    return true;
}

HttpResult RemoteControlClient::get(const CloudEndpoint& endpoint, const char* suffix,
                                    bool wifi, bool timeValid, char* json, size_t capacity) {
    char path[180];
    const char* base = (endpoint.base_path && endpoint.base_path[0] == '/') ? endpoint.base_path : "";
    const int n = snprintf(path, sizeof(path), "%s/api/devices/%s/%s",
                           base, endpoint.device_id ? endpoint.device_id : "", suffix);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(path)) return {};
    HttpRequest request;
    request.method = HttpMethod::Get;
    request.host = endpoint.host;
    request.path = path;
    request.root_ca = endpoint.root_ca;
    request.bearer_token = endpoint.device_token;
    return http_.request(request, json, capacity, wifi, timeValid);
}

HttpResult RemoteControlClient::fetchConfig(const CloudEndpoint& endpoint, bool wifi, bool timeValid,
                                            char* json, size_t capacity) {
    HttpResult result = get(endpoint, "config", wifi, timeValid, json, capacity);
    if (result.error != HttpError::AckUnverified) return result;
    if (result.status != 200 || !json || !json[0]) return unverified(result);
    return result; // ConfigManager validates schema and persists in control task.
}

HttpResult RemoteControlClient::fetchCommands(const CloudEndpoint& endpoint, bool wifi, bool timeValid,
                                              char* json, size_t capacity) {
    HttpResult result = get(endpoint, "commands", wifi, timeValid, json, capacity);
    if (result.error != HttpError::AckUnverified) return result;
    if (result.status != 200 || !json) return unverified(result);
    JsonDocument doc;
    if (deserializeJson(doc, json) || !doc["commands"].is<JsonArray>() ||
        !doc["server_time"].is<const char*>()) return unverified(result);
    int64_t serverTime = 0;
    if (!utcSeconds(doc["server_time"].as<const char*>(), serverTime))
        return unverified(result);
    return result;
}

HttpResult RemoteControlClient::sendAck(const CloudEndpoint& endpoint, const CommandEntry& entry,
                                        bool wifi, bool timeValid) {
    char path[168], body[128], response[256]{};
    if (!memchr(entry.command_id, 0, sizeof(entry.command_id)) ||
        !safeId(entry.command_id) ||
        !memchr(entry.error_code, 0, sizeof(entry.error_code))) return {};
    const char* base = (endpoint.base_path && endpoint.base_path[0] == '/') ? endpoint.base_path : "";
    const int p = snprintf(path, sizeof(path), "%s/api/commands/%s/ack", base, entry.command_id);
    JsonDocument payload;
    payload["status"] = ackStatus(entry.outcome);
    payload["error_code"] = entry.error_code[0] ? entry.error_code : nullptr;
    const size_t length = serializeJson(payload, body, sizeof(body));
    if (p <= 0 || static_cast<size_t>(p) >= sizeof(path) || !length) return {};
    HttpRequest request;
    request.method = HttpMethod::Post;
    request.host = endpoint.host; request.path = path; request.root_ca = endpoint.root_ca;
    request.bearer_token = endpoint.device_token;
    request.body_type = BodyType::Json;
    request.body = reinterpret_cast<const uint8_t*>(body); request.body_length = length;
    HttpResult result = http_.request(request, response, sizeof(response), wifi, timeValid);
    if (result.error != HttpError::AckUnverified || result.status != 200) return result;
    JsonDocument doc;
    if (deserializeJson(doc, response) || !doc["command_id"].is<const char*>() ||
        !doc["status"].is<const char*>() ||
        strcmp(doc["command_id"].as<const char*>(), entry.command_id) != 0 ||
        strcmp(doc["status"].as<const char*>(), ackStatus(entry.outcome)) != 0)
        return unverified(result);
    result.error = HttpError::None;
    return result;
}

bool RemoteControlClient::encodeHeartbeat(const HeartbeatSnapshot& s, char* out, size_t capacity) {
    if (!out || capacity == 0 || !safeId(s.device_id) || !s.boot_id[0])
        return false;
    int64_t timestamp = 0;
    if (s.time_valid && !utcSeconds(s.timestamp_utc, timestamp)) return false;
    JsonDocument doc;
    doc["device_id"] = s.device_id;
    doc["boot_id"] = s.boot_id;
    doc["uptime_ms"] = s.uptime_ms;
    doc["door_status"] = s.door == DoorState::Open ? "OPEN" :
                         s.door == DoorState::Closed ? "CLOSED" : "UNKNOWN";
    doc["armed_applied"] = s.applied.mode == ArmMode::Armed;
    doc["config_version_applied"] = s.applied.config_version;
    doc["config_stale"] = s.config_stale;
    if (s.sd_verified) doc["pending_count"] = s.pending_count;
    else doc["pending_count"] = nullptr; // Do not claim zero if the card cannot be read.
    doc["time_valid"] = s.time_valid;
    if (s.time_valid && s.timestamp_utc[0]) doc["timestamp"] = s.timestamp_utc;
    else doc["timestamp"] = nullptr;
    doc["health"]["wifi"] = s.wifi_connected;
    doc["health"]["camera"] = nullptr;
    doc["health"]["sd"] = s.sd_verified;
    if (doc.overflowed() || measureJson(doc) + 1 > capacity) return false;
    return serializeJson(doc, out, capacity) > 0;
}

HttpResult RemoteControlClient::sendHeartbeat(const CloudEndpoint& endpoint,
                                              const HeartbeatSnapshot& snapshot,
                                              bool wifi, bool timeValid) {
    char path[180], body[512], response[256]{};
    const char* base = (endpoint.base_path && endpoint.base_path[0] == '/') ? endpoint.base_path : "";
    const int p = snprintf(path, sizeof(path), "%s/api/devices/%s/heartbeat",
                           base, endpoint.device_id ? endpoint.device_id : "");
    if (p <= 0 || static_cast<size_t>(p) >= sizeof(path) || !endpoint.device_id ||
        strcmp(endpoint.device_id, snapshot.device_id) != 0 ||
        !encodeHeartbeat(snapshot, body, sizeof(body))) return {};
    HttpRequest request;
    request.method = HttpMethod::Post; request.host = endpoint.host; request.path = path;
    request.root_ca = endpoint.root_ca; request.bearer_token = endpoint.device_token;
    request.body_type = BodyType::Json;
    request.body = reinterpret_cast<const uint8_t*>(body); request.body_length = strlen(body);
    HttpResult result = http_.request(request, response, sizeof(response), wifi, timeValid);
    if (result.error != HttpError::AckUnverified || result.status != 200) return result;
    JsonDocument doc;
    if (deserializeJson(doc, response) || !doc["received_at"].is<const char*>())
        return unverified(result);
    int64_t serverTime = 0;
    if (!utcSeconds(doc["received_at"].as<const char*>(), serverTime)) return unverified(result);
    result.error = HttpError::None;
    return result;
}

} // namespace snapdoor
