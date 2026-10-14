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
constexpr uint32_t AUTO_CAROUSEL_MS         = 15000;  // Chu kỳ tự động luân phiên màn hình (15 giây)

// Cảm ứng điện dung FT6336G trên board ES3C28P
constexpr int8_t   TOUCH_PIN_INT            = 17;     // Chân INT cảm ứng FT6336G
constexpr uint8_t  TOUCH_I2C_ADDR           = 0x38;   // Địa chỉ I2C của chip FT6336G
constexpr int16_t  SWIPE_MIN_DISTANCE_PX    = 40;     // Khoảng cách vuốt tối thiểu để kích hoạt (pixel)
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
// 5. BẢNG MÀU Y TẾ 16-BIT (RGB565)
// =============================================================================
namespace MedicalColors {
    constexpr uint16_t BG           = 0x0000;  // Đen Dark mode
    constexpr uint16_t HEADER       = 0x10A2;  // Xanh navy sẫm header bar
    constexpr uint16_t CARD_BG      = 0x18E3;  // Nền card xám đen
    constexpr uint16_t CARD_BORDER  = 0x31A6;  // Viền card xám xanh
    constexpr uint16_t TEXT_DIM     = 0x8410;  // Nhãn phụ / đơn vị
    constexpr uint16_t TEXT_WHITE   = 0xFFFF;  // Trắng
    constexpr uint16_t TEXT_BLACK   = 0x0000;  // Đen

    constexpr uint16_t HR           = 0xF986;  // Đỏ tươi / Coral Red (Nhịp tim)
    constexpr uint16_t SPO2         = 0x06FD;  // Xanh lơ cyan / Oxygen Blue (SpO2)
    constexpr uint16_t TEMP         = 0xFD60;  // Vàng cam / Amber (Thân nhiệt)

    constexpr uint16_t SAFE         = 0x1D83;  // Xanh lục y tế (EWS 0 - Ổn định)
    constexpr uint16_t WARN         = 0xFD60;  // Vàng cam cảnh báo (EWS 1-2 - Cần theo dõi)
    constexpr uint16_t ALERT        = 0xF800;  // Đỏ cờ cấp cứu (EWS >= 3 - Nguy hiểm)
    constexpr uint16_t STANDBY      = 0x2124;  // Xám than chế độ chờ tiếp xúc

    constexpr uint16_t STORAGE_BAR  = 0x2945;  // Xanh ghi nền thanh dung lượng
    constexpr uint16_t STORAGE_OK   = 0x1D83;  // Xanh lục mức dung lượng an toàn (< 70%)
    constexpr uint16_t STORAGE_MID  = 0xFD60;  // Vàng cam mức dung lượng vừa (70 - 85%)
    constexpr uint16_t STORAGE_HIGH = 0xF800;  // Đỏ mức dung lượng cao (> 85%)
    constexpr uint16_t BLE_ACTIVE   = 0x3D1F;  // Xanh dương sáng (Bluetooth connected)
}

// =============================================================================
// 8. CẤU HÌNH BLUETOOTH LOW ENERGY (BLE GATT SERVICE & CHARACTERISTICS)
// =============================================================================
constexpr const char* BLE_DEVICE_NAME        = "VitalCare-Node";
constexpr const char* BLE_SERVICE_UUID       = "19B10000-E8F2-537E-4F6C-D104768A1214";
constexpr const char* BLE_CHAR_LIVE_UUID     = "19B10001-E8F2-537E-4F6C-D104768A1214"; // NOTIFY: Live 10-byte VitalPacket
constexpr const char* BLE_CHAR_CTRL_UUID     = "19B10002-E8F2-537E-4F6C-D104768A1214"; // WRITE + NOTIFY: History Sync & Commands
constexpr const char* BLE_CHAR_TIME_UUID     = "19B10003-E8F2-537E-4F6C-D104768A1214"; // WRITE + READ: Unix Epoch Time Sync
