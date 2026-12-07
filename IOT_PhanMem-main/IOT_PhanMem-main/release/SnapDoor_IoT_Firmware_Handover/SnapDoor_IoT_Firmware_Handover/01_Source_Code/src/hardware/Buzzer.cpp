#include "Buzzer.h"
#include "config.h"

namespace snapdoor {

void Buzzer::begin() {
    timer_.stop();
    hardwareEnabled_ = cfg::BUZZER_LEVEL_VERIFIED;
    if (!hardwareEnabled_) return;  // GPIO12 remains high impedance until HW sign-off.
    if (cfg::BUZZER_ACTIVE_LEVEL_HIGH) {
        digitalWrite(cfg::BUZZER_GPIO, LOW);
        pinMode(cfg::BUZZER_GPIO, OUTPUT);
    } else {
        pinMode(cfg::BUZZER_GPIO, INPUT);
    }
}

bool Buzzer::start(uint32_t nowMs, uint32_t durationSec) {
    if (!hardwareEnabled_ || !timer_.start(nowMs, durationSec)) return false;
    writeLevel();
    return true;
}

void Buzzer::update(uint32_t nowMs) {
    timer_.update(nowMs);
    writeLevel();
}

void Buzzer::applyConfig(const ConfigSnapshot& config) {
    if (config.mode == ArmMode::Disarmed || !config.buzzer_enabled) stop();
}

void Buzzer::stop() {
    timer_.stop();
    writeLevel();
}

void Buzzer::writeLevel() {
    if (!hardwareEnabled_) return;
    // Pulse 250ms ON / 250ms OFF when active to reduce average current and brownout risk.
    const bool pulseOn = timer_.active() && ((millis() % 500U) < 250U);
    if (cfg::BUZZER_ACTIVE_LEVEL_HIGH) {
        digitalWrite(cfg::BUZZER_GPIO, pulseOn ? HIGH : LOW);
        pinMode(cfg::BUZZER_GPIO, OUTPUT);
    } else if (pulseOn) {
        digitalWrite(cfg::BUZZER_GPIO, LOW);
        pinMode(cfg::BUZZER_GPIO, OUTPUT);
    } else {
        pinMode(cfg::BUZZER_GPIO, INPUT);
    }
}

}  // namespace snapdoor
