#include "WiFiManager.h"
#include <WiFi.h>
#include <esp_system.h>
#include <string.h>

namespace snapdoor {

void WiFiManager::begin(const char* ssid, const char* password, uint32_t nowMs) {
    // Placeholder credentials must never trigger a network attempt.
    const bool configured = ssid && password && *ssid &&
        strncmp(ssid, "YOUR_", 5) != 0 && strncmp(password, "YOUR_", 5) != 0;
    ssid_ = configured ? ssid : nullptr;
    password_ = configured ? password : nullptr;
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.setAutoReconnect(true);
    state_.configure(configured, nowMs);
}

void WiFiManager::tick(uint32_t nowMs) {
    const bool hasIp = WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0,0,0,0);
    if (state_.step(nowMs, hasIp, esp_random())) {
        WiFi.disconnect(false);
        WiFi.begin(ssid_, password_);
    }
}

} // namespace snapdoor
