#pragma once
#include <stddef.h>
#include <stdint.h>
#include "models.h"
#include "services/EventPipeline.h"
#include "hardware/CameraFrame.h"
#include "network/HttpsTransport.h"

namespace snapdoor {

// These values must come from an authorized device provisioning source. The
// local MAC-derived identifier (D-016) is not a Cloud device_id by itself.
struct CloudEndpoint {
    const char* host = nullptr;
    const char* root_ca = nullptr;
    const char* device_token = nullptr;
    const char* device_id = nullptr;
    const char* base_path = nullptr;
};

enum class CloudOutcome : uint8_t {
    Committed, PartialImage, Unverified, Rejected, NotConfigured, InvalidEvent, NoMemory
};
enum class CloudError : uint8_t {
    None, Configuration, EventIdMismatch, InvalidImage, InvalidMetadata,
    ImageTransport, ImageAck, MetadataTransport, MetadataAck
};
struct CloudResult {
    StorageProvider provider = StorageProvider::None;
    CloudOutcome outcome = CloudOutcome::NotConfigured;
    CloudError error = CloudError::Configuration;
    HttpResult image_http{};
    HttpResult metadata_http{};
    bool image_committed = false;
    bool metadata_committed = false;
    bool duplicate = false;
};

class ICloudService {
public:
    virtual ~ICloudService() = default;
    virtual StorageProvider provider() const = 0;
    virtual CloudResult send(const EventRecord& event, const CameraFrame* image,
                             const CloudEndpoint& endpoint, bool wifiConnected,
                             bool tlsTimeValid) = 0;
};

class CloudAdapter {
public:
    CloudAdapter(StorageProvider provider, IHttpTransport& http)
        : provider_(provider), http_(http) {}
    CloudResult send(const EventRecord& event, const CameraFrame* image,
                     const CloudEndpoint& endpoint, bool wifiConnected,
                     bool tlsTimeValid);
    static bool serializeMetadata(const EventRecord& event, const char* deviceId,
                                  StorageProvider provider, const char* imagePath,
                                  char* out, size_t capacity, size_t& length);
private:
    bool validEndpoint(const EventRecord& event, const CloudEndpoint& endpoint) const;
    bool validateImageAck(const char* response, const char* eventId,
                          char* objectPath, size_t capacity, bool& duplicate) const;
    bool validateMetadataAck(const char* response, const char* eventId,
                             bool expectImage, bool& duplicate) const;
    const char* providerName() const;
    StorageProvider provider_;
    IHttpTransport& http_;
};

} // namespace snapdoor
