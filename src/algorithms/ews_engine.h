#pragma once
#include "types.h"
#include "config.h"

/**
 * @brief Điểm cảnh báo sớm dựa trên NEWS2 (3/6 chỉ số, tối đa 9 điểm — Royal College of Physicians, 2017)
 * Chỉ số: Nhịp tim (HR), SpO2 (Scale 1), Nhiệt độ cơ thể ước tính (chỉ chấm khi đã cân bằng Stable).
 * Lưu ý: KHÔNG gọi là điểm NEWS2 đầy đủ vì thiếu nhịp thở, huyết áp, ý thức và thở oxy.
 */
class EWSEngine {
public:
    /**
     * @brief Đánh giá tức thời 3 chỉ số (dùng cho lịch sử CSV hoặc kiểm thử)
     */
    static EWSResult evaluate(int hr, int spo2, float bodyTemp, bool fingerDetected = true,
                              bool tempCalibrated = true);

    /**
     * @brief Đánh giá tức thời từ SensorData thô (chỉ chấm nhiệt độ khi bodyTemp.stable())
     */
    static EWSResult evaluate(const SensorData& data);

    static int calculateHRScore(int hr);
    static int calculateSpO2Score(int spo2);
    static int calculateTempScore(float bodyTemp);
};

/**
 * @brief Bộ lọc thời gian cảnh báo (tham chiếu AlertService của VitalCare StickS3)
 * - CRITICAL phải giữ liên tục 8 s mới hú còi (cực trị SpO2 <= 85, HR < 35, HR > 160 báo ngay)
 * - CRITICAL chỉ do nhiệt độ chưa hiệu chuẩn: chờ 5 phút (300 s)
 * - Chỉ thoát CRITICAL sau 15 s có lại chỉ số hợp lệ bình thường (tháo tay KHÔNG tự tắt báo động)
 * - Chạm màn hình im còi 120 s; kêu lại ngay nếu tổng điểm tăng hoặc hết 120 s mà vẫn CRITICAL
 */
class AlertFilter {
public:
    EWSResult update(uint32_t nowMs, const SensorData& data);
    bool      acknowledge(uint32_t nowMs);
    void      reset() { *this = AlertFilter{}; }
    bool      isCritical() const { return _activeCritical; }
    bool      isSoundOn() const  { return _lastResult.soundOn; }
    bool      isSilenced() const { return _silenced; }

private:
    bool      alarmVitalsMissing(const SensorData& data) const;

    bool      _activeCritical  = false;
    bool      _pending         = false;
    uint32_t  _pendingSinceMs  = 0;
    bool      _clearing        = false;
    uint32_t  _clearingSinceMs = 0;
    bool      _silenced        = false;
    uint32_t  _silencedAtMs    = 0;
    int       _scoreAtSilence  = 0;
    EWSResult _alarmSnapshot{};
    EWSResult _lastResult{};
};
