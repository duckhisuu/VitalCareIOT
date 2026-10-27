#pragma once
#include <Arduino.h>
#include "config.h"
#include "types.h"

/**
 * @brief Lớp quản trị đo điện áp pin, ước tính % dung lượng và trạng thái sạc
 * Tương thích trực tiếp với bo mạch ES3C28P (chân ADC GPIO9, mạch phân áp 1:2 R14/R15, chip sạc TP4054).
 */
class BatteryManager {
public:
    BatteryManager();

    /**
     * @brief Khởi tạo phần cứng ADC ESP32-S3 và lấy mẫu ban đầu
     */
    bool begin();

    /**
     * @brief Cập nhật điện áp pin, bộ lọc EMA và trạng thái sạc
     * Được gọi định kỳ (khuyến nghị 1Hz)
     */
    void update();

    /**
     * @brief Lấy thông tin pin mới nhất (Snapshot)
     */
    BatteryInfo getInfo() const;

    float   getVoltage() const    { return _info.voltage; }
    uint8_t getPercentage() const { return _info.percentage; }
    bool    isCharging() const    { return _info.isCharging; }
    bool    isLow() const         { return _info.isLow; }

private:
    BatteryInfo _info;
    float       _filteredMilliVolts;
    bool        _isInitialized;
    uint32_t    _lastSampleTime;

    float   readPinMilliVolts();
    uint8_t calculatePercentage(float voltage) const;
};
