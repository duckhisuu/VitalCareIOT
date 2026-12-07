#pragma once
#include <Arduino.h>

// =============================================================================
// PHÂN CẤP MỨC ĐỘ CẢNH BÁO LÂM SÀNG (CHUẨN NEWS2 - ROYAL COLLEGE OF PHYSICIANS)
// =============================================================================
enum class AlertLevel : uint8_t {
    NO_PATIENT = 0,   // Chưa phát hiện bệnh nhân đeo thiết bị / tiếp xúc ngón tay
    NORMAL     = 1,   // Tình trạng ổn định (NEWS2 = 0)
    WARNING    = 2,   // Nguy cơ thấp: cần theo dõi (NEWS2 = 1 - 4, không có điểm đơn 3)
    CRITICAL   = 3    // Nguy cơ đỏ/trung bình/cao: báo động (NEWS2 >= 5 hoặc có 1 chỉ số = 3 điểm)
};

// =============================================================================
// THÔNG TIN TRẠNG THÁI NGUỒN & PIN LIPO (BATTERY TELEMETRY)
// =============================================================================
struct BatteryInfo {
    float   voltage     = 0.0f;   // Điện áp pin đo được (V), ví dụ 3.85V
    uint8_t percentage  = 0;      // Dung lượng pin ước tính (0 - 100%)
    bool    isCharging  = false;  // Trạng thái cắm sạc qua cổng Type-C
    bool    isLow       = false;  // Cảnh báo pin yếu (< 20%)
};

// =============================================================================
// TRẠNG THÁI ƯỚC TÍNH NHIỆT ĐỘ CƠ THỂ TỪ DA CỔ TAY (ĐỒNG BỘ STICKS3)
// =============================================================================
enum class BodyTempState : uint8_t {
    Unavailable = 0, // Không đọc được MAX30205
    NotWorn     = 1, // Nhiệt độ da < 30.0°C (không đeo / đeo lỏng)
    Measuring   = 2, // Vừa đeo < 1 phút: chưa có ước tính thân nhiệt cơ thể
    Stabilizing = 3, // Đã đủ 1 phút, chưa cân bằng: số tạm thời (cờ TEMP_UNSTABLE)
    Stable      = 4  // Đã cân bằng nhiệt (|độ dốc 3 phút| <= 0.05 °C/phút)
};

struct BodyTempInfo {
    BodyTempState state      = BodyTempState::Unavailable;
    float         skinC      = 0.0f;  // Nhiệt độ da thô mới nhất (°C)
    float         bodyC      = 0.0f;  // Nhiệt độ cơ thể ước tính (°C) khi Stabilizing/Stable
    float         offsetC    = 2.2f;  // Độ lệch (miệng - cổ tay), mặc định 2.2°C
    bool          calibrated = false; // true nếu đã hiệu chuẩn cá nhân & lưu NVS

    bool stable() const { return state == BodyTempState::Stable; }
    bool hasEstimate() const {
        return (state == BodyTempState::Stabilizing || state == BodyTempState::Stable) && bodyC > 0.0f;
    }
};

// =============================================================================
// CẤU TRÚC DỮ LIỆU CẢM BIẾN NỘI BỘ (GIỮ NGUYÊN SỐ THÔ TỪ CẢM BIẾN)
// =============================================================================
struct SensorData {
    uint32_t timestamp = 0;       // Local Unix timestamp phục vụ hiển thị

    // Số liệu THÔ nguyên bản từ MAX32664 (SEN-15219, không lọc / không nhân / không bù)
    bool     bioValid        = false; // Đã đọc thành công mẫu từ SEN-15219
    uint16_t rawHeartRate    = 0;     // Nhịp tim thô từ chip (bpm)
    uint8_t  rawSpO2         = 0;     // SpO2 thô từ chip (%)
    uint8_t  rawConfidence   = 0;     // Độ tin cậy nhịp tim thô từ chip (0-100%)
    uint8_t  fingerStatus    = 0;     // 0=không vật, 1=đang dò, 2=vật khác, 3=ngón tay/tiếp xúc tốt

    // Kết quả đánh giá chất lượng mẫu dùng chung (evaluateBioSample — giống StickS3)
    bool     fingerDetected  = false; // bioValid && fingerStatus == 3
    bool     heartRateValid  = false; // fingerDetected && rawHeartRate > 0 && rawConfidence >= 50
    bool     spo2Valid       = false; // heartRateValid && rawSpO2 > 0 && rawSpO2 <= 100

    // Giá trị hiển thị (bằng đúng giá trị THÔ khi hợp lệ, 0 nếu không hợp lệ)
    int      heartRate       = 0;
    int      spO2            = 0;
    int      confidence      = 0;

    // Nhiệt độ da THÔ từ MAX30205 (raw / 256.0f, KHÔNG EMA) & ước tính nhiệt độ cơ thể
    bool         skinTempValid = false; // Đọc MAX30205 thành công
    float        rawSkinTemp   = 0.0f;  // Nhiệt độ da thô (°C)
    float        coreTemp      = 0.0f;  // Nhiệt độ cơ thể ước tính (°C, 0 nếu chưa có)
    bool         tempValid     = false; // true khi bodyTemp.hasEstimate()
    BodyTempInfo bodyTemp;              // Trạng thái chi tiết bộ ước tính (Measuring/Stabilizing/Stable)

    BatteryInfo battery;                // Trạng thái điện áp & pin LiPo
};

// =============================================================================
// KẾT QUẢ ĐIỂM CẢNH BÁO SỚM DỰA TRÊN NEWS2 (3/6 CHỈ SỐ, TỐI ĐA 9 ĐIỂM)
// =============================================================================
struct EWSResult {
    int score = 0;                      // Tổng điểm cảnh báo sớm (0 - 9 với 3 chỉ số)
    bool hasRedScore = false;           // true nếu có ít nhất 1 chỉ số đơn lẻ đạt 3 điểm
    bool criticalWithoutTemp = false;   // true nếu CRITICAL chỉ tính riêng HR/SpO2
    bool extreme = false;               // true nếu SpO2 <= 85%, HR < 35 hoặc HR > 160 (báo ngay)
    bool hrScored = false;              // HR > 0 điểm trong lần đánh giá này
    bool spo2Scored = false;            // SpO2 > 0 điểm trong lần đánh giá này
    bool tempScored = false;            // Nhiệt độ > 0 điểm trong lần đánh giá này
    bool tempCalibrated = false;        // Nhiệt độ tham gia chấm điểm đã hiệu chuẩn chưa
    bool signalLost = false;            // Đang giữ CRITICAL nhưng mất tín hiệu chỉ số gây cảnh báo
    bool soundOn = false;               // Trạng thái bật/tắt còi sau bộ lọc thời gian
    bool silenced = false;              // Đang tạm dừng còi (120 s)
    uint32_t silenceRemainingMs = 0;    // Thời gian im còi còn lại (ms)
    AlertLevel level = AlertLevel::NO_PATIENT;
    const char* statusTitle = "";       // Tiêu đề trạng thái hiển thị
    const char* statusDesc = "";        // Diễn giải lâm sàng chi tiết
    uint16_t statusColor = 0;           // Mã màu nền RGB565 tương ứng
    uint16_t textColor = 0;             // Mã màu chữ RGB565 tương ứng
};

// =============================================================================
// GÓI TIN NỘI BỘ 10-BYTE PHỤC VỤ HIỂN THỊ ĐỒ THỊ & LỊCH SỬ TRÊN MÀN HÌNH TFT
// =============================================================================
#pragma pack(push, 1)
struct VitalPacket {
    uint32_t timestamp;   // 4 bytes: Local Unix timestamp để vẽ giờ trên màn hình
    uint8_t  heartRate;   // 1 byte : 0 - 255 bpm
    uint8_t  spO2;        // 1 byte : 0 - 100 %
    int16_t  tempCenti;   // 2 bytes: Thân nhiệt nhân 100 (vd 36.65°C -> 3665)
    uint8_t  ewsScore;    // 1 byte : Điểm cảnh báo sớm EWS (0 - 9)
    uint8_t  statusFlags; // 1 byte : Cờ trạng thái nội bộ UI
};
#pragma pack(pop)

static_assert(sizeof(VitalPacket) == 10, "VitalPacket must be 10 bytes packed!");

// =============================================================================
// CHUẨN GIAO THỨC BLE_PROTOCOL.md (TƯƠNG THÍCH 100% APP FLUTTER CỦA NHÓM)
// =============================================================================

// Mục 3.5: Bit flags của gói `live` và bản ghi CSV
namespace BleSampleFlags {
    constexpr uint8_t TIME_INVALID = 0x01; // Giờ chưa được chỉnh (ts trong CSV là giây từ lúc boot)
    constexpr uint8_t TEMP_INVALID = 0x02; // Lỗi đọc cảm biến nhiệt MAX30205 (không dùng cho trường hợp chưa đeo)
    constexpr uint8_t BIO_INVALID  = 0x04; // Nhịp tim không hợp lệ (không tiếp xúc hoặc độ tin cậy thấp)
    constexpr uint8_t LOOSE        = 0x08; // Không đeo / đeo lỏng (nhiệt độ da < 30.0°C — MIN_WORN_SKIN_C)
    constexpr uint8_t ALERT        = 0x10; // Thiết bị đang báo động mức CRITICAL (đã qua bộ lọc thời gian AlertFilter)
    constexpr uint8_t SPO2_INVALID = 0x20; // SpO2 chưa tính xong (spo2 == 0) hoặc nhịp tim không hợp lệ
    constexpr uint8_t TEMP_UNSTABLE     = 0x40; // Chưa có nhiệt độ cơ thể (không đeo / chưa đủ ấm): bodyTemperatureX100 không dùng được
    constexpr uint8_t TEMP_UNCALIBRATED = 0x80; // Nhiệt độ cơ thể ước tính bằng độ lệch mặc định, chưa hiệu chuẩn theo nhiệt kế
}

// Mục 3.2: Bit flags của gói `status` (19 bytes)
namespace BleStatusFlags {
    constexpr uint8_t RTC_VALID       = 0x01; // Đồng hồ thiết bị đã được chỉnh chuẩn UTC
    constexpr uint8_t SEN_READY       = 0x02; // Cảm biến SEN-15219 sẵn sàng
    constexpr uint8_t SYNCING         = 0x04; // Đang truyền dữ liệu đồng bộ batch
    constexpr uint8_t LOG_OVERFLOW    = 0x08; // Bộ nhớ từng bị đầy và đã xóa FIFO segment cũ nhất
    constexpr uint8_t TEMP_CALIBRATED = 0x10; // Độ lệch nhiệt độ đã được hiệu chuẩn cá nhân
    constexpr uint8_t DEMO_MODE       = 0x20; // Chế độ demo ALERT (chỉ bản debug): gói live chứa số giả lập, app KHÔNG gửi backend
}

// Mục 3.3: Opcode lệnh điều khiển trên Characteristic `control` (BLE Protocol v2)
enum class BleCtrlOpcode : uint8_t {
    SET_TIME        = 0x01, // [0x01][u32 epochUtc][i16 tzMinutes] (7 bytes)
    SYNC_START      = 0x02, // [0x02] (1 byte)
    SYNC_ACK        = 0x03, // [0x03][u16 segmentId] (3 bytes)
    SYNC_ABORT      = 0x04, // [0x04] (1 byte)
    CLEAR_LOG       = 0x05, // [0x05] (1 byte)
    SET_TEMP_OFFSET = 0x06, // [0x06][i16 offsetX100] (3 bytes; 0..8°C, -32768 = mặc định)
    CALIBRATE_TEMP  = 0x07  // [0x07][i16 referenceX100] (3 bytes; nhiệt kế miệng, chỉ nhận khi Stable)
};

// Mục 3.4: Loại gói tin trên Characteristic `sync`
enum class BleSyncChunkType : uint8_t {
    DATA        = 0,   // Đoạn nội dung file CSV của segment (tối đa MTU - 8 bytes)
    SEGMENT_END = 1,   // Kết thúc segment: u32 totalBytes + u32 crc32
    SYNC_DONE   = 2    // Đã gửi hết toàn bộ các segment chờ đồng bộ
};

constexpr int16_t BLE_TEMP_INVALID_VALUE = -32768; // 0x8000 theo mục 3.1

#pragma pack(push, 1)
// Mục 3.1: Gói `live` — Đúng 16 bytes (Little-Endian)
struct BleLivePacket {
    uint32_t epochUtc;         // Offset 0 : Giây từ 1970-01-01 UTC (0 nếu chưa có giờ chuẩn)
    int16_t  skinTemperatureX100;  // Offset 4 : Nhiệt độ DA thô × 100 (-32768 nếu không đọc được)
    uint16_t heartRate;        // Offset 6 : Nhịp tim (bpm)
    uint8_t  spo2;             // Offset 8 : SpO2 (%)
    uint8_t  confidence;       // Offset 9 : Độ tin cậy nhịp tim (%)
    uint8_t  fingerStatus;     // Offset 10: 0=không có vật, 1=đang tính, 2=có vật, 3=tiếp xúc tốt
    uint8_t  flags;            // Offset 11: BleSampleFlags bitmask
    uint16_t seq;              // Offset 12: Số thứ tự gói tăng dần +1 mỗi gói
    int16_t  bodyTemperatureX100; // Offset 14: Nhiệt độ CƠ THỂ ước tính × 100 (-32768 nếu chưa có). App đọc hai byte này
                                  //            là nhiệt độ cơ thể; điểm NEWS2 chỉ dùng trên thiết bị, không gửi qua đây.
};

// Mục 3.2: Gói `status` — Đúng 19 bytes (Little-Endian)
struct BleStatusPacket {
    uint8_t  protocolVersion;  // Offset 0 : Phiên bản giao thức (hiện là 2 — BLE Protocol v2)
    uint8_t  flags;            // Offset 1 : BleStatusFlags bitmask
    uint8_t  battery;          // Offset 2 : Dung lượng pin (%)
    uint32_t epochUtc;         // Offset 3 : Giờ UTC hiện tại của thiết bị (0 nếu chưa chỉnh)
    int16_t  tzMinutes;        // Offset 7 : Múi giờ đang dùng (phút, Việt Nam = 420)
    uint16_t pendingSegments;  // Offset 9 : Số segment chưa đồng bộ
    uint32_t pendingBytes;     // Offset 11: Tổng số byte chưa đồng bộ
    uint32_t fsFreeBytes;      // Offset 15: Bộ nhớ trống trên LittleFS (bytes)
};

// Mục 3.4: Header 5 bytes của mọi gói `sync`
struct BleSyncHeader {
    uint16_t segmentId;        // Offset 0
    uint16_t chunkIndex;       // Offset 2
    uint8_t  type;             // Offset 4 (0=DATA, 1=SEGMENT_END, 2=SYNC_DONE)
};
#pragma pack(pop)

static_assert(sizeof(BleLivePacket)   == 16, "BleLivePacket must be exactly 16 bytes per BLE_PROTOCOL.md!");
static_assert(sizeof(BleStatusPacket) == 19, "BleStatusPacket must be exactly 19 bytes per BLE_PROTOCOL.md!");
static_assert(sizeof(BleSyncHeader)   == 5,  "BleSyncHeader must be exactly 5 bytes per BLE_PROTOCOL.md!");

// Bản ghi cửa sổ trung bình 10 giây (phục vụ đệm RAM 60s & xuất dòng CSV #v3)
struct CsvRecord {
    uint32_t ts       = 0; // Epoch UTC (giây) ở cuối cửa sổ 10s (hoặc uptime giây nếu TIME_INVALID)
    int16_t  t100     = 0; // Nhiệt độ DA trung bình × 100 (0 nếu TEMP_INVALID)
    int16_t  tb100    = 0; // Nhiệt độ CƠ THỂ ước tính trung bình × 100 (0 nếu chưa có) — cột tb100 của CSV #v3
    uint16_t hr       = 0; // Trung bình nhịp tim hợp lệ (0 nếu BIO_INVALID)
    uint8_t  spo2     = 0; // Trung bình SpO2 hợp lệ (0 nếu SPO2_INVALID)
    uint8_t  conf     = 0; // Trung bình độ tin cậy nhịp tim (0 nếu BIO_INVALID)
    uint8_t  flags      = 0; // BleSampleFlags bitmask
    uint8_t  ewsScore   = 0; // Lưu kèm điểm cảnh báo sớm phục vụ hiển thị lịch sử trên màn hình TFT
    uint8_t  alertLevel = 0; // Lưu kèm AlertLevel cao nhất trong cửa sổ 10s (Red Score / Medium / High)
};

// Cờ nhiệt độ dùng chung giữa gói live và CSV (đồng bộ BodyTemperature.h của StickS3)
inline uint8_t computeTemperatureFlags(bool skinValid, const BodyTempInfo& body) {
    uint8_t flags = 0;
    if (!skinValid)                            flags |= BleSampleFlags::TEMP_INVALID;
    if (!body.stable())                        flags |= BleSampleFlags::TEMP_UNSTABLE;
    if (body.state == BodyTempState::NotWorn)  flags |= BleSampleFlags::LOOSE;
    if (!body.calibrated)                      flags |= BleSampleFlags::TEMP_UNCALIBRATED;
    return flags;
}

// =============================================================================
// PHÂN LOẠI CỬ CHỈ CẢM ỨNG MÀN HÌNH (TOUCH GESTURES)
// =============================================================================
enum class TouchGesture : uint8_t {
    NONE        = 0,
    SWIPE_LEFT  = 1,  // Vuốt từ phải sang trái (Chuyển sang trang kế tiếp)
    SWIPE_RIGHT = 2,  // Vuốt từ trái sang phải (Chuyển về trang trước)
    TAP         = 3,  // Chạm nhẹ vào màn hình
    SWIPE_UP    = 4,  // Vuốt lên (Cuộn xuống xem bản ghi cũ)
    SWIPE_DOWN  = 5   // Vuốt xuống (Cuộn lên xem bản ghi mới)
};

// =============================================================================
// CHẾ ĐỘ MÀN HÌNH HIỂN THỊ (SCREEN NAVIGATION - 4 SCREENS CAROUSEL & MODAL)
// =============================================================================
enum class ScreenMode : uint8_t {
    LIVE_DASHBOARD  = 0,  // Màn hình 1: Dashboard sinh hiệu trực tiếp (3 thẻ + Banner NEWS2)
    TREND_CHART     = 1,  // Màn hình 2: Biểu đồ xu hướng riêng (3 chỉ số, màu sắc & trục Y chuẩn)
    HISTORY_LOG     = 2,  // Màn hình 3: Lịch sử đo số riêng (danh sách bản ghi nhiều dòng + phân trang)
    SYSTEM_OFFLINE  = 3,  // Màn hình 4: Hệ thống & Bộ nhớ Offline (2x2 grid Pin/Flash/BLE/I2C)
    CRITICAL_ALERT  = 4   // Màn hình Cảnh báo nguy kịch (Modal xác nhận tắt còi)
};

// =============================================================================
// THỐNG KÊ TRẠNG THÁI LƯU TRỮ FLASH LITTLEFS & HÀNG ĐỢI ĐỒNG BỘ SEGMENT
// =============================================================================
struct StorageStats {
    size_t   totalBytes        = 0;     // Tổng dung lượng phân vùng LittleFS (Bytes)
    size_t   usedBytes         = 0;     // Dung lượng đã sử dụng (Bytes)
    size_t   freeBytes         = 0;     // Dung lượng còn trống (Bytes)
    float    usagePercent      = 0.0f;  // Tỷ lệ chiếm dụng bộ nhớ (%)
    size_t   totalRecords      = 0;     // Tổng số lượng bản ghi sinh hiệu hiện có
    float    estDaysRemaining  = 0.0f;  // Thời gian lưu trữ còn lại ước tính (Ngày)
    uint16_t fileCount         = 0;     // Số lượng segment file trên Flash
    uint16_t pendingSegments   = 0;     // Số segment chưa đồng bộ (kể cả đệm RAM / segment đang ghi)
    uint32_t pendingBytes      = 0;     // Tổng số byte CSV chưa đồng bộ
};
