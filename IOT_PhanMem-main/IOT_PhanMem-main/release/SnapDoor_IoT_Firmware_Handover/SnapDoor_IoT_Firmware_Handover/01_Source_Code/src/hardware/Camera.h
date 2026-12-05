#pragma once

#include <Arduino.h>
#include <esp_camera.h>
#include "CameraFrame.h"

namespace snapdoor {

enum class CameraResult : uint8_t {
    Ok, NotInitialized, InitFailed, CaptureFailed, InvalidJpeg,
    TooLarge, Busy, NoMemory
};

// Use from a capture worker, never the sensor ISR/control loop.
class Camera {
public:
    Camera();
    ~Camera();
    Camera(const Camera&) = delete;
    Camera& operator=(const Camera&) = delete;
    CameraResult begin();
    CameraResult capture(CameraFrame& out);
    CameraResult end();
    bool ready() const;
    bool hasPsram() const;
    uint32_t inFlight() const;

private:
    static void releaseFrame(void* context, void* handle);
    static void releaseSoftFrame(void* context, void* handle);
    mutable SemaphoreHandle_t mutex_ = nullptr;
    bool initialized_ = false;
    bool hasPsram_ = false;
    bool softwareJpeg_ = false;
    uint32_t inFlight_ = 0;
};

}  // namespace snapdoor
