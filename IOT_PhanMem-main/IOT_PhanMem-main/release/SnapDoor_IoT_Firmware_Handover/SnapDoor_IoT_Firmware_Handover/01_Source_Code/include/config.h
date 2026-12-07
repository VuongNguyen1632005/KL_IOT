#pragma once
// =============================================================================
// SnapDoor IoT — config.h
//
// Cấu hình phát triển TẬP TRUNG. Không hardcode các giá trị này ở nơi khác.
//
// TRẠNG THÁI: toàn bộ thông số dưới đây là PROVISIONAL (cấu hình phát triển tạm
// thời, PRE-01 mục 5). CHƯA được nhóm phê duyệt, CHƯA kiểm chứng trên thiết bị.
// Mỗi thông số có mã tương ứng trong docs/DECISIONS.md. Đổi giá trị ở đây phải
// cập nhật DECISIONS.md và test native test/test_native_config.
//
// File này phải biên dịch được cả ở môi trường native (không Arduino): không
// include header của framework ESP32 tại đây.
// =============================================================================

#include <stdint.h>

namespace snapdoor {
namespace cfg {

// ---------------------------------------------------------------------------
// Pinout — CỐ ĐỊNH theo docx 3.2 / Pics/3.jpg. Không tự đổi.
// ---------------------------------------------------------------------------
constexpr int DOOR_GPIO   = 13;   // MC-38 ↔ GND, INPUT_PULLUP, ngắt CHANGE
constexpr int BUZZER_GPIO = 12;   // điều khiển module còi 5V (GPIO12 = strapping, R-01)

// Mức logic: GIẢ ĐỊNH, CHƯA ĐO (HARDWARE_VERIFICATION_CHECKLIST HW-04, HW-02).
// Firmware phải coi đây là tham số chưa kiểm chứng, không phải sự thật.
constexpr bool DOOR_OPEN_LEVEL_HIGH      = true;   // giả định: mở = HIGH (pull-up), đóng = LOW
constexpr bool DOOR_LEVEL_VERIFIED       = false;
constexpr bool BUZZER_ACTIVE_LEVEL_HIGH  = false;  // MH-FMD: Active-LOW (低电平触发)
constexpr bool BUZZER_LEVEL_VERIFIED     = true;

// microSD: SD_MMC 1-bit (CLK14, CMD15, D0=2). 4-bit bị cấm (xung đột GPIO12/13).
enum class SdMode : uint8_t { OneBit };
constexpr SdMode SD_MODE = SdMode::OneBit;
constexpr const char* SD_MOUNT_POINT = "/sdcard";

// P-031: chỉ dùng bởi profile chẩn đoán trên board sau lệnh Serial rõ ràng.
constexpr const char* HW_TEST_SD_DIR = "/snapdoor_test";
constexpr const char* HW_TEST_SD_PROBE_PATH = "/snapdoor_test/probe.bin";
constexpr const char* HW_TEST_SD_JPEG_PATH = "/snapdoor_test/capture.jpg";

// ---------------------------------------------------------------------------
// Cảm biến / còi (P-001, P-002, P-007)
// ---------------------------------------------------------------------------
constexpr uint32_t DOOR_DEBOUNCE_MS             = 50;
constexpr uint32_t BUZZER_DEFAULT_DURATION_SEC  = 30;
constexpr uint32_t BUZZER_MIN_DURATION_SEC      = 1;
constexpr uint32_t BUZZER_MAX_DURATION_SEC      = 60;
// P-018: hành vi retrigger tạm thời, chờ nhóm duyệt.
constexpr bool BUZZER_RETRIGGER_RESTARTS_TIMER   = true;

// ---------------------------------------------------------------------------
// Camera (P-006). Ánh xạ sang FRAMESIZE_VGA / PIXFORMAT_JPEG trong module Camera
// (đã kiểm tra tồn tại trong esp32-camera của Arduino-ESP32 2.0.17).
// ---------------------------------------------------------------------------
enum class FrameSize : uint8_t { QVGA, VGA, SVGA, XGA, UXGA };
enum class PixelFormat : uint8_t { Jpeg };
constexpr FrameSize   CAMERA_DEFAULT_FRAME_SIZE = FrameSize::VGA;
constexpr PixelFormat CAMERA_FORMAT             = PixelFormat::Jpeg;
// P-019: local capture safety limits, not the Cloud image-size contract (O-002).
constexpr FrameSize CAMERA_NO_PSRAM_FRAME_SIZE = FrameSize::QVGA;
constexpr uint32_t CAMERA_MAX_JPEG_BYTES = 512U * 1024U;
constexpr int CAMERA_JPEG_QUALITY = 16;
constexpr int CAMERA_XCLK_HZ = 20000000;

// AI-Thinker ESP32-CAM OV2640 pin map, from docs/PINOUT.md.
constexpr int CAM_PWDN = 32, CAM_RESET = -1, CAM_XCLK = 0;
constexpr int CAM_SIOD = 26, CAM_SIOC = 27;
constexpr int CAM_Y9 = 35, CAM_Y8 = 34, CAM_Y7 = 39, CAM_Y6 = 36;
constexpr int CAM_Y5 = 21, CAM_Y4 = 19, CAM_Y3 = 18, CAM_Y2 = 5;
constexpr int CAM_VSYNC = 25, CAM_HREF = 23, CAM_PCLK = 22;

// P-020: bounded metadata parsing in Pending storage.
constexpr uint32_t PENDING_MAX_METADATA_BYTES = 2048;
constexpr uint32_t PENDING_ACK_QUARANTINE_SLOTS = 16; // P-030: bounded, no auto-delete
static_assert(PENDING_ACK_QUARANTINE_SLOTS > 0 && PENDING_ACK_QUARANTINE_SLOTS <= 100,
              "ACK quarantine must be bounded");

// ---------------------------------------------------------------------------
// Hàng đợi (P-008). EVENT_QUEUE chỉ chứa mô tả sự kiện (metadata nhỏ), KHÔNG
// chứa framebuffer JPEG. Số ảnh JPEG cùng lúc trong RAM bị giới hạn riêng cho
// tới khi đo được bộ nhớ PSRAM thật (R-09).
// ---------------------------------------------------------------------------
constexpr uint32_t EVENT_QUEUE_SIZE   = 8;
constexpr uint32_t MAX_JPEG_IN_FLIGHT = 1;
// P-021: capture/storage task resources; provisional until board profiling.
constexpr uint32_t CAPTURE_TASK_STACK_BYTES = 16384;
constexpr uint32_t CAPTURE_TASK_PRIORITY = 1;
static_assert(CAPTURE_TASK_STACK_BYTES >= 4096, "capture stack too small for SD/Camera calls");

// ---------------------------------------------------------------------------
// Mạng (P-009). Socket connect/response timeout là giới hạn cho từng call;
// tổng budget transport P-022 được kiểm tra riêng và vẫn cần đo trên board.
// ---------------------------------------------------------------------------
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS  = 10000;
constexpr uint32_t HTTP_CONNECT_TIMEOUT_MS  = 5000;
constexpr uint32_t HTTP_RESPONSE_TIMEOUT_MS = 10000;
// P-022: local transport bounds, not Cloud service limits.
constexpr uint32_t HTTP_TOTAL_TIMEOUT_MS = 20000;
constexpr uint32_t HTTP_MAX_RESPONSE_BYTES = 4096;
constexpr uint32_t HTTP_MAX_HEADER_BYTES = 4096;

// P-023: UTC trust/holdover policy; verify against real NTP and board RTC.
constexpr const char* NTP_SERVER = "pool.ntp.org";
constexpr int64_t NTP_MIN_EPOCH_UTC = 1704067200LL; // 2024-01-01T00:00:00Z
constexpr int64_t NTP_ROLLBACK_TOLERANCE_SEC = 2;
constexpr int64_t NTP_CLOCK_DRIFT_TOLERANCE_SEC = 120;
constexpr uint32_t NTP_TIMEOUT_MS = 10000;
constexpr uint32_t NTP_RESYNC_INTERVAL_MS = 6U * 60U * 60U * 1000U;
constexpr uint32_t NTP_HOLDOVER_MS = 24U * 60U * 60U * 1000U;

// P-024: network task resources; runtime measurements still required.
constexpr uint32_t NETWORK_TASK_STACK_BYTES = 16384;
constexpr uint32_t NETWORK_TASK_PRIORITY = 1;
constexpr uint32_t NETWORK_TICK_MS = 100;

// ---------------------------------------------------------------------------
// Control plane (P-010). OFFLINE_THRESHOLD do App/backend dùng; ghi ở đây để
// thống nhất với API_CONTRACT.
// ---------------------------------------------------------------------------
constexpr uint32_t HEARTBEAT_INTERVAL_MS    = 30000;
constexpr uint32_t OFFLINE_THRESHOLD_MS     = 90000;
constexpr uint32_t CONFIG_POLL_INTERVAL_MS  = 30000;
constexpr uint32_t COMMAND_POLL_INTERVAL_MS = 4000;
constexpr uint32_t COMMAND_EXPIRY_SEC       = 60;
// P-027: bounded control-plane handoff; no blocking wait in the control loop.
constexpr uint32_t CONTROL_REQUEST_QUEUE_SIZE = 2;
constexpr uint32_t CONTROL_RESULT_QUEUE_SIZE = 2;
constexpr uint32_t REMOTE_CAPTURE_QUEUE_SIZE = 1;
constexpr uint32_t COMMANDS_PER_POLL_LIMIT = 4;
constexpr uint32_t COMMAND_MAX_JSON_BYTES = 512;
// P-029: fixed NVS history; full ledger blocks new remote side effects.
constexpr uint32_t COMMAND_LEDGER_CAPACITY = 16;

// ---------------------------------------------------------------------------
// Retry (P-003): nhân đôi từ 5 s, trần 60 s → 5/10/20/40/60 s (docx 11.3).
// ---------------------------------------------------------------------------
constexpr uint32_t RETRY_INITIAL_DELAY_MS = 5000;
constexpr uint32_t RETRY_MAX_DELAY_MS     = 60000;
// P-025: one replay record per cycle; bounded scan cadence until board profiling.
constexpr uint32_t PENDING_SCAN_INTERVAL_MS = 2000;
constexpr uint32_t NETWORK_HANDOFF_QUEUE_SIZE = 1;

// ---------------------------------------------------------------------------
// Chính sách sự kiện theo chế độ (dùng bởi src/services/AlarmPolicy).
// P-004 (DISARMED vẫn chụp/ghi log): PROVISIONAL — CHƯA được nhóm chấp thuận,
//   chưa nối vào camera thật cho tới khi được duyệt.
// O-001 (BOOT_OPEN): OPEN — mặc định chỉ báo trạng thái ban đầu, không tạo event,
//   không còi, không chụp, không push.
// ---------------------------------------------------------------------------
constexpr bool DISARMED_CAPTURE_ENABLED = true;   // P-004 PROVISIONAL
constexpr bool DISARMED_LOG_ENABLED     = true;   // P-004 PROVISIONAL
constexpr bool BOOT_OPEN_EVENT_ENABLED  = false;  // O-001 OPEN
constexpr bool BOOT_OPEN_BUZZER         = false;  // O-001 OPEN
constexpr bool BOOT_OPEN_CAPTURE        = false;  // O-001 OPEN
constexpr bool BOOT_OPEN_NOTIFY         = false;  // O-001 OPEN

// ---------------------------------------------------------------------------
// Serial
// ---------------------------------------------------------------------------
constexpr uint32_t SERIAL_BAUD_RATE = 115200;

// ---------------------------------------------------------------------------
// Kiểm tra ràng buộc lúc biên dịch
// ---------------------------------------------------------------------------
static_assert(BUZZER_MIN_DURATION_SEC >= 1, "buzzer min must be >= 1 s");
static_assert(BUZZER_MIN_DURATION_SEC <= BUZZER_DEFAULT_DURATION_SEC &&
              BUZZER_DEFAULT_DURATION_SEC <= BUZZER_MAX_DURATION_SEC,
              "buzzer default must be within [min, max]");
static_assert(HTTP_RESPONSE_TIMEOUT_MS <= 65535, "HTTP response timeout bound");
static_assert(HTTP_TOTAL_TIMEOUT_MS < 0x80000000U, "millis deadline must be bounded");
static_assert(NTP_HOLDOVER_MS < 0x80000000U, "millis holdover must be bounded");
static_assert(OFFLINE_THRESHOLD_MS > HEARTBEAT_INTERVAL_MS, "offline threshold must exceed heartbeat interval");
static_assert(RETRY_INITIAL_DELAY_MS > 0 && RETRY_INITIAL_DELAY_MS <= RETRY_MAX_DELAY_MS, "retry bounds");
static_assert(EVENT_QUEUE_SIZE > 0 && MAX_JPEG_IN_FLIGHT > 0, "queue sizes");

}  // namespace cfg
}  // namespace snapdoor

// ---------------------------------------------------------------------------
// Bảo vệ: chế độ xác thực/không TLS của Mock Cloud chỉ được bật trong profile
// kiểm thử. Firmware production không được tự chuyển sang chế độ mock.
// ---------------------------------------------------------------------------
#if defined(SNAPDOOR_ALLOW_INSECURE_MOCK) && !defined(SNAPDOOR_TEST_PROFILE)
#error "SNAPDOOR_ALLOW_INSECURE_MOCK chỉ dùng kèm SNAPDOOR_TEST_PROFILE (không dùng cho production)"
#endif
