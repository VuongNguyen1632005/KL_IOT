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
    const bool wasActive = timer_.active();
    timer_.update(nowMs);
    if (wasActive != timer_.active()) writeLevel();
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
    if (cfg::BUZZER_ACTIVE_LEVEL_HIGH) {
        digitalWrite(cfg::BUZZER_GPIO, timer_.active() ? HIGH : LOW);
        pinMode(cfg::BUZZER_GPIO, OUTPUT);
    } else if (timer_.active()) {
        digitalWrite(cfg::BUZZER_GPIO, LOW);
        pinMode(cfg::BUZZER_GPIO, OUTPUT);
    } else {
        pinMode(cfg::BUZZER_GPIO, INPUT);
    }
}

}  // namespace snapdoor
