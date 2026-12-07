#pragma once
#include <Arduino.h>
#include "config.h"
#include "types.h"

/**
 * @brief Bộ ước tính nhiệt độ cơ thể từ nhiệt độ da thô MAX30205
 * Tham chiếu trực tiếp thuật toán BodyTemperatureEstimator của VitalCare StickS3:
 * - Nhiệt độ da gốc giữ nguyên KHÔNG lọc EMA (raw / 256.0f).
 * - Lấy mẫu mỗi 10 s vào cửa sổ 3 phút (tối đa 32 mẫu).
 * - Da < 30.0°C -> NotWorn (xóa cửa sổ, bật cờ LOOSE).
 * - < 1 phút -> Measuring (chưa có bodyC, bật cờ TEMP_UNSTABLE).
 * - >= 3 phút & |slope hồi quy tuyến tính| <= 0.05 °C/phút -> Stable (body = avg_1p + offset).
 * - Còn lại -> Stabilizing: dự đoán làm ấm hàm mũ (avg_1p + clamp(6 * slope_1p, 0, 2.5) + offset, cờ TEMP_UNSTABLE).
 * - Độ lệch hiệu chuẩn (offset) lưu bền vững trong ESP32 NVS ("vital_cfg").
 */
class BodyTempEstimator {
public:
    void begin(uint32_t nowMs);
    void update(uint32_t nowMs, bool skinValid, float rawSkinC);

    const BodyTempInfo& current() const { return _current; }

    // Hiệu chuẩn theo nhiệt kế miệng (chỉ thành công khi đã cân bằng Stable và offset trong [0..8°C])
    bool calibrate(float referenceC);
    bool setOffset(float offsetC);
    void resetOffset();

private:
    struct Sample {
        uint32_t ms;
        float    skinC;
    };

    static constexpr size_t MAX_SAMPLES = 32;

    void  addSample(uint32_t nowMs, float skinC);
    void  evaluate();
    float slopeFrom(size_t first) const;
    void  resetWindow();
    void  persistOffsetToNvs(int16_t offsetX100);
    void  clearOffsetInNvs();

    BodyTempInfo _current;
    Sample       _samples[MAX_SAMPLES]{};
    size_t       _sampleCount  = 0;
    uint32_t     _lastSampleMs = 0;
    bool         _sampledOnce  = false;
    float        _skinAverageC = 0.0f;
    float        _skinEstimateC = 0.0f;
    bool         _hasEstimate  = false;
};
