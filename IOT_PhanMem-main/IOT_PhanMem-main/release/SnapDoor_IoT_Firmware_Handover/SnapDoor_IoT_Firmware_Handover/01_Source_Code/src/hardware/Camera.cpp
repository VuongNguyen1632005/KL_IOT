#include "Camera.h"
#include <stdlib.h>
#include "config.h"

namespace snapdoor {

Camera::Camera() : mutex_(xSemaphoreCreateMutex()) {}

Camera::~Camera() {
    if (mutex_) {
        // A frame retaining this owner after destruction would be a use-after-free.
        if (inFlight() != 0) abort();
        end();
        vSemaphoreDelete(mutex_);
    }
}

bool Camera::ready() const {
    if (!mutex_) return false;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    const bool result = initialized_;
    xSemaphoreGive(mutex_);
    return result;
}

bool Camera::hasPsram() const {
    if (!mutex_) return false;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    const bool result = hasPsram_;
    xSemaphoreGive(mutex_);
    return result;
}

uint32_t Camera::inFlight() const {
    if (!mutex_) return 0;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    const uint32_t result = inFlight_;
    xSemaphoreGive(mutex_);
    return result;
}

static framesize_t frameSize(cfg::FrameSize size) {
    switch (size) {
        case cfg::FrameSize::QVGA: return FRAMESIZE_QVGA;
        case cfg::FrameSize::VGA: return FRAMESIZE_VGA;
        case cfg::FrameSize::SVGA: return FRAMESIZE_SVGA;
        case cfg::FrameSize::XGA: return FRAMESIZE_XGA;
        case cfg::FrameSize::UXGA: return FRAMESIZE_UXGA;
    }
    return FRAMESIZE_VGA;
}

CameraResult Camera::begin() {
    if (!mutex_) return CameraResult::NoMemory;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    if (initialized_) { xSemaphoreGive(mutex_); return CameraResult::Ok; }
    hasPsram_ = psramFound() && ESP.getPsramSize() > 0;
    camera_config_t camera{};
    camera.pin_pwdn = cfg::CAM_PWDN;
    camera.pin_reset = cfg::CAM_RESET;
    camera.pin_xclk = cfg::CAM_XCLK;
    camera.pin_sccb_sda = cfg::CAM_SIOD;
    camera.pin_sccb_scl = cfg::CAM_SIOC;
    camera.pin_d7 = cfg::CAM_Y9;
    camera.pin_d6 = cfg::CAM_Y8;
    camera.pin_d5 = cfg::CAM_Y7;
    camera.pin_d4 = cfg::CAM_Y6;
    camera.pin_d3 = cfg::CAM_Y5;
    camera.pin_d2 = cfg::CAM_Y4;
    camera.pin_d1 = cfg::CAM_Y3;
    camera.pin_d0 = cfg::CAM_Y2;
    camera.pin_vsync = cfg::CAM_VSYNC;
    camera.pin_href = cfg::CAM_HREF;
    camera.pin_pclk = cfg::CAM_PCLK;
    camera.xclk_freq_hz = cfg::CAMERA_XCLK_HZ;
    camera.ledc_timer = LEDC_TIMER_0;
    camera.ledc_channel = LEDC_CHANNEL_0;
    static_assert(cfg::CAMERA_FORMAT == cfg::PixelFormat::Jpeg, "Only JPEG supported");
    camera.pixel_format = PIXFORMAT_JPEG;
    camera.frame_size = frameSize(hasPsram_ ? cfg::CAMERA_DEFAULT_FRAME_SIZE
                                            : cfg::CAMERA_NO_PSRAM_FRAME_SIZE);
    camera.jpeg_quality = cfg::CAMERA_JPEG_QUALITY;
    camera.fb_count = cfg::MAX_JPEG_IN_FLIGHT;
    camera.fb_location = hasPsram_ ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
    camera.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
    softwareJpeg_ = false;
    esp_err_t result = esp_camera_init(&camera);
    if (result != ESP_OK) {
        esp_camera_deinit();
        // Fallback for sensors without hardware JPEG (e.g. GC2145).
        camera.pixel_format = PIXFORMAT_RGB565;
        camera.fb_count = 1;
        result = esp_camera_init(&camera);
        if (result == ESP_OK) softwareJpeg_ = true;
    }
    initialized_ = result == ESP_OK;
    if (initialized_) {
        sensor_t* s = esp_camera_sensor_get();
        if (s && s->id.PID == OV3660_PID) {
            s->set_vflip(s, 1);
            s->set_brightness(s, 1);
            s->set_saturation(s, -2);
        }
        Serial.printf("CAMERA_INIT pid=0x%x hw_jpeg=%u\n",
                      s ? static_cast<unsigned>(s->id.PID) : 0U,
                      softwareJpeg_ ? 0U : 1U);
    } else {
        esp_camera_deinit();
    }
    xSemaphoreGive(mutex_);
    return initialized_ ? CameraResult::Ok : CameraResult::InitFailed;
}

CameraResult Camera::capture(CameraFrame& out) {
    if (!mutex_) return CameraResult::NoMemory;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    if (!initialized_) { xSemaphoreGive(mutex_); return CameraResult::NotInitialized; }
    if (out.valid() || inFlight_ >= cfg::MAX_JPEG_IN_FLIGHT) {
        xSemaphoreGive(mutex_);
        return CameraResult::Busy;
    }
    ++inFlight_;  // Reserve before calling the blocking driver.
    xSemaphoreGive(mutex_);
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) {
        xSemaphoreTake(mutex_, portMAX_DELAY);
        --inFlight_;
        xSemaphoreGive(mutex_);
        return CameraResult::CaptureFailed;
    }
    CameraResult result = CameraResult::Ok;
    if (softwareJpeg_) {
        uint8_t* jpgBuf = nullptr;
        size_t jpgLen = 0;
        const bool encoded = frame2jpg(fb, 80, &jpgBuf, &jpgLen);
        esp_camera_fb_return(fb);
        if (!encoded || !jpgBuf) result = CameraResult::CaptureFailed;
        else if (jpgLen > cfg::CAMERA_MAX_JPEG_BYTES) result = CameraResult::TooLarge;
        else if (!isValidJpeg(jpgBuf, jpgLen, cfg::CAMERA_MAX_JPEG_BYTES)) result = CameraResult::InvalidJpeg;
        if (result != CameraResult::Ok) {
            free(jpgBuf);
            xSemaphoreTake(mutex_, portMAX_DELAY);
            --inFlight_;
            xSemaphoreGive(mutex_);
            return result;
        }
        out = CameraFrame::adopt(jpgBuf, jpgLen, jpgBuf, this, releaseSoftFrame);
        return CameraResult::Ok;
    }
    if (fb->len > cfg::CAMERA_MAX_JPEG_BYTES) result = CameraResult::TooLarge;
    else if (fb->format != PIXFORMAT_JPEG ||
             !isValidJpeg(fb->buf, fb->len, cfg::CAMERA_MAX_JPEG_BYTES)) {
        result = CameraResult::InvalidJpeg;
    }
    if (result != CameraResult::Ok) {
        releaseFrame(this, fb);
        return result;
    }
    out = CameraFrame::adopt(fb->buf, fb->len, fb, this, releaseFrame);
    return CameraResult::Ok;
}

void Camera::releaseFrame(void* context, void* handle) {
    auto* self = static_cast<Camera*>(context);
    auto* fb = static_cast<camera_fb_t*>(handle);
    xSemaphoreTake(self->mutex_, portMAX_DELAY);
    esp_camera_fb_return(fb);
    --self->inFlight_;
    xSemaphoreGive(self->mutex_);
}

void Camera::releaseSoftFrame(void* context, void* handle) {
    auto* self = static_cast<Camera*>(context);
    free(handle);
    xSemaphoreTake(self->mutex_, portMAX_DELAY);
    --self->inFlight_;
    xSemaphoreGive(self->mutex_);
}

CameraResult Camera::end() {
    if (!mutex_) return CameraResult::NoMemory;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    if (inFlight_) { xSemaphoreGive(mutex_); return CameraResult::Busy; }
    if (initialized_) {
        const esp_err_t result = esp_camera_deinit();
        if (result != ESP_OK) { xSemaphoreGive(mutex_); return CameraResult::InitFailed; }
        initialized_ = false;
        softwareJpeg_ = false;
    }
    xSemaphoreGive(mutex_);
    return CameraResult::Ok;
}

}  // namespace snapdoor
