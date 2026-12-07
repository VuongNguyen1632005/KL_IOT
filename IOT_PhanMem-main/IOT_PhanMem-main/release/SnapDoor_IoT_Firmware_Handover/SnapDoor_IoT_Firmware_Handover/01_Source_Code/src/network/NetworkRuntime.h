#pragma once
#include <Arduino.h>
#include <WiFiServer.h>
#include "WiFiManager.h"
#include "TimeService.h"
#include "TlsWire.h"
#include "cloud/FirebaseService.h"
#include "cloud/SupabaseService.h"
#include "hardware/Camera.h"
#include "services/CaptureWorker.h"
#include "services/SyncManager.h"
#include "storage/SDPendingRepository.h"
#include "services/RemoteControl.h"
#include "services/NvsCommandLedger.h"
#include <atomic>

namespace snapdoor {

// Network task is the sole Wi-Fi/NTP/HTTPS owner. Adapters present in Prompt 06; production request handoff awaits Prompt 07.
class NetworkRuntime : public IEventHandoff, public IRemoteCaptureSink {
public:
    NetworkRuntime(TimeService& time, SDStorage& sd)
        : time_(time), sd_(sd), https_(wire_), firebase_(https_), supabase_(https_),
          pending_(sd), sync_(firebase_, supabase_, pending_),
          control_client_(https_), commands_(ledger_) {}
    bool begin();
    bool running() const { return task_ != nullptr; }
    // Only a trusted provisioning component may call this before begin().
    // No production caller exists until Cloud/App supplies the contract.
    bool configureCloud(const CloudEndpoint& firebase, const CloudEndpoint& supabase);
    bool ready() const override;
    bool readyFor(const EventRecord& event) const override;
    bool reserve() override;
    void release() override;
    HandoffResult submit(EventRecord& event, const CameraFrame* frame) override;
    bool completeRemoteCapture(const RemoteCaptureCompletion& result) override;
    bool takeControlRequest(ControlRequest& request);
    bool submitControlResult(const ControlResult& result);
    void publishControlSnapshot(const ControlSnapshot& snapshot);
    void setStreamCamera(Camera* camera) { stream_camera_ = camera; }
    bool takeStopBuzzerRequest() { return stop_buzzer_requested_.exchange(false); }
    bool takeBeepRequest() { return beep_requested_.exchange(false); }
    const char* commandDeviceId() const override {
        return provisioned_.load() ? settings_.firebase.device_id : nullptr;
    }
private:
    struct Request {
        EventRecord event;
        const CameraFrame* frame;
        SemaphoreHandle_t complete;
        SyncResult result;
    };
    static void taskEntry(void* arg);
    void run();
    bool controlTick(uint32_t now, bool wifiConnected, bool timeValid);
    bool pushLiveFrame(uint32_t now, bool wifiConnected, bool timeValid);
    void finishCommand(CommandOutcome outcome, const char* errorCode);
    void sendCommandAck(bool wifiConnected, bool timeValid);
    const CloudEndpoint& controlEndpoint() const;
    bool controlEndpointReady() const;
    TimeService& time_;
    SDStorage& sd_;
    WiFiManager wifi_;
    TlsWire wire_;
    HttpsTransport https_;
    FirebaseService firebase_;
    SupabaseService supabase_;
    SDPendingRepository pending_;
    SyncManager sync_;
    RemoteControlClient control_client_;
    NvsCommandLedger ledger_;
    CommandManager commands_;
    SyncSettings settings_{};
    std::atomic<bool> provisioned_{false};
    QueueHandle_t requests_ = nullptr;
    QueueHandle_t control_requests_ = nullptr;
    QueueHandle_t control_results_ = nullptr;
    QueueHandle_t control_snapshots_ = nullptr;
    QueueHandle_t remote_completions_ = nullptr;
    SemaphoreHandle_t frame_gate_ = nullptr;
    TaskHandle_t task_ = nullptr;
    CommandEntry active_command_{};
    bool command_active_ = false;
    bool capture_queued_ = false;
    bool config_inflight_ = false;
    bool config_stale_ = true;
    bool auth_blocked_ = false;
    bool ledger_ready_ = false;
    uint32_t last_config_ms_ = 0;
    uint32_t last_command_ms_ = 0;
    uint32_t last_heartbeat_ms_ = 0;
    uint32_t last_ack_ms_ = 0;
    Camera* stream_camera_ = nullptr;
    uint32_t live_stream_until_ms_ = 0;
    uint32_t last_stream_frame_ms_ = 0;
    WiFiServer stream_server_{81};
    WiFiClient stream_client_;
    bool stream_server_started_ = false;
    std::atomic<bool> stop_buzzer_requested_{false};
    std::atomic<bool> beep_requested_{false};
    std::atomic<bool> local_test_capture_requested_{false};
    std::atomic<bool> local_test_offline_requested_{false};
    TaskHandle_t local_http_task_ = nullptr;
    static void localHttpTaskEntry(void* arg);
    void runLocalHttp();
    void serviceLocalStream(uint32_t now);
};

} // namespace snapdoor

