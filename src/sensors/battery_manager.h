#pragma once
#include <Arduino.h>
#include "config.h"
#include "types.h"

/**
 * @brief Bộ đo lường nhiên liệu pin thông minh (Smart LiPo Fuel-Gauge Manager)
 * Tương thích phần cứng ES3C28P (ADC GPIO9, cầu phân áp 1:2 R14/R15, IC sạc tuyến tính TP4054):
 * - Lọc nhiễu ADC trung vị cắt ngọn 16 mẫu (16x Trimmed Mean) + Bộ lọc EMA kép (Fast/Slow).
 * - Bù điện áp dâng trên nội trở khi cắm sạc (Overpotential Compensation) & mô phỏng pha CV Taper,
 *   triệt tiêu hoàn toàn lỗi nhảy vọt 83% -> 100% trong 3 giây và tụt ngược về 83% khi rút sạc.
 * - Khóa đơn điệu 1 chiều (Strict Monotonic Ratchet) + Giới hạn tốc độ biến thiên (Slew-Rate Limiter),
 *   triệt tiêu hoàn toàn lỗi tự nhảy tăng % (vd: 19% -> 21%) khi không cắm sạc.
 * - Lưu vết trạng thái qua RTC_NOINIT_ATTR giúp giữ ổn định % pin qua Deep Sleep và Reset.
 */
class BatteryManager {
public:
    BatteryManager();

    /**
     * @brief Khởi tạo phần cứng ADC ESP32-S3, khôi phục bộ nhớ RTC và lấy mẫu chuẩn ban đầu
     */
    bool begin();

    /**
     * @brief Cập nhật điện áp pin, nhận diện cắm/rút sạc và tính toán % pin ổn định (1Hz)
     */
    void update();

    /**
     * @brief Báo cho bộ đo pin biết trạng thái bật/tắt đèn nền màn hình để bù sụt áp tải động
     */
    void setScreenAwake(bool awake);

    /**
     * @brief Lấy thông tin pin mới nhất (Snapshot)
     */
    BatteryInfo getInfo() const;

    float   getVoltage() const    { return _info.voltage; }
    uint8_t getPercentage() const { return _info.percentage; }
    bool    isCharging() const    { return _info.isCharging; }
    bool    isLow() const         { return _info.isLow; }

private:
    static constexpr size_t HISTORY_LEN = 6;

    BatteryInfo _info;
    float       _fastVolts;
    float       _slowVolts;
    float       _voltHistory[HISTORY_LEN];
    uint8_t     _historyIdx;
    bool        _historyFilled;

    float       _minDischargingVolts;
    float       _peakChargingVolts;
    float       _preChargeVolts;
    float       _chgVoltageOffset;

    uint8_t     _displayedPct;
    bool        _isInitialized;
    bool        _screenAwake;

    uint32_t    _lastSampleTime;
    uint32_t    _lastPctStepTime;
    uint32_t    _chargingStartTime;
    uint32_t    _lastLoadTransitionTime;

    float   readTrimmedBatteryVolts();
    void    updateChargingState(uint32_t now);
    uint8_t calculatePercentage(float ocvVoltage) const;
    void    savePersistentState();
};
