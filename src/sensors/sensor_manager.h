#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <RTClib.h>
#include <SparkFun_Bio_Sensor_Hub_Library.h>
#include "config.h"
#include "types.h"
#include "battery_manager.h"

/**
 * @brief Lớp quản trị toàn bộ cảm biến trên bus I2C và ADC nguồn pin
 * Tích hợp MAX30205 (nhiệt độ y tế với lọc EMA),
 * SparkFun SEN-15219 (MAX32664A + MAX30101 với Sample & Hold),
 * RTC DS3231, và BatteryManager đo pin LiPo qua ADC ESP32-S3.
 */
class SensorManager {
public:
    SensorManager();

    /**
     * @brief Khởi tạo phần cứng I2C Bus và toàn bộ cảm biến ngoại vi
     * @return true nếu các cảm biến cốt lõi sẵn sàng hoạt động
     */
    bool begin();

    /**
     * @brief Polling dữ liệu quang học từ Bio Hub SEN-15219 và cập nhật điện áp pin
     * Cần được gọi thường xuyên trong vòng lặp loop() (~50Hz) để tránh tràn FIFO phần cứng
     */
    void update();

    /**
     * @brief Lấy ảnh chụp dữ liệu sinh tồn mới nhất (Snapshot)
     * Đọc MAX30205, tính EMA, áp dụng timeout Sample & Hold cho dữ liệu quang học, đọc pin
     */
    SensorData getLatestData();

    /**
     * @brief Lấy thời gian địa phương (UTC + tzMinutes) để hiển thị lên màn hình đồng hồ
     */
    DateTime getCurrentTime();

    /**
     * @brief Đồng bộ thời gian chuẩn UTC + múi giờ theo lệnh SET_TIME (0x01) của BLE_PROTOCOL.md
     */
    void setTimeUtc(uint32_t epochUtc, int16_t tzMinutes = DEFAULT_TZ_MINUTES);

    /**
     * @brief Đồng bộ theo giờ địa phương (phục vụ lệnh Serial debug)
     */
    void setTime(uint32_t localUnixTime);

    /**
     * @brief Các getter phục vụ gói live (16B), status (19B) và bản ghi CSV #v2
     */
    bool     isTimeValid() const        { return _timeSynced; }
    bool     isSensorsReady() const     { return _bioHubConnected || _max30205Ready; }
    int16_t  getTzMinutes() const       { return _tzMinutes; }
    uint32_t getEpochUtc() const;
    uint32_t getRecordTimestamp() const;
    uint8_t  getFingerStatus(const SensorData& d) const;
    const bioData& getLastBioData() const { return _body; }
    uint8_t        getLastFifoCount() const { return _lastFifoCount; }

    /**
     * @brief Lấy thông tin pin LiPo và trạng thái sạc
     */
    BatteryInfo getBatteryInfo() const { return _batteryManager.getInfo(); }

    /**
     * @brief Đồng bộ trạng thái bật/tắt màn hình cho bộ đo lường pin (bù sụt áp tải động)
     */
    void setScreenAwake(bool awake) { _batteryManager.setScreenAwake(awake); }

    /**
     * @brief Đóng gói dữ liệu thành gói tin 10 bytes chuẩn nhị phân
     * @param isRealtime Cờ báo gói tin được gửi Real-time (1Hz) do phát hiện bất thường lâm sàng
     * @param isPeriodic Cờ báo gói tin được gửi định kỳ (5 phút) ở trạng thái bình thường
     */
    VitalPacket createPacket(const SensorData& data, uint8_t ewsScore, AlertLevel level, bool isRealtime = false, bool isPeriodic = false);

    /**
     * @brief Cứu hộ / Khởi tạo lại chip cảm biến quang học Bio Hub
     */
    void reinitBioHub();

private:
    float readRawMAX30205();
    float applyTempEMA(float rawTemp);

    BatteryManager _batteryManager;
    RTC_DS3231 _rtc;
    SparkFun_Bio_Sensor_Hub _bioHub;
    bioData _body;

    // Trạng thái bộ lọc EMA thân nhiệt
    float _filteredSkinTemp;
    bool  _isTempInitialized;

    // Trạng thái thuật toán quang học Sample & Hold
    int      _lastValidHR;
    float    _filteredHR;
    int      _lastValidSpO2;
    int      _rawSpO2;
    int      _lastValidConf;
    uint32_t _lastValidOpticalTime;
    uint32_t _lastValidSpO2Time;
    uint32_t _lastBioHubPollTime;
    uint8_t  _noContactCount;
    uint8_t  _lastFifoCount;
    uint32_t _contactStartMs;
    int      _spo2MedianBuf[3];
    uint8_t  _spo2MedianCount;
    uint8_t  _spo2MedianIdx;
    uint8_t  _lowSpo2Streak;
    bool     _tempContactActive;

    // Trạng thái kết nối phần cứng & tự phục hồi bus I2C (Hot-plug & Bus Guard)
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
    float    _cachedRawTemp;

    bool pingI2C(uint8_t addr);
    void recoverI2CBus();
    bool configureBioHubWrist(bool allowFastResume);
    bool tryReconnectBioHub();
};
