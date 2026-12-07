#pragma once

#include <Arduino.h>
#include <atomic>
#include "EventPipeline.h"
#include "CaptureWorker.h"
#include "hardware/Camera.h"
#include "storage/SDStorage.h"
#include "RemoteControl.h"

namespace snapdoor {

class TimeService;

#ifdef SNAPDOOR_HW_TEST_PROFILE
enum class HardwareDiagnostic : uint8_t { None, SdReadWrite, Camera, CameraToSd };
#endif

class NvsEpochStore : public IEpochStore {
public:
    bool advance(uint64_t& epoch) override;
};

// Control task alone calls push(); worker alone calls receive().
class EventRuntime : public IEventQueue, private ICaptureSource {
public:
    EventRuntime() = default;
    ~EventRuntime() = default; // lives for firmware lifetime
    bool begin();
    void bindHandoff(IEventHandoff& handoff) { handoff_ = &handoff; } // before begin()
    void bindRemoteSink(IRemoteCaptureSink& sink) { remote_sink_ = &sink; } // before begin()
    void bindTime(TimeService& time) { time_ = &time; } // before begin()
    void setCaptureAllowed(bool allowed) { capture_allowed_.store(allowed); } // control task
    bool requestRemoteCapture(const EventRecord& event, const char* commandId,
                              const CommandDeadline& deadline);
    SDStorage& storage() { return sd_; }
    Camera& camera() { return camera_; }
    PushResult push(const EventRecord& event) override;
    bool ready() const { return queue_ != nullptr && worker_ != nullptr; }
    uint32_t processed() const { return processed_.load(); }
    uint32_t rejected() const { return rejected_.load(); }
    UBaseType_t queueHighWater() const { return queue_high_water_.load(); }
    UBaseType_t stackHighWater() const { return stack_high_water_.load(); }
#ifdef SNAPDOOR_HW_TEST_PROFILE
    bool requestDiagnostic(HardwareDiagnostic command);
#endif
private:
    struct RemoteRequest { EventRecord event; char command_id[48]; CommandDeadline deadline; };
    bool capture(CameraFrame& frame) override;
    bool aborted() const override {
        return active_remote_ && remote_abort_ != ExecutionDecision::Allowed;
    }
    ExecutionDecision checkRemote(const RemoteRequest& request) const;
    static void taskEntry(void* arg);
    void run();
    QueueHandle_t queue_ = nullptr;
    QueueHandle_t remote_queue_ = nullptr;
    TaskHandle_t worker_ = nullptr;
    Camera camera_;
    SDStorage sd_;
    // The bound consumer remains unavailable until trusted Cloud provisioning.
    IEventHandoff* handoff_ = nullptr;
    IRemoteCaptureSink* remote_sink_ = nullptr;
    TimeService* time_ = nullptr;
    // Worker-only pointer to the request currently being processed; never queued.
    const RemoteRequest* active_remote_ = nullptr;
    ExecutionDecision remote_abort_ = ExecutionDecision::Allowed;
    std::atomic<bool> capture_allowed_{false};
    std::atomic<uint32_t> processed_{0}, rejected_{0};
    std::atomic<UBaseType_t> queue_high_water_{0}, stack_high_water_{0};
#ifdef SNAPDOOR_HW_TEST_PROFILE
    std::atomic<HardwareDiagnostic> diagnostic_{HardwareDiagnostic::None};
    void runDiagnostic(HardwareDiagnostic command);
#endif
};

} // namespace snapdoor
