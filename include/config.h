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
constexpr uint8_t  LCD_DEFAULT_BRIGHTNESS   = 255;
constexpr uint8_t  LCD_ROTATION             = 1;     // Xoay ngang 320x240

// Kích thước hiển thị sau khi xoay ngang
constexpr int16_t  SCREEN_WIDTH             = 320;
constexpr int16_t  SCREEN_HEIGHT            = 240;

// =============================================================================
// 3. THÔNG SỐ CẢM BIẾN & THUẬT TOÁN LÂM SÀNG
// =============================================================================
// Cảm biến thân nhiệt y tế MAX30205
constexpr float    TEMP_OFFSET_C            = 4.7f;   // Độ chênh nhiệt độ bề mặt da sang thân nhiệt lõi (Core Temp)
constexpr float    SKIN_DETECT_THRESHOLD_C  = 30.0f;  // Ngưỡng nhiệt phát hiện tiếp xúc da (°C)
constexpr float    TEMP_EMA_ALPHA           = 0.25f;  // Hệ số lọc EMA (Exponential Moving Average)

// Cảm biến quang học MAX32664A + MAX30101 (SparkFun SEN-15219)
constexpr int8_t   BIO_RESET_PIN            = -1;
constexpr int8_t   BIO_MFIO_PIN             = -1;
constexpr uint8_t  BIO_MIN_CONFIDENCE       = 20;     // Ngưỡng tin cậy 20% giúp bắt nhịp nhạy và giữ liên tục
constexpr uint8_t  BIO_VALID_STATUS         = 3;      // Status = 3: Finger Detected
constexpr int      BIO_MIN_VALID_HR         = 35;     // Nhịp tim tối thiểu hợp lệ (bpm)
constexpr int      BIO_MIN_VALID_SPO2       = 70;     // SpO2 tối thiểu hợp lệ (%)
constexpr int      BIO_MAX_VALID_SPO2       = 100;    // SpO2 tối đa (%)
constexpr int      SPO2_CALIBRATION_OFFSET  = 13;     // Hệ số bù quang học (+13%) cho cảm biến mạch trần không có buồng tối kẹp ngón
constexpr uint32_t OPTICAL_TIMEOUT_MS       = 6000;   // Timeout giữ mẫu Persistence 6 giây (chống rớt nhịp)
constexpr uint32_t BIO_POLL_INTERVAL_MS     = 250;    // Chu kỳ đọc FIFO Bio Hub chuẩn 250ms (~4Hz theo khuyến nghị Maxim & SparkFun)



// =============================================================================
// 4. CHU KỲ HOẠT ĐỘNG HỆ THỐNG (SYSTEM TIMING)
// =============================================================================
constexpr uint32_t UI_UPDATE_INTERVAL_MS    = 1000;   // Chu kỳ 1Hz cập nhật UI và EWS
constexpr uint32_t MAIN_LOOP_DELAY_MS       = 20;     // Polling delay 20ms (~50Hz)

// =============================================================================
// 6. CẤU HÌNH NÚT BẤM ĐIỀU HƯỚNG & CẢM ỨNG ĐIỆN DUNG (FT6336G TOUCH & GESTURES)
// =============================================================================
constexpr uint8_t  BTN_PAGE_PIN             = 7;      // Nút chuyển màn hình trên mô phỏng / board mở rộng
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
// 7. CẤU HÌNH LƯU TRỮ FLASH LITTLEFS (STORE-AND-FORWARD & AUTO-PURGE)
// =============================================================================
constexpr const char* STORAGE_DATA_DIR      = "/vitals"; // Thư mục chứa các khối file nhị phân
constexpr uint16_t STORAGE_RECORDS_PER_FILE = 500;       // Số bản ghi tối đa / 1 file (~5KB/block)
constexpr uint16_t STORAGE_MAX_FILES        = 100;       // Tối đa 100 block file (~500KB - 1MB an toàn)
constexpr float    STORAGE_PURGE_THRESHOLD  = 85.0f;     // Ngưỡng % bộ nhớ đã dùng kích hoạt xóa dữ liệu cũ (FIFO)
constexpr uint32_t STORAGE_INTERVAL_NORMAL  = 5000;      // Chu kỳ lưu trữ khi bình thường (EWS = 0): 5 giây/lần
constexpr uint32_t STORAGE_INTERVAL_ALERT   = 1000;      // Chu kỳ lưu trữ khi cảnh báo (EWS >= 1): 1 giây/lần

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
// 8. CẤU HÌNH BLUETOOTH LOW ENERGY (BLE GATT SERVICE & CHARACTERISTICS)
// =============================================================================
constexpr const char* BLE_DEVICE_NAME        = "VitalCare-Node";
constexpr const char* BLE_SERVICE_UUID       = "19B10000-E8F2-537E-4F6C-D104768A1214";
constexpr const char* BLE_CHAR_LIVE_UUID     = "19B10001-E8F2-537E-4F6C-D104768A1214"; // NOTIFY: Live 10-byte VitalPacket
constexpr const char* BLE_CHAR_CTRL_UUID     = "19B10002-E8F2-537E-4F6C-D104768A1214"; // WRITE + NOTIFY: History Sync & Commands
constexpr const char* BLE_CHAR_TIME_UUID     = "19B10003-E8F2-537E-4F6C-D104768A1214"; // WRITE + READ: Unix Epoch Time Sync

// =============================================================================
// 9. CẤU HÌNH QUẢN LÝ NGUỒN & PIN LIPO (ES3C28P ON-BOARD BATTERY)
// =============================================================================
constexpr uint8_t  BATTERY_ADC_PIN           = 9;      // Chân ADC nối mạch phân áp pin trên board ES3C28P (BAT_ADC)
constexpr float    BATTERY_DIVIDER_RATIO     = 2.0f;   // Tỉ lệ phân áp phần cứng R14 & R15 (x2)
constexpr float    BATTERY_CALIBRATION_COEFF = 1.0f;   // Hệ số vi chỉnh sai số linh kiện (mặc định 1.0)
constexpr float    BATTERY_VOLTAGE_MAX       = 4.20f;  // Mức áp tối đa khi sạc đầy (100% LiPo)
constexpr float    BATTERY_VOLTAGE_MIN       = 3.30f;  // Ngưỡng áp cạn kiệt (0% an toàn bảo vệ cell pin)
constexpr float    BATTERY_CHARGING_THRESH   = 4.18f;  // Ngưỡng nhận diện cắm sạc qua IC TP4054
constexpr uint32_t BATTERY_POLL_INTERVAL_MS  = 1000;   // Chu kỳ đo & lọc áp pin (1 giây/lần)
