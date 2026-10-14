#pragma once
#include <Arduino.h>

// =============================================================================
// PHÂN CẤP MỨC ĐỘ CẢNH BÁO LÂM SÀNG
// =============================================================================
enum class AlertLevel : uint8_t {
    NO_PATIENT = 0,   // Chưa phát hiện bệnh nhân đeo thiết bị / tiếp xúc ngón tay
    NORMAL     = 1,   // Tình trạng ổn định (EWS = 0)
    WARNING    = 2,   // Cần theo dõi sát (EWS = 1 - 2)
    CRITICAL   = 3    // Báo động nguy hiểm (EWS >= 3)
};

// =============================================================================
// CẤU TRÚC DỮ LIỆU CẢM BIẾN NỘI BỘ
// =============================================================================
struct SensorData {
    uint32_t timestamp = 0;       // Unix epoch timestamp từ RTC DS3231
    int heartRate = 0;           // Nhịp tim (bpm, 0 nếu mất tiếp xúc)
    int spO2 = 0;                // Nồng độ oxy trong máu đã hiệu chuẩn (% SpO2, 0 nếu mất tiếp xúc)
    int rawSpO2 = 0;             // Nồng độ oxy thô đo trực tiếp từ MAX32664 (%)
    int confidence = 0;          // Độ tin cậy thuật toán từ MAX32664 (%)
    float rawSkinTemp = 0.0f;     // Thân nhiệt da đo trực tiếp từ MAX30205 (°C)
    float coreTemp = 0.0f;        // Thân nhiệt lõi sau bộ lọc EMA + bù nhiệt (°C)
    bool fingerDetected = false;  // Cờ báo ngón tay/da đang tiếp xúc bề mặt cảm biến
    bool tempValid = false;       // Cờ báo giao tiếp I2C cảm biến nhiệt độ thành công
};

// =============================================================================
// CẤU TRÚC KẾT QUẢ ĐÁNH GIÁ ĐIỂM CẢNH BÁO SỚM EWS
// =============================================================================
struct EWSResult {
    int score = 0;                      // Tổng điểm cảnh báo sớm EWS
    AlertLevel level = AlertLevel::NO_PATIENT;
    const char* statusTitle = "";       // Tiêu đề trạng thái hiển thị
    const char* statusDesc = "";        // Diễn giải lâm sàng chi tiết
    uint16_t statusColor = 0;           // Mã màu nền RGB565 tương ứng
    uint16_t textColor = 0;             // Mã màu chữ RGB565 tương ứng
};

// =============================================================================
// GÓI TIN CHUẨN 10-BYTE PACKED (LITTLEFS STORAGE & BLE GATT SERVICE)
// =============================================================================
#pragma pack(push, 1)
struct VitalPacket {
    uint32_t timestamp;   // 4 bytes: Unix epoch timestamp
    uint8_t  heartRate;   // 1 byte : 0 - 255 bpm
    uint8_t  spO2;        // 1 byte : 0 - 100 %
    int16_t  tempCenti;   // 2 bytes: Thân nhiệt nhân 100 (vd 37.25°C -> 3725)
    uint8_t  ewsScore;    // 1 byte : Điểm cảnh báo sớm EWS (0 - 9)
    uint8_t  statusFlags; // 1 byte : Bitmask trạng thái:
                          //   bit 0: fingerDetected (1=có tiếp xúc, 0=rời tay)
                          //   bit 1: tempValid (1=nhiệt độ hợp lệ)
                          //   bit 2-3: AlertLevel (0:NO_PATIENT, 1:NORMAL, 2:WARNING, 3:CRITICAL)
                          //   bit 4-7: Reserved (dành cho BLE sync/Store-and-forward ACK)
};
#pragma pack(pop)

// Ràng buộc nghiêm ngặt kích thước gói tin đúng 10 bytes trong thời gian biên dịch
static_assert(sizeof(VitalPacket) == 10, "VitalPacket must be exactly 10 bytes packed for IoMT storage and BLE GATT!");

// =============================================================================
// PHÂN LOẠI CỬ CHỈ CẢM ỨNG MÀN HÌNH (TOUCH GESTURES)
// =============================================================================
enum class TouchGesture : uint8_t {
    NONE        = 0,
    SWIPE_LEFT  = 1,  // Vuốt từ phải sang trái (Chuyển sang trang kế tiếp)
    SWIPE_RIGHT = 2,  // Vuốt từ trái sang phải (Chuyển về trang trước)
    TAP         = 3   // Chạm nhẹ vào màn hình
};

// =============================================================================
// CHẾ ĐỘ MÀN HÌNH HIỂN THỊ (SCREEN NAVIGATION)
// =============================================================================
enum class ScreenMode : uint8_t {
    LIVE_DASHBOARD  = 0,  // Màn hình 1: Theo dõi sinh tồn trực tiếp thời gian thực
    HISTORY_STORAGE = 1   // Màn hình 2: Lịch sử đo & Quản lý bộ nhớ Flash
};

// =============================================================================
// THỐNG KÊ TRẠNG THÁI LƯU TRỮ FLASH LITTLEFS
// =============================================================================
struct StorageStats {
    size_t   totalBytes        = 0;     // Tổng dung lượng phân vùng LittleFS (Bytes)
    size_t   usedBytes         = 0;     // Dung lượng đã sử dụng (Bytes)
    size_t   freeBytes         = 0;     // Dung lượng còn trống (Bytes)
    float    usagePercent      = 0.0f;  // Tỷ lệ chiếm dụng bộ nhớ (%)
    size_t   totalRecords      = 0;     // Tổng số lượng bản ghi sinh hiệu đã lưu
    float    estDaysRemaining  = 0.0f;  // Thời gian lưu trữ còn lại ước tính (Ngày)
    uint16_t fileCount         = 0;     // Số lượng block file hiện có trong phân vùng
};

