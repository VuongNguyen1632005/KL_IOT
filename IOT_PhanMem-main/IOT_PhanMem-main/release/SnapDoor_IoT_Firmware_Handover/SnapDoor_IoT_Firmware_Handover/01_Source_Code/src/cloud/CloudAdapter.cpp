#ifdef SNAPDOOR_HW_TEST_PROFILE
#include <Arduino.h>
#endif
#include "CloudAdapter.h"
#include <ArduinoJson.h>
#include <new>
#include <memory>
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "storage/PendingStore.h"

namespace snapdoor {

static const char* eventTypeName(EventType type) {
    switch (type) {
        case EventType::DoorOpen: return "DOOR_OPEN";
        case EventType::BootOpen: return "BOOT_OPEN";
        case EventType::TestCapture: return "TEST_CAPTURE";
    }
    return nullptr;
}

const char* CloudAdapter::providerName() const {
    return provider_ == StorageProvider::Firebase ? "firebase" :
           provider_ == StorageProvider::Supabase ? "supabase" : nullptr;
}

bool CloudAdapter::validEndpoint(const EventRecord& event, const CloudEndpoint& endpoint) const {
#if defined(ARDUINO) && !defined(SNAPDOOR_TEST_PROFILE)
    // Mock credentials are never valid for a production firmware request.
    if (endpoint.device_token && strncmp(endpoint.device_token, "MOCK-ONLY-", 10) == 0)
        return false;
#endif
    if (!providerName() || !validHost(endpoint.host) || !validToken(endpoint.device_token) ||
        !endpoint.root_ca || !strstr(endpoint.root_ca, "-----BEGIN CERTIFICATE-----") ||
        !strstr(endpoint.root_ca, "-----END CERTIFICATE-----") ||
        !PendingStore::validId(endpoint.device_id) || !PendingStore::validId(event.event_id)) return false;
    const size_t deviceLength = strlen(endpoint.device_id);
    return strlen(event.event_id) > deviceLength + 1 &&
           strncmp(event.event_id, endpoint.device_id, deviceLength) == 0 &&
           event.event_id[deviceLength] == '-';
}

bool CloudAdapter::serializeMetadata(const EventRecord& event, const char* deviceId,
                                     StorageProvider provider, const char* imagePath,
                                     char* out, size_t capacity, size_t& length) {
    length = 0;
    if (!out || capacity == 0 || !PendingStore::validId(event.event_id) ||
        !PendingStore::validId(deviceId) || !eventTypeName(event.type) ||
        event.door == DoorState::Unknown ||
        (event.image_status != ImageStatus::Ok && event.image_status != ImageStatus::Error) ||
        (event.image_status == ImageStatus::Ok && (!imagePath || !imagePath[0])) ||
        (event.image_status == ImageStatus::Error && imagePath) ||
        (event.time_valid && !event.timestamp_utc[0]) ||
        (!event.time_valid && event.timestamp_utc[0])) return false;
    const char* providerName = provider == StorageProvider::Firebase ? "firebase" :
                               provider == StorageProvider::Supabase ? "supabase" :
                               provider == StorageProvider::SdCard ? "sdcard" : nullptr;
    if (!providerName) return false;
    JsonDocument doc;
    doc["event_id"] = event.event_id;
    doc["device_id"] = deviceId;
    doc["boot_id"] = event.boot_id;
    doc["event_type"] = eventTypeName(event.type);
    doc["door_status"] = event.door == DoorState::Open ? "OPEN" : "CLOSED";
    doc["time_valid"] = event.time_valid;
    if (event.time_valid) doc["timestamp"] = event.timestamp_utc;
    else doc["timestamp"] = nullptr;
    doc["uptime_ms"] = event.confirmed_ms;
    doc["observed_ms"] = event.observed_ms;
    doc["confirmed_ms"] = event.confirmed_ms;
    doc["armed"] = event.config.mode == ArmMode::Armed;
    doc["buzzer"] = event.buzzer_started;
    doc["buzzer_requested"] = event.buzzer_requested;
    doc["capture_requested"] = event.capture_requested;
    doc["notify_requested"] = event.notify_requested;
    doc["buzzer_enabled"] = event.config.buzzer_enabled;
    doc["buzzer_duration_sec"] = event.config.buzzer_duration_sec;
    doc["notification_enabled"] = event.config.notification_enabled;
    doc["config_version"] = event.config.config_version;
    doc["image_status"] = event.image_status == ImageStatus::Ok ? "OK" : "ERROR";
    if (imagePath) doc["image_path"] = imagePath;
    else doc["image_path"] = nullptr;
    doc["storage_provider"] = providerName; // target ingress, not an ACK
    doc["sync_status"] = provider == StorageProvider::SdCard ? "PENDING" : "NEW";
    if (provider == StorageProvider::SdCard) {
        doc["prior_cloud_partial"] = event.prior_cloud_partial;
        doc["prior_cloud_unverified"] = event.prior_cloud_unverified;
    }
    const size_t measured = measureJson(doc);
    if (!measured || measured >= capacity || measured > cfg::PENDING_MAX_METADATA_BYTES) return false;
    length = serializeJson(doc, out, capacity);
    return length == measured;
}

bool CloudAdapter::validateImageAck(const char* response, const char* id,
                                    char* path, size_t capacity, bool& duplicate) const {
    if (!response || !path || capacity == 0) return false;
    JsonDocument doc;
    if (deserializeJson(doc, response) || !doc.is<JsonObject>()) return false;
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    if (!obj["event_id"].is<const char*>() ||
        strcmp(obj["event_id"].as<const char*>(), id) ||
        !obj["provider"].is<const char*>() ||
        strcmp(obj["provider"].as<const char*>(), providerName()) ||
        !obj["committed"].is<bool>() || !obj["committed"].as<bool>() ||
        !obj["object_path"].is<const char*>()) return false;
    char expected[96];
    const int n = snprintf(expected, sizeof(expected), "events/%s.jpg", id);
    const char* received = obj["object_path"].as<const char*>();
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(expected) || strcmp(received, expected) ||
        strlen(received) >= capacity) return false;
    duplicate = obj["duplicate"].is<bool>() && obj["duplicate"].as<bool>();
    memcpy(path, received, strlen(received) + 1);
    return true;
}

bool CloudAdapter::validateMetadataAck(const char* response, const char* id,
                                       bool expectImage, bool& duplicate) const {
    if (!response) return false;
    JsonDocument doc;
    if (deserializeJson(doc, response) || !doc.is<JsonObject>()) return false;
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    if (!obj["event_id"].is<const char*>() ||
        strcmp(obj["event_id"].as<const char*>(), id) ||
        !obj["provider"].is<const char*>() ||
        strcmp(obj["provider"].as<const char*>(), providerName()) ||
        !obj["committed"].is<bool>() || !obj["committed"].as<bool>() ||
        !obj["image_committed"].is<bool>() ||
        obj["image_committed"].as<bool>() != expectImage) return false;
    duplicate = obj["created"].is<bool>() && !obj["created"].as<bool>();
    return true;
}

CloudResult CloudAdapter::send(const EventRecord& event, const CameraFrame* image,
                               const CloudEndpoint& endpoint, bool wifiConnected,
                               bool tlsTimeValid) {
    CloudResult result;
    result.provider = provider_;
    if (!validEndpoint(event, endpoint)) return result;
    if (event.image_status != ImageStatus::Ok && event.image_status != ImageStatus::Error) {
        result.outcome = CloudOutcome::InvalidEvent;
        result.error = CloudError::InvalidMetadata;
        return result;
    }
    if ((event.image_status == ImageStatus::Ok && (!image || !image->valid() ||
         !isValidJpeg(image->data(), image->size(), cfg::CAMERA_MAX_JPEG_BYTES))) ||
        (event.image_status == ImageStatus::Error && image)) {
        result.outcome = CloudOutcome::InvalidEvent;
        result.error = CloudError::InvalidImage;
        return result;
    }
    if (!wifiConnected || !tlsTimeValid) {
        result.outcome = CloudOutcome::Unverified;
        result.error = CloudError::Configuration;
        result.metadata_http.error = wifiConnected ? HttpError::TimeInvalid : HttpError::WifiUnavailable;
        return result;
    }
    auto response = std::unique_ptr<char[]>(new (std::nothrow) char[cfg::HTTP_MAX_RESPONSE_BYTES + 1]);
    auto metadata = std::unique_ptr<char[]>(new (std::nothrow) char[cfg::PENDING_MAX_METADATA_BYTES + 1]);
    if (!response || !metadata) {
        result.outcome = CloudOutcome::NoMemory;
        result.error = CloudError::Configuration;
        return result;
    }
    char imagePath[96]{};
    char requestPath[160]{};
    const char* base = (endpoint.base_path && endpoint.base_path[0] == '/') ? endpoint.base_path : "";
    const int n = snprintf(requestPath, sizeof(requestPath), "%s/api/events/%s", base, event.event_id);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(requestPath)) {
        result.outcome = CloudOutcome::InvalidEvent;
        result.error = CloudError::EventIdMismatch;
        return result;
    }
    HttpRequest req;
    req.method = HttpMethod::Put;
    req.host = endpoint.host;
    req.root_ca = endpoint.root_ca;
    req.bearer_token = endpoint.device_token;
    req.path = requestPath;
    req.expect_json = true;
    if (event.image_status == ImageStatus::Ok) {
        char imageRequestPath[168];
        const int p = snprintf(imageRequestPath, sizeof(imageRequestPath), "%s/image", requestPath);
        if (p <= 0 || static_cast<size_t>(p) >= sizeof(imageRequestPath)) {
            result.outcome = CloudOutcome::InvalidEvent;
            result.error = CloudError::EventIdMismatch;
            return result;
        }
        req.path = imageRequestPath;
        req.body_type = BodyType::Jpeg;
        req.body = image->data();
        req.body_length = image->size();
        result.image_http = http_.request(req, response.get(), cfg::HTTP_MAX_RESPONSE_BYTES + 1,
                                          wifiConnected, tlsTimeValid);
#ifdef SNAPDOOR_HW_TEST_PROFILE
        Serial.printf("IMG_HTTP status=%u err=%u body=%s\n",
                      result.image_http.status,
                      static_cast<unsigned>(result.image_http.error),
                      response.get());
#endif
        if (result.image_http.error != HttpError::AckUnverified) {
            result.outcome = CloudOutcome::Unverified;
            result.error = CloudError::ImageTransport;
            return result;
        }
        if (!validateImageAck(response.get(), event.event_id, imagePath, sizeof(imagePath), result.duplicate)) {
            result.outcome = CloudOutcome::Unverified;
            result.error = CloudError::ImageAck;
            return result;
        }
        result.image_committed = true;
    }
    size_t metadataLength = 0;
    if (!serializeMetadata(event, endpoint.device_id, provider_,
                           result.image_committed ? imagePath : nullptr,
                           metadata.get(), cfg::PENDING_MAX_METADATA_BYTES + 1, metadataLength)) {
        result.outcome = result.image_committed ? CloudOutcome::PartialImage : CloudOutcome::InvalidEvent;
        result.error = CloudError::InvalidMetadata;
        return result;
    }
    req.path = requestPath;
    req.body_type = BodyType::Json;
    req.body = reinterpret_cast<const uint8_t*>(metadata.get());
    req.body_length = metadataLength;
    result.metadata_http = http_.request(req, response.get(), cfg::HTTP_MAX_RESPONSE_BYTES + 1,
                                         wifiConnected, tlsTimeValid);
#ifdef SNAPDOOR_HW_TEST_PROFILE
    Serial.printf("META_HTTP status=%u err=%u body=%s\n",
                  result.metadata_http.status,
                  static_cast<unsigned>(result.metadata_http.error),
                  response.get());
#endif
    if (result.metadata_http.error != HttpError::AckUnverified) {
        result.outcome = result.image_committed ? CloudOutcome::PartialImage : CloudOutcome::Unverified;
        result.error = CloudError::MetadataTransport;
        return result;
    }
    bool metaDuplicate = false;
    if (!validateMetadataAck(response.get(), event.event_id, result.image_committed, metaDuplicate)) {
        result.outcome = result.image_committed ? CloudOutcome::PartialImage : CloudOutcome::Unverified;
        result.error = CloudError::MetadataAck;
        return result;
    }
    result.metadata_committed = true;
    result.duplicate = result.duplicate || metaDuplicate;
    result.outcome = CloudOutcome::Committed;
    result.error = CloudError::None;
    return result;
}

} // namespace snapdoor
