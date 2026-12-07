#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <RTClib.h>
#include <SparkFun_Bio_Sensor_Hub_Library.h>
#include "config.h"
#include "types.h"
#include "battery_manager.h"
#include "algorithms/body_temp_estimator.h"

/**
 * @brief Lớp quản trị toàn bộ cảm biến trên bus I2C và ADC nguồn pin (DỮ LIỆU THÔ — ĐỒNG BỘ STICKS3)
 * - SparkFun SEN-15219 (MAX32664 + MAX30101): MODE_ONE mặc định của thư viện, GIỮ NGUYÊN số thô
 *   (không nhân hệ số, không bù SpO2, không lọc EMA/trung vị, không rValue fallback, không giữ mẫu giả).
 * - MAX30205: đọc thô raw / 256.0f (KHÔNG lọc EMA), ước tính nhiệt độ cơ thể qua BodyTempEstimator
 *   (lưu song song da thô + cơ thể ước tính, hỗ trợ hiệu chuẩn NVS qua BLE 0x06/0x07).
 * - RTC DS3231 (lưu thuần UTC + múi giờ NVS) & BatteryManager (ADC GPIO 9).
 * - Giữ nguyên NXP 9-clock I2C recovery & Hot-Plug tự kết nối lại không cần chân RST/MFIO rời.
 */
class SensorManager {
public:
    SensorManager();

    bool begin();
    void update();
    SensorData getLatestData();

    DateTime getCurrentTime();
    void setTimeUtc(uint32_t epochUtc, int16_t tzMinutes = DEFAULT_TZ_MINUTES);
    void setTime(uint32_t localUnixTime);

    // Hiệu chuẩn nhiệt độ cơ thể (BLE 0x06 SET_TEMP_OFFSET, 0x07 CALIBRATE_TEMP)
    bool calibrateBodyTemp(float referenceC)  { return _tempEstimator.calibrate(referenceC); }
    bool setBodyTempOffset(float offsetC)     { return _tempEstimator.setOffset(offsetC); }
    void resetBodyTempOffset()                { _tempEstimator.resetOffset(); }
    bool isTempCalibrated() const             { return _tempEstimator.current().calibrated; }
    const BodyTempInfo& getBodyTemp() const   { return _tempEstimator.current(); }

    // Getter phục vụ BLE live (16B), status (19B) và CSV #v3
    bool     isTimeValid() const        { return _timeSynced; }
    bool     isSensorsReady() const     { return _bioHubConnected; }
    bool     isMax30205Ready() const    { return _max30205Ready; }
    int16_t  getTzMinutes() const       { return _tzMinutes; }
    uint32_t getEpochUtc() const;
    uint32_t getRecordTimestamp() const;
    uint8_t  getFingerStatus(const SensorData& d) const;
    const bioData& getLastBioData() const   { return _body; }
    uint8_t        getLastFifoCount() const { return _lastFifoCount; }

    BatteryInfo getBatteryInfo() const { return _batteryManager.getInfo(); }
    void setScreenAwake(bool awake)    { _batteryManager.setScreenAwake(awake); }

    VitalPacket createPacket(const SensorData& data, uint8_t ewsScore, AlertLevel level,
                             bool isRealtime = false, bool isPeriodic = false);

    void reinitBioHub();

private:
    bool readRawMAX30205(float& outTempC);
    bool pingI2C(uint8_t addr);
    void recoverI2CBus();
    bool configureBioHub(bool allowFastResume);
    bool tryReconnectBioHub();

    BatteryManager          _batteryManager;
    BodyTempEstimator       _tempEstimator;
    RTC_DS3231              _rtc;
    SparkFun_Bio_Sensor_Hub _bioHub;
    bioData                 _body;
    bool                    _hasBioSample;

    uint32_t _lastBioHubPollTime;
    uint8_t  _lastFifoCount;

    // Trạng thái phần cứng & tự phục hồi bus I2C (Hot-plug)
    bool     _rtcReady;
    bool     _timeSynced;
    int16_t  _tzMinutes;
    bool     _bioHubReady;
    bool     _bioHubConnected;
    bool     _bioHubModeConfigured;
    uint8_t  _consecutiveI2CErrors;
    uint32_t _lastReconnectAttemptTime;

    uint8_t  _max30205Addr;
    bool     _max30205Ready;
    uint8_t  _max30205FailCount;
    uint32_t _lastTempProbeMs;
    uint32_t _lastTempReadMs;
    bool     _cachedSkinValid;
    float    _cachedRawTemp;
};
