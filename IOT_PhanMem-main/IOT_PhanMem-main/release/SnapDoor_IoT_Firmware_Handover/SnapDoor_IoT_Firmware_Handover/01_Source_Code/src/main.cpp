// Prompt 04 control loop. Slow capture/storage stays in EventRuntime worker.
#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "hardware/DoorSensor.h"
#include "hardware/Buzzer.h"
#include "services/AlarmPolicy.h"
#include "services/ConfigManager.h"
#include "services/NvsConfigStore.h"
#include "services/EventPipeline.h"
#include "services/EventRuntime.h"
#include "network/TimeService.h"
#include "network/NetworkRuntime.h"
#if __has_include("secrets.h")
#include "secrets.h"
#define SNAPDOOR_HAS_LOCAL_SECRETS 1
#else
#define SNAPDOOR_HAS_LOCAL_SECRETS 0
#endif
#ifdef SNAPDOOR_HW_TEST_PROFILE
#include <WiFi.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include "hardware/BuzzerTimer.h"
#endif

using namespace snapdoor;

static DoorSensor door;
static Buzzer buzzer;
static NvsConfigStore nvs;
static ConfigManager* configManager = nullptr;
static NvsEpochStore epochStore;
static EventIdGenerator eventIds(epochStore);
static EventRuntime eventRuntime;
static EventManager eventManager(eventIds, eventRuntime);
static TimeService timeService;
static NetworkRuntime networkRuntime(timeService, eventRuntime.storage());

static ExecutionDecision checkRemote(const ControlRequest& request, bool policyAllowed) {
    const uint32_t currentMs = millis();
    const EventTime utc = timeService.eventTime(currentMs);
    return CommandManager::checkExecution(request.deadline, request.command_id,
        networkRuntime.commandDeviceId(), utc.valid ? utc.utc : nullptr,
        currentMs, policyAllowed);
}

#ifdef SNAPDOOR_HW_TEST_PROFILE
static BuzzerTimer diagnosticTimer;
static bool diagnosticTimerWasActive = false;

static void diagnosticStatus() {
    const uint32_t now = millis();
    const EventTime utc = timeService.eventTime(now);
    Serial.printf("DIAG_STATUS ms=%lu reset=%u gpio13=%u door=%u isr=%lu armed=%u\n",
                  static_cast<unsigned long>(now), static_cast<unsigned>(esp_reset_reason()),
                  static_cast<unsigned>(digitalRead(cfg::DOOR_GPIO)),
                  static_cast<unsigned>(door.state()),
                  static_cast<unsigned long>(door.interruptCount()),
                  configManager && configManager->snapshot().mode == ArmMode::Armed ? 1U : 0U);
    Serial.printf("DIAG_MEMORY free_heap=%lu psram_found=%u psram_size=%lu free_psram=%lu capture_stack_hwm=%lu\n",
                  static_cast<unsigned long>(ESP.getFreeHeap()), psramFound() ? 1U : 0U,
                  static_cast<unsigned long>(ESP.getPsramSize()),
                  static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
                  static_cast<unsigned long>(eventRuntime.stackHighWater()));
    Serial.printf("DIAG_NETWORK wifi_status=%u ip=%s time_valid=%u utc=%s queue_hwm=%lu\n",
                  static_cast<unsigned>(WiFi.status()), WiFi.localIP().toString().c_str(),
                  utc.valid ? 1U : 0U, utc.valid ? utc.utc : "null",
                  static_cast<unsigned long>(eventRuntime.queueHighWater()));
    Serial.printf("DIAG_GATES buzzer_verified=%u door_verified=%u cloud_ready=%u\n",
                  cfg::BUZZER_LEVEL_VERIFIED ? 1U : 0U,
                  cfg::DOOR_LEVEL_VERIFIED ? 1U : 0U,
                  networkRuntime.ready() ? 1U : 0U);
}

static void diagnosticCommand(const char* command) {
    if (strcmp(command, "DIAG HELP") == 0) {
        Serial.println("DIAG_COMMANDS STATUS SD CAMERA CAM_SD BUZZER_TIMER BUZZER");
    } else if (strcmp(command, "DIAG STATUS") == 0) {
        diagnosticStatus();
    } else if (strcmp(command, "DIAG BUZZER_TIMER") == 0) {
        diagnosticTimerWasActive = diagnosticTimer.start(millis(), cfg::BUZZER_MIN_DURATION_SEC);
        Serial.printf("DIAG_BUZZER_TIMER started=%u gpio12_untouched=1\n",
                      diagnosticTimerWasActive ? 1U : 0U);
    } else if (strcmp(command, "DIAG CLOUD_TEST") == 0) {
        const uint32_t ms = millis();
        ConfigSnapshot testCfg = configManager->snapshot();
        testCfg.mode = ArmMode::Armed;
        EventRecord ev{};
        const bool prep = eventManager.prepareTestCapture(
            testCfg, door.state(), ms, timeService.eventTime(ms), ev);
        eventRuntime.setCaptureAllowed(true);
        const IEventQueue::PushResult pr = prep ? eventRuntime.push(ev)
                                                : IEventQueue::PushResult::Unavailable;
        Serial.printf("DIAG_CLOUD_TEST prep=%u push=%u cloud_ready=%u event_id=%s\n",
                      prep ? 1U : 0U,
                      static_cast<unsigned>(pr),
                      networkRuntime.ready() ? 1U : 0U,
                      ev.event_id);
    } else if (strcmp(command, "DIAG BUZZER") == 0) {
        const ConfigSnapshot applied = configManager->snapshot();
        const bool allowed = buzzer.hardwareEnabled() &&
            applied.mode == ArmMode::Armed && applied.buzzer_enabled;
        const bool started = allowed && buzzer.start(millis(), cfg::BUZZER_MIN_DURATION_SEC);
        Serial.printf("DIAG_BUZZER allowed=%u started=%u\n", allowed ? 1U : 0U,
                      started ? 1U : 0U);
    } else {
        HardwareDiagnostic operation = HardwareDiagnostic::None;
        if (strcmp(command, "DIAG SD") == 0) operation = HardwareDiagnostic::SdReadWrite;
        else if (strcmp(command, "DIAG CAMERA") == 0) operation = HardwareDiagnostic::Camera;
        else if (strcmp(command, "DIAG CAM_SD") == 0) operation = HardwareDiagnostic::CameraToSd;
        if (operation == HardwareDiagnostic::None) Serial.println("DIAG_UNKNOWN_COMMAND");
        else Serial.printf("DIAG_QUEUED accepted=%u\n",
                           eventRuntime.requestDiagnostic(operation) ? 1U : 0U);
    }
}

// Bounded, explicit device diagnostic input. Never present in release builds.
static void readTestConfig() {
    static char line[ConfigManager::kMaxStoredBytes]{};
    static size_t length = 0;
    static bool overflow = false;
    for (unsigned i = 0; i < 16 && Serial.available(); ++i) {
        const char c = static_cast<char>(Serial.read());
        if (c == '\n') {
            if (!overflow && length) {
                line[length] = 0;
                if (strncmp(line, "DIAG ", 5) == 0) diagnosticCommand(line);
                else {
                    const ConfigApply result = configManager->applyJson(line);
                    if (result == ConfigApply::Applied) {
                        buzzer.applyConfig(configManager->snapshot());
                        eventRuntime.setCaptureAllowed(
                            configManager->snapshot().mode == ArmMode::Armed);
                    }
                    Serial.printf("CONFIG_APPLY_RESULT=%u\n", static_cast<unsigned>(result));
                }
            }
            length = 0;
            overflow = false;
        } else if (c != '\r') {
            if (length + 1 < sizeof(line)) line[length++] = c;
            else overflow = true;
        }
    }
}
#endif

void setup() {
    Serial.begin(cfg::SERIAL_BAUD_RATE);
    char deviceId[24];
    snprintf(deviceId, sizeof(deviceId), "SD-%012llX",
             static_cast<unsigned long long>(ESP.getEfuseMac()));
    const bool nvsReady = nvs.begin();
    static ConfigManager config(deviceId, nvs);
    configManager = &config;
    ConfigLoad loaded = config.load();
#ifdef SNAPDOOR_HW_TEST_PROFILE
    if (loaded == ConfigLoad::FactoryMissing || !config.snapshot().buzzer_enabled) {
        char initCfg[192]{};
        const uint32_t nextVer = config.snapshot().config_version + 1;
        snprintf(initCfg, sizeof(initCfg),
                 "{\"device_id\":\"%s\",\"armed\":true,\"buzzer_enabled\":true,"
                 "\"buzzer_duration\":5,\"notification_enabled\":true,\"config_version\":%lu}",
                 config.deviceId(), static_cast<unsigned long>(nextVer));
        if (config.applyJson(initCfg) == ConfigApply::Applied) loaded = ConfigLoad::Loaded;
    }
#endif
    buzzer.begin();
    buzzer.applyConfig(config.snapshot());
    eventRuntime.setCaptureAllowed(config.snapshot().mode == ArmMode::Armed);
    door.begin(millis());
    eventManager.begin(door.state());
    const bool idsReady = eventIds.begin(configManager->deviceId());
    eventRuntime.bindHandoff(networkRuntime);
    eventRuntime.bindRemoteSink(networkRuntime);
    eventRuntime.bindTime(timeService);
    networkRuntime.setStreamCamera(&eventRuntime.camera());
#if SNAPDOOR_HAS_LOCAL_SECRETS
#if defined(SECRET_DEVICE_TOKEN)
    {
        auto parseEndpoint = [](const char* url, const char* rootCa, const char* devId,
                                char* hostOut, size_t hostCap,
                                char* pathOut, size_t pathCap) -> CloudEndpoint {
            CloudEndpoint ep{};
            if (!url || !rootCa || !rootCa[0]) return ep;
            const char* hostStart = strncmp(url, "https://", 8) == 0 ? url + 8 : url;
            const char* slash = strchr(hostStart, '/');
            const size_t hostLen = slash ? static_cast<size_t>(slash - hostStart) : strlen(hostStart);
            if (hostLen == 0 || hostLen >= hostCap) return ep;
            memcpy(hostOut, hostStart, hostLen);
            hostOut[hostLen] = '\0';
            if (slash && strlen(slash) < pathCap) strcpy(pathOut, slash);
            ep.host = hostOut;
            ep.base_path = pathOut[0] ? pathOut : nullptr;
            ep.root_ca = rootCa;
            ep.device_token = SECRET_DEVICE_TOKEN;
            ep.device_id = devId;
            return ep;
        };
        if (strcmp(SECRET_DEVICE_TOKEN, "REPLACE_WITH_PER_DEVICE_TOKEN") != 0) {
            static char fbHost[96]{}, fbPath[96]{};
            static char supaHost[96]{}, supaPath[96]{};
            CloudEndpoint fb{};
            CloudEndpoint supa{};
#if defined(SECRET_PRIMARY_BASE_URL) && defined(SECRET_PRIMARY_ROOT_CA)
            fb = parseEndpoint(SECRET_PRIMARY_BASE_URL, SECRET_PRIMARY_ROOT_CA,
                               configManager->deviceId(), fbHost, sizeof(fbHost), fbPath, sizeof(fbPath));
#endif
#if defined(SECRET_SECONDARY_BASE_URL) && defined(SECRET_SECONDARY_ROOT_CA)
            supa = parseEndpoint(SECRET_SECONDARY_BASE_URL, SECRET_SECONDARY_ROOT_CA,
                                 configManager->deviceId(), supaHost, sizeof(supaHost), supaPath, sizeof(supaPath));
#endif
            networkRuntime.configureCloud(fb, supa);
        }
    }
#endif
#endif
    const bool workerReady = eventRuntime.begin();
    const bool networkReady = networkRuntime.begin();
    Serial.printf("SnapDoor P02: config=%u, door=%s, buzzer_hw=%s\n",
                  static_cast<unsigned>(loaded),
                  door.state() == DoorState::Open ? "OPEN" : "CLOSED",
                  buzzer.hardwareEnabled() ? "ENABLED" : "LOCKED");
    if (!nvsReady) Serial.println("NVS unavailable: factory-safe config only");
    if (!idsReady) Serial.println("EVENT_ID_UNAVAILABLE: events rejected; local alarm remains active");
    if (!workerReady) Serial.println("EVENT_WORKER_UNAVAILABLE: events rejected; local alarm remains active");
    if (!networkReady) Serial.println("NETWORK_WORKER_UNAVAILABLE: local alarm remains active");
#ifdef SNAPDOOR_HW_TEST_PROFILE
    Serial.println("DIAG_PROFILE_READY: send DIAG HELP; camera and SD require explicit commands");
    diagnosticStatus();
#endif
}

void loop() {
    const uint32_t nowMs = millis();
    if (networkRuntime.takeStopBuzzerRequest()) buzzer.stop();
    if (networkRuntime.takeBeepRequest()) buzzer.start(nowMs, 2);
    buzzer.update(nowMs);
    const DoorTransition transition = door.poll(nowMs);
    ControlRequest remote{};
    if (networkRuntime.takeControlRequest(remote)) {
        ControlResult result{};
        strcpy(result.command_id, remote.command_id);
        const ConfigSnapshot currentConfig = configManager->snapshot();
        const bool policyAllowed = currentConfig.mode == ArmMode::Armed &&
            (remote.type != ControlRequestType::TestBuzzer || currentConfig.buzzer_enabled);
        const ExecutionDecision due = remote.type == ControlRequestType::ApplyConfig
            ? ExecutionDecision::Allowed : checkRemote(remote, policyAllowed);
        if (due != ExecutionDecision::Allowed) {
            result.type = ControlResultType::CommandFinished;
            result.outcome = CommandOutcome::Rejected;
            strcpy(result.error_code, CommandManager::executionError(due));
        } else if (remote.type == ControlRequestType::ApplyConfig) {
            result.type = ControlResultType::ConfigApplied;
            result.config_apply = configManager->applyJson(remote.config_json);
            if (result.config_apply == ConfigApply::Applied)
                buzzer.applyConfig(configManager->snapshot());
            if (result.config_apply == ConfigApply::Applied)
                eventRuntime.setCaptureAllowed(
                    configManager->snapshot().mode == ArmMode::Armed);
        } else if (remote.type == ControlRequestType::TestBuzzer) {
            result.type = ControlResultType::CommandFinished;
            const ConfigSnapshot applied = configManager->snapshot();
            ExecutionDecision atStart = ExecutionDecision::Allowed;
            if (applied.mode != ArmMode::Armed || !applied.buzzer_enabled) {
                result.outcome = CommandOutcome::Rejected;
                strcpy(result.error_code, "POLICY_BLOCKED");
            } else if (!buzzer.hardwareEnabled()) {
                result.outcome = CommandOutcome::Rejected;
                strcpy(result.error_code, "GPIO12_UNVERIFIED");
            } else if ((atStart = checkRemote(remote, true)) != ExecutionDecision::Allowed) {
                result.outcome = CommandOutcome::Rejected;
                strcpy(result.error_code, CommandManager::executionError(atStart));
            } else if (buzzer.start(millis(), cfg::BUZZER_MIN_DURATION_SEC)) {
                result.outcome = CommandOutcome::Executed;
            } else {
                result.outcome = CommandOutcome::Failed;
                strcpy(result.error_code, "BUZZER_FAILED");
            }
        } else {
            const ConfigSnapshot applied = configManager->snapshot();
            EventRecord testEvent{};
            ExecutionDecision atQueue = ExecutionDecision::Allowed;
            if (applied.mode != ArmMode::Armed) {
                result.type = ControlResultType::CommandFinished;
                result.outcome = CommandOutcome::Rejected;
                strcpy(result.error_code, "POLICY_BLOCKED");
            } else if (!eventManager.prepareTestCapture(
                           applied, door.state(), nowMs, timeService.eventTime(nowMs), testEvent)) {
                result.type = ControlResultType::CommandFinished;
                result.outcome = CommandOutcome::Failed;
                strcpy(result.error_code, "EVENT_ID_ERROR");
            } else if (!networkRuntime.readyFor(testEvent)) {
                result.type = ControlResultType::CommandFinished;
                result.outcome = CommandOutcome::Rejected;
                strcpy(result.error_code, "CLOUD_ID_MISMATCH");
            } else if ((atQueue = checkRemote(remote, true)) != ExecutionDecision::Allowed) {
                result.type = ControlResultType::CommandFinished;
                result.outcome = CommandOutcome::Rejected;
                strcpy(result.error_code, CommandManager::executionError(atQueue));
            } else if (!eventRuntime.requestRemoteCapture(testEvent, remote.command_id,
                                                         remote.deadline)) {
                result.type = ControlResultType::CommandFinished;
                result.outcome = CommandOutcome::Failed;
                strcpy(result.error_code, "CAPTURE_QUEUE_FULL");
            } else result.type = ControlResultType::CaptureQueued;
        }
        if (!networkRuntime.submitControlResult(result))
            Serial.println("CONTROL_RESULT_QUEUE_FULL");
    }
#ifdef SNAPDOOR_HW_TEST_PROFILE
    readTestConfig();
    if (diagnosticTimerWasActive) {
        diagnosticTimer.update(nowMs);
        if (!diagnosticTimer.active()) {
            diagnosticTimerWasActive = false;
            Serial.println("DIAG_BUZZER_TIMER expired=1 gpio12_untouched=1");
        }
    }
#endif
    if (transition != DoorTransition::None) {
        // The control loop alone owns config, sensor FSM and buzzer. Queue send
        // is zero-wait. No camera, SD, network or worker mutex in this path.
        const ConfigSnapshot snapshot = configManager->snapshot();
        const EventTime eventTime = timeService.eventTime(nowMs);
        const DispatchOutcome outcome = eventManager.transition(
            transition, snapshot, defaultPolicySettings(), nowMs, nowMs, eventTime);
        if (outcome.actions.start_buzzer) {
            buzzer.start(nowMs, outcome.actions.buzzer_duration_sec);
        }
        // Rejected events are counted, never overwritten or reported SYNCED.
    }
    static uint32_t lastSnapshotMs = 0;
    if (uint32_t(nowMs - lastSnapshotMs) >= cfg::NETWORK_TICK_MS) {
        lastSnapshotMs = nowMs;
        ControlSnapshot snapshot{};
        snapshot.applied = configManager->snapshot();
        snapshot.door = door.state();
        snprintf(snapshot.boot_id, sizeof(snapshot.boot_id), "%s", eventIds.bootId());
        snapshot.uptime_ms = nowMs;
        networkRuntime.publishControlSnapshot(snapshot);
    }
#ifdef SNAPDOOR_HW_TEST_PROFILE
    if (transition != DoorTransition::None)
        Serial.printf("DIAG_DOOR transition=%u ms=%lu gpio13=%u\n",
                      static_cast<unsigned>(transition), static_cast<unsigned long>(nowMs),
                      static_cast<unsigned>(digitalRead(cfg::DOOR_GPIO)));
    // Opt-in diagnostic firmware only; no upload or buzzer activation is implied.
    static uint32_t lastCount = 0;
    const uint32_t count = door.interruptCount();
    if (count != lastCount) {
        Serial.printf("SENSOR_ISR_COUNT=%lu\n", static_cast<unsigned long>(count));
        lastCount = count;
    }
#endif
    yield();
}
