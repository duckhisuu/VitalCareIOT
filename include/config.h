#pragma once
#include <Arduino.h>

// =============================================================================
// 1. CẤU HÌNH GIAO TIẾP I2C & PINOUT NGOẠI VI
// =============================================================================
constexpr uint8_t  I2C_SDA_PIN              = 16;
constexpr uint8_t  I2C_SCL_PIN              = 15;
constexpr uint32_t I2C_FREQUENCY_HZ         = 100000;  // 100kHz Standard Mode
constexpr uint32_t I2C_TIMEOUT_MS           = 1000;

// Địa chỉ I2C các ngoại vi
constexpr uint8_t  MAX30205_I2C_ADDR        = 0x48;
constexpr uint8_t  MAX30205_TEMP_REG        = 0x00;
constexpr uint8_t  BIO_HUB_I2C_ADDR         = 0x55; // SparkFun SEN-15219 (MAX32664A)

// =============================================================================
// 2. CẤU HÌNH NGOẠI VI MÀN HÌNH SPI (ES3C28P / ILI9341 QUA LOVYANGFX)
// =============================================================================
constexpr int8_t   LCD_PIN_SCLK             = 12;
constexpr int8_t   LCD_PIN_MOSI             = 11;
constexpr int8_t   LCD_PIN_MISO             = 13;
constexpr int8_t   LCD_PIN_DC               = 46;
constexpr int8_t   LCD_PIN_CS               = 10;
constexpr int8_t   LCD_PIN_RST              = -1;
constexpr int8_t   LCD_PIN_BL               = 45;

constexpr uint16_t LCD_PANEL_WIDTH          = 240;
constexpr uint16_t LCD_PANEL_HEIGHT         = 320;
constexpr uint32_t LCD_SPI_FREQ             = 40000000;
constexpr uint32_t LCD_BL_PWM_FREQ          = 44100;
constexpr uint8_t  LCD_BL_PWM_CHANNEL       = 7;
constexpr uint8_t  LCD_DEFAULT_BRIGHTNESS   = 200;   // Độ sáng hoạt động tối ưu (~78%, hiển thị rõ nét, tiết kiệm ~15mA)
constexpr uint8_t  LCD_DIM_BRIGHTNESS       = 50;    // Độ sáng giảm nhẹ báo hiệu trước khi tắt màn hình (~20%)
constexpr uint8_t  LCD_ROTATION             = 1;     // Xoay ngang 320x240

// Kích thước hiển thị sau khi xoay ngang
constexpr int16_t  SCREEN_WIDTH             = 320;
constexpr int16_t  SCREEN_HEIGHT            = 240;

// =============================================================================
// 3. THÔNG SỐ CẢM BIẾN & THUẬT TOÁN (DỮ LIỆU THÔ — ĐỒNG BỘ STICKS3)
// =============================================================================
// Cảm biến nhiệt độ da MAX30205 (đọc thô raw / 256.0f, KHÔNG lọc EMA)
// & Mô hình ước tính nhiệt độ cơ thể (tương đương nhiệt kế miệng, giống StickS3)
constexpr float    TEMP_MIN_WORN_SKIN_C        = 30.0f;  // Da < 30.0°C -> chưa đeo / đeo lỏng (cờ LOOSE)
constexpr float    SKIN_DETECT_THRESHOLD_C     = TEMP_MIN_WORN_SKIN_C; // Alias tương thích UI
constexpr uint32_t TEMP_POLL_INTERVAL_MS       = 1000;   // Đọc MAX30205 mỗi 1 giây (1 Hz)
constexpr uint32_t TEMP_SAMPLE_INTERVAL_MS     = 10000;  // Lấy mẫu da vào cửa sổ cân bằng mỗi 10 giây
constexpr uint32_t TEMP_STABLE_WINDOW_MS       = 180000; // Cửa sổ hồi quy cân bằng nhiệt 3 phút
constexpr uint32_t TEMP_AVERAGE_WINDOW_MS      = 60000;  // Trung bình da 1 phút gần nhất
constexpr uint32_t TEMP_FIRST_ESTIMATE_MS      = 60000;  // Sau 1 phút đeo bắt đầu có ước tính tạm thời
constexpr float    TEMP_MAX_STABLE_RATE        = 0.05f;  // Cân bằng khi |độ dốc 3 phút| <= 0.05 °C/phút
constexpr float    TEMP_WARMUP_TAU_MIN         = 6.0f;   // Hằng số thời gian làm ấm dạng mũ (6 phút)
constexpr float    TEMP_MAX_WARMUP_CORR_C      = 2.5f;   // Giới hạn bù dự đoán làm ấm [0..2.5 °C]
constexpr float    TEMP_DEFAULT_OFFSET_C       = 2.2f;   // Độ lệch mặc định (miệng - cổ tay) khi chưa hiệu chuẩn
constexpr float    TEMP_MIN_OFFSET_C           = 0.0f;   // Biên dưới độ lệch hiệu chuẩn (°C)
constexpr float    TEMP_MAX_OFFSET_C           = 8.0f;   // Biên trên độ lệch hiệu chuẩn (°C)

// Cảm biến quang học MAX32664 + MAX30101 (SparkFun SEN-15219) — DỮ LIỆU THÔ MODE_ONE
// Không nhân hệ số, không bù SpO2, không lọc EMA/trung vị, không giữ mẫu giả
constexpr int8_t   BIO_RESET_PIN               = -1;     // Board ES3C28P không nối chân RST rời
constexpr int8_t   BIO_MFIO_PIN                = -1;     // Board ES3C28P không nối chân MFIO rời
constexpr uint8_t  BIO_MIN_CONFIDENCE          = 50;     // Ngưỡng tin cậy nhịp tim chuẩn chung (giống StickS3)
constexpr uint8_t  BIO_VALID_STATUS            = 3;      // Status == 3: phát hiện tiếp xúc ngón/da hợp lệ
constexpr uint32_t BIO_POLL_INTERVAL_MS        = 250;    // Chu kỳ đọc SEN-15219: 250 ms (4 Hz, giống StickS3)

// Bộ lọc thời gian cảnh báo sớm (dựa trên NEWS2 — 3 chỉ số, giống AlertService StickS3)
constexpr uint32_t ALERT_CONFIRM_MS            = 8000;   // CRITICAL phải kéo dài 8 s mới hú còi
constexpr uint32_t ALERT_UNCAL_TEMP_CONFIRM_MS = 300000; // CRITICAL chỉ do nhiệt độ chưa hiệu chuẩn: chờ 5 phút
constexpr uint32_t ALERT_CLEAR_MS              = 15000;  // Chỉ số hợp lệ không CRITICAL đủ 15 s mới thoát báo động
constexpr uint32_t ALERT_SILENCE_MS            = 120000; // Chạm màn hình im còi 120 s (kêu lại nếu nặng hơn hoặc hết giờ)
constexpr uint8_t  ALERT_EXTREME_SPO2          = 85;     // SpO2 <= 85% -> báo ngay không chờ 8 s
constexpr uint16_t ALERT_EXTREME_LOW_HR        = 35;     // HR < 35 bpm -> báo ngay không chờ 8 s
constexpr uint16_t ALERT_EXTREME_HIGH_HR       = 160;    // HR > 160 bpm -> báo ngay không chờ 8 s

// =============================================================================
// 4. CHU KỲ HOẠT ĐỘNG HỆ THỐNG, TIẾT KIỆM PIN & MÚI GIỜ (POWER & TIMING)
// =============================================================================
constexpr uint32_t CPU_FREQ_MHZ             = 80;     // Hạ xung nhịp ESP32-S3 xuống 80MHz (tương thích 100% BLE + SPI 40MHz, giảm >50% dòng MCU)
constexpr uint32_t UI_UPDATE_INTERVAL_MS    = 500;    // Chu kỳ 500ms (2Hz) cập nhật UI khi màn hình đang bật
constexpr uint32_t MAIN_LOOP_DELAY_MS       = 20;     // Polling delay 20ms (~50Hz) khi màn hình sáng (mượt cảm ứng)
constexpr uint32_t MAIN_LOOP_SLEEP_DELAY_MS = 50;     // Polling delay 50ms (~20Hz) khi màn hình ngủ (tiết kiệm CPU tối đa)
constexpr uint32_t SCREEN_DIM_TIMEOUT_MS    = 10000;  // Sau 10 giây không chạm ngón tay -> giảm độ sáng màn hình
constexpr uint32_t SCREEN_SLEEP_TIMEOUT_MS  = 15000;  // Sau 15 giây không chạm ngón tay -> tắt màn hình ngủ (cảm biến & BLE vẫn chạy)
constexpr uint32_t BLE_LIVE_INTERVAL_MS     = 1000;   // Chuẩn BLE_PROTOCOL.md: Gửi gói live 16B mỗi 1 giây khi có App kết nối
constexpr uint32_t BLE_STATUS_INTERVAL_MS   = 5000;   // Chuẩn BLE_PROTOCOL.md: Gửi gói status 19B mỗi 5 giây (hoặc ngay khi đổi trạng thái)
constexpr uint32_t BLE_SYNC_ACK_TIMEOUT_MS  = 10000;  // Chuẩn BLE_PROTOCOL.md: Chờ SYNC_ACK tối đa 10 giây
constexpr int16_t  DEFAULT_TZ_MINUTES       = 420;    // Múi giờ Việt Nam mặc định (UTC+7 = +420 phút)
constexpr int32_t  TIMEZONE_OFFSET_SEC      = 7 * 3600; // Múi giờ Việt Nam (UTC+7 / ICT: +7 giờ = 25200s)

// =============================================================================
// 6. CẤU HÌNH NÚT BẤM ĐIỀU HƯỚNG & CẢM ỨNG ĐIỆN DUNG (FT6336G TOUCH & GESTURES)
// =============================================================================
constexpr int8_t   BTN_PAGE_PIN             = -1;     // -1: Vô hiệu hóa (trên board ES3C28P GPIO 7 là chân I2S LRCK của Codec âm thanh)
constexpr uint8_t  BTN_BOOT_PIN             = 0;      // Nút BOOT tích hợp sẵn trên module ESP32-S3 DevKit
constexpr uint32_t BTN_DEBOUNCE_MS          = 250;    // Thời gian chống rung phím (Debounce)
constexpr uint32_t BOOT_POWER_OFF_HOLD_MS   = 2500;   // Giữ nút BOOT 2.5 giây để tắt nguồn thiết bị (Deep Sleep)
constexpr uint32_t AUTO_POWER_OFF_TIMEOUT_MS= 300000; // Tự động tắt sau 5 phút nếu không đeo & không thao tác (0 = tắt)

// Cảm ứng điện dung FT6336G trên board ES3C28P
constexpr int8_t   TOUCH_PIN_RST            = 18;     // Chân RESET cảm ứng FT6336G trên board ES3C28P (Active LOW)
constexpr int8_t   TOUCH_PIN_INT            = 17;     // Chân INT cảm ứng FT6336G trên board ES3C28P (Active LOW)
constexpr uint8_t  TOUCH_I2C_ADDR           = 0x38;   // Địa chỉ I2C của chip FT6336G
constexpr int16_t  SWIPE_MIN_DISTANCE_PX    = 30;     // Khoảng cách vuốt tối thiểu để kích hoạt (pixel)
constexpr uint32_t SWIPE_MAX_TIME_MS        = 800;    // Thời gian vuốt tối đa (ms)


// =============================================================================
// 7. CẤU HÌNH LƯU TRỮ SEGMENT CSV #v3 & ĐỆM RAM 60s (BLE_PROTOCOL.md v2)
// =============================================================================
constexpr const char* STORAGE_SEG_DIR       = "/segs";   // Thư mục chứa các segment CSV #v3 chờ đồng bộ
constexpr const char* STORAGE_LEGACY_DIR    = "/vitals"; // Thư mục cũ (tự dọn khi clearAllData)
constexpr uint32_t CSV_SAMPLE_INTERVAL_MS   = 1000;      // Lấy mẫu vào cửa sổ trung bình mỗi 1 giây (1 Hz)
constexpr uint32_t CSV_WINDOW_INTERVAL_MS   = 10000;     // Cửa sổ lấy trung bình 10 giây/bản ghi theo BLE_PROTOCOL.md
constexpr uint8_t  CSV_RAM_FLUSH_ROWS       = 6;         // Đệm RAM 6 dòng (= 60 giây) mới mở Flash ghi 1 lần (tiết kiệm điện Flash 12x)
constexpr size_t   CSV_SEGMENT_MAX_BYTES    = 16384;     // Tối đa 16 KiB / segment (~480 bản ghi #v3 ≈ 80 phút đo)
constexpr float    STORAGE_PURGE_THRESHOLD  = 85.0f;     // Ngưỡng % bộ nhớ đầy kích hoạt xóa segment cũ nhất (bật cờ LOG_OVERFLOW)

// =============================================================================
// 5. BẢNG MÀU Y TẾ 16-BIT (RGB565) - MODERN APPLE WATCH & GARMIN PASTEL GLOW
// =============================================================================
namespace MedicalColors {
    constexpr uint16_t BG               = 0x0000;  // Đen tuyền OLED (Deep Black #000000)
    constexpr uint16_t HEADER           = 0x0841;  // Nền thanh tiêu đề (#0A0E17)
    constexpr uint16_t PILL_HEADER      = 0x18E4;  // Nền capsule bo tròn tiêu đề (#181E29)
    constexpr uint16_t CARD_BG          = 0x10A3;  // Nền card Slate tối (#121620)
    constexpr uint16_t CARD_BORDER      = 0x2946;  // Viền card thanh lịch (#242D3D)
    constexpr uint16_t TEXT_DIM         = 0x9CD3;  // Chữ phụ / nhãn xám pastel (#9CA3AF)
    constexpr uint16_t TEXT_WHITE       = 0xFFFF;  // Trắng tinh (#FFFFFF)
    constexpr uint16_t TEXT_BLACK       = 0x0000;  // Đen (#000000)

    // Thẻ Nhịp tim (Pink/Rose Neon & Dark Wine)
    constexpr uint16_t HR_BORDER        = 0xCA28;  // Viền hồng neon (#CD425B)
    constexpr uint16_t HR_ICON          = 0xF9C8;  // Tim hồng neon (#FF375F)
    constexpr uint16_t HR               = 0xFFFF;  // Số đo trắng nổi bật
    constexpr uint16_t HR_PILL_BG       = 0x30E4;  // Nền pill độ tin cậy (#331520)
    constexpr uint16_t HR_PILL_TXT      = 0xFD51;  // Chữ hồng pastel (#FFAAB8)

    // Thẻ Oxy máu (Cyan/Teal Neon & Dark Teal)
    constexpr uint16_t SPO2_BORDER      = 0x0C78;  // Viền ngọc lam neon (#0DB8CF)
    constexpr uint16_t SPO2_ICON        = 0x07FF;  // Phổi ngọc lam (#00F0FF)
    constexpr uint16_t SPO2             = 0xFFFF;  // Số đo trắng nổi bật
    constexpr uint16_t SPO2_PILL_BG     = 0x0986;  // Nền pill trạng thái (#0D2830)
    constexpr uint16_t SPO2_PILL_TXT    = 0x7E3E;  // Chữ ngọc lam pastel (#7BE5F3)

    // Thẻ Thân nhiệt (Amber/Gold Neon & Dark Amber)
    constexpr uint16_t TEMP_BORDER      = 0xD4C2;  // Viền vàng hổ phách neon (#D89B10)
    constexpr uint16_t TEMP_ICON        = 0xFE00;  // Nhiệt kế vàng cam (#FFC107)
    constexpr uint16_t TEMP             = 0xFFFF;  // Số đo trắng nổi bật
    constexpr uint16_t TEMP_PILL_BG     = 0x31E1;  // Nền pill da tiếp xúc (#34220A)
    constexpr uint16_t TEMP_PILL_TXT    = 0xFEC8;  // Chữ vàng pastel (#FED876)

    // Banner Cảnh báo lâm sàng EWS
    constexpr uint16_t EWS_NORM_BG      = 0x0B86;  // Xanh lục sẫm an toàn (#0E3827)
    constexpr uint16_t EWS_NORM_BORDER  = 0x1D8A;  // Viền ngọc lục (#1EB574)
    constexpr uint16_t EWS_NORM_TXT     = 0x3FEF;  // Tiêu đề lục pastel sáng (#34D399)
    constexpr uint16_t EWS_NORM_SUB     = 0xA774;  // Mô tả lục pastel nhạt (#A7F3D0)

    constexpr uint16_t EWS_WARN_BG      = 0x3221;  // Hổ phách sẫm theo dõi (#38240A)
    constexpr uint16_t EWS_WARN_BORDER  = 0xFCE0;  // Viền cam hổ phách (#F59E0B)
    constexpr uint16_t EWS_WARN_TXT     = 0xFE84;  // Tiêu đề vàng cam (#FBBF24)
    constexpr uint16_t EWS_WARN_SUB     = 0xFED4;  // Mô tả cam nhạt (#FED7AA)

    constexpr uint16_t EWS_CRIT_BG      = 0x48A2;  // Đỏ đô thẫm nguy kịch (#4B1015)
    constexpr uint16_t EWS_CRIT_BORDER  = 0xF945;  // Viền đỏ neon cấp cứu (#F82B3E)
    constexpr uint16_t EWS_CRIT_TXT     = 0xF945;  // Tiêu đề đỏ rực (#FF3B4E)
    constexpr uint16_t EWS_CRIT_SUB     = 0xFE38;  // Mô tả đỏ nhạt (#FECDD3)

    // Icons & Trạng thái phần cứng
    constexpr uint16_t BLE_BLUE         = 0x2CDD;  // Xanh dương Bluetooth (#2F80ED)
    constexpr uint16_t SD_GREY          = 0xCE79;  // Xám sáng thẻ SD (#CFD8DC)
    constexpr uint16_t BAT_GREEN        = 0x2649;  // Xanh lá pin (#27AE60)
    constexpr uint16_t BAT_BOLT         = 0xFFE0;  // Tia sét vàng (#FFEB3B)
    constexpr uint16_t PURPLE           = 0x9A7C;  // Tím chip CPU (#9B51E0)
    constexpr uint16_t ORANGE           = 0xF3C0;  // Cam sóng tưới máu (#F2994A)
    constexpr uint16_t GRID_LINE        = 0x1905;  // Đường lưới biểu đồ (#1A233A)
    constexpr uint16_t DOT_INACTIVE     = 0x39E7;  // Chấm trang mờ (#374151)
    constexpr uint16_t DOT_ACTIVE       = 0xFFFF;  // Chấm trang sáng (#FFFFFF)

    // Tương thích ngược
    constexpr uint16_t SAFE             = EWS_NORM_TXT;
    constexpr uint16_t WARN             = EWS_WARN_TXT;
    constexpr uint16_t ALERT            = EWS_CRIT_TXT;
    constexpr uint16_t STANDBY          = 0x2965;
    constexpr uint16_t STORAGE_BAR      = 0x1905;
    constexpr uint16_t STORAGE_OK       = EWS_NORM_BORDER;
    constexpr uint16_t STORAGE_MID      = EWS_WARN_BORDER;
    constexpr uint16_t STORAGE_HIGH     = EWS_CRIT_BORDER;
    constexpr uint16_t BLE_ACTIVE       = BLE_BLUE;
    constexpr uint16_t BATTERY_BOLT     = BAT_BOLT;
}

// =============================================================================
// 8. GIAO THỨC BLUETOOTH LOW ENERGY — CHUẨN BLE_PROTOCOL.md (FLUTTER APP)
// =============================================================================
constexpr const char* BLE_DEVICE_PREFIX      = "VitalCare"; // Tên quảng bá động: VitalCare-XXXX (4 hex cuối MAC)
constexpr const char* BLE_FIXED_DEVICE_NAME  = "";             // Rỗng: tên tự sinh VitalCare-XXXX theo MAC Bluetooth; điền tên (vd "VC-DEMO-BN01") để cố định
constexpr uint8_t     BLE_PROTOCOL_VERSION   = 2;           // Giao thức BLE v2 (live mang skin+body temp, hỗ trợ 0x06/0x07, CSV #v3)
constexpr uint16_t    BLE_TARGET_MTU         = 185;         // MTU đề nghị theo BLE_PROTOCOL.md (185 bytes)
constexpr const char* BLE_SERVICE_UUID       = "06b40001-765e-4d79-a126-f95ef3affd61";
constexpr const char* BLE_CHAR_LIVE_UUID     = "06b40002-765e-4d79-a126-f95ef3affd61"; // READ, NOTIFY (16 bytes, 1Hz)
constexpr const char* BLE_CHAR_CTRL_UUID     = "06b40003-765e-4d79-a126-f95ef3affd61"; // WRITE, WRITE_NR (0x01..0x07: SET_TIME, SYNC_*, CLEAR_LOG, SET_TEMP_OFFSET, CALIBRATE_TEMP)
constexpr const char* BLE_CHAR_SYNC_UUID     = "06b40004-765e-4d79-a126-f95ef3affd61"; // NOTIFY (Batch CSV chunks + CRC32)
constexpr const char* BLE_CHAR_STATUS_UUID   = "06b40005-765e-4d79-a126-f95ef3affd61"; // READ, NOTIFY (19 bytes device telemetry)

// =============================================================================
// 9. CẤU HÌNH QUẢN LÝ NGUỒN & PIN LIPO (ES3C28P SMART FUEL-GAUGE)
// =============================================================================
constexpr uint8_t  BATTERY_ADC_PIN            = 9;      // Chân ADC nối mạch phân áp pin trên board ES3C28P (BAT_ADC)
constexpr float    BATTERY_DIVIDER_RATIO      = 2.0f;   // Tỉ lệ phân áp phần cứng R14 & R15 (x2)
constexpr float    BATTERY_CALIBRATION_COEFF  = 1.0f;   // Hệ số vi chỉnh sai số linh kiện (mặc định 1.0)
constexpr float    BATTERY_VOLTAGE_MAX        = 4.20f;  // Mức áp tối đa khi sạc đầy (100% LiPo)
constexpr float    BATTERY_VOLTAGE_MIN        = 3.30f;  // Ngưỡng áp cạn kiệt (0% an toàn bảo vệ cell pin)
constexpr float    BATTERY_CHARGING_THRESH    = 4.185f; // Ngưỡng áp CV nhận diện IC sạc TP4054 đang duy trì nguồn áp
constexpr float    BATTERY_LOAD_SAG_COMP_V    = 0.03f;  // Bù sụt áp nội trở khi đèn nền màn hình đang bật (+30mV)
constexpr float    BATTERY_CHG_JUMP_DETECT_V  = 0.055f; // Bước nhảy áp nhận diện vừa cắm sạc Type-C (+55mV)
constexpr float    BATTERY_UNPLUG_DROP_V      = 0.040f; // Bước sụt áp nhận diện vừa rút dây sạc (-40mV)
constexpr float    BATTERY_CHG_OFFSET_DEFAULT = 0.14f;  // Độ dâng áp nội trở mặc định khi sạc qua TP4054 (~140mV)
constexpr uint32_t BATTERY_CHARGE_STEP_MS     = 40000;  // Giới hạn tốc độ tăng % khi sạc: tối đa +1% mỗi 40s (chống nhảy 83%->100%)
constexpr uint32_t BATTERY_DISCHARGE_STEP_MS  = 45000;  // Giới hạn tốc độ giảm % khi xả: tối đa -1% mỗi 45s (chống sụt áp ảo)
constexpr uint32_t BATTERY_POLL_INTERVAL_MS   = 1000;   // Chu kỳ đo & lọc áp pin (1 giây/lần)
