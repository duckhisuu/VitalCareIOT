#include "sensor_manager.h"
#include <sys/time.h>
#include <time.h>

SensorManager::SensorManager()
    : _bioHub(BIO_RESET_PIN, BIO_MFIO_PIN),
      _filteredSkinTemp(0.0f),
      _isTempInitialized(false),
      _lastValidHR(0),
      _lastValidSpO2(0),
      _rawSpO2(0),
      _lastValidConf(0),
      _lastValidOpticalTime(0),
      _lastBioHubPollTime(0),
      _rtcReady(false),
      _timeSynced(false),
      _bioHubReady(false),
      _bioHubConnected(false),
      _consecutiveI2CErrors(0),
      _lastReconnectAttemptTime(0) {}

void SensorManager::recoverI2CBus() {
    // Chỉ can thiệp nếu đường bus thực sự bị kẹt kéo mức LOW (Stuck Bus condition)
    pinMode(I2C_SDA_PIN, INPUT_PULLUP);
    pinMode(I2C_SCL_PIN, INPUT_PULLUP);
    delayMicroseconds(5);

    if (digitalRead(I2C_SDA_PIN) == HIGH && digitalRead(I2C_SCL_PIN) == HIGH) {
        // Bus đang ở trạng thái nhàn rỗi (Idle) bình thường, không reset Wire
        return;
    }

    Wire.end();

    pinMode(I2C_SCL_PIN, OUTPUT);
    digitalWrite(I2C_SCL_PIN, HIGH);
    delayMicroseconds(10);

    // Chuẩn phục hồi I2C Bus của NXP: Phát 9 xung Clock SCL để ép Slave nhả đường SDA bị kẹt
    for (int i = 0; i < 9; i++) {
        if (digitalRead(I2C_SDA_PIN) == HIGH) {
            break; // SDA đã được Slave nhả về mức cao
        }
        digitalWrite(I2C_SCL_PIN, LOW);
        delayMicroseconds(5);
        digitalWrite(I2C_SCL_PIN, HIGH);
        delayMicroseconds(5);
    }

    // Tạo điều kiện STOP chuẩn: SDA chuyển từ LOW lên HIGH khi SCL ở HIGH
    pinMode(I2C_SDA_PIN, OUTPUT);
    digitalWrite(I2C_SDA_PIN, LOW);
    delayMicroseconds(5);
    digitalWrite(I2C_SCL_PIN, HIGH);
    delayMicroseconds(5);
    digitalWrite(I2C_SDA_PIN, HIGH);
    delayMicroseconds(10);

    // Khởi tạo lại ngoại vi Wire phần cứng ESP32-S3
    Wire.setPins(I2C_SDA_PIN, I2C_SCL_PIN);
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_FREQUENCY_HZ);
    Wire.setTimeOut(30); // 30ms timeout ngắn, chống treo CPU
}

bool SensorManager::pingI2C(uint8_t addr) {
    Wire.beginTransmission(addr);
    return (Wire.endTransmission() == 0);
}

void SensorManager::reinitBioHub() {
    Serial.println("\n[BIO-HUB] Reset & Re-initialization sequence started...");
    recoverI2CBus();
    delay(50);

    if (!pingI2C(BIO_HUB_I2C_ADDR)) {
        Serial.println("[BIO-HUB] SparkFun SEN-15219 not detected at 0x55 (check pin contact).");
        _bioHubConnected = false;
        return;
    }

    _bioHub.begin(Wire);
    delay(100);

    int configStatus = _bioHub.configBpm(MODE_ONE);
    if (configStatus == 0) {
        _bioHubReady = true;
        _bioHubConnected = true;
        _consecutiveI2CErrors = 0;
        Serial.println("[OK] SEN-15219 Bio Hub successfully re-initialized & configured (MODE_ONE)!");
    } else {
        Serial.printf("[WARN] SEN-15219 configBpm failed with code: %d\n", configStatus);
    }
}

bool SensorManager::tryReconnectBioHub() {
    recoverI2CBus();

    if (!pingI2C(BIO_HUB_I2C_ADDR)) {
        return false;
    }

    Serial.println("\n[I2C] SEN-15219 detected! Initializing Bio Hub (MODE_ONE)...");

    _bioHub.begin(Wire);
    delay(50);

    int configStatus = _bioHub.configBpm(MODE_ONE);
    if (configStatus == 0) {
        _bioHubReady = true;
        _bioHubConnected = true;
        _consecutiveI2CErrors = 0;
        Serial.println("[OK] SEN-15219 Bio Hub successfully reconnected & configured (MODE_ONE)!");
        return true;
    } else {
        Serial.printf("[WARN] SEN-15219 re-init configBpm error: %d\n", configStatus);
        return false;
    }
}

bool SensorManager::begin() {
    // 1. Khởi tạo Bus I2C với cấu hình chân phần cứng chuẩn
    Wire.setPins(I2C_SDA_PIN, I2C_SCL_PIN);
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_FREQUENCY_HZ);
    Wire.setTimeOut(30); // 30ms timeout chống treo bus I2C
    delay(200);

    // 2. Chạy quét chẩn đoán toàn bộ bus I2C
    Serial.println("\n--- [I2C BUS DIAGNOSTIC SCAN] ---");
    uint8_t found = 0;
    for (uint8_t addr = 1; addr < 127; addr++) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            Serial.printf(" -> Found device at 0x%02X", addr);
            if (addr == MAX30205_I2C_ADDR) Serial.print(" [MAX30205 Body Temp]");
            else if (addr == BIO_HUB_I2C_ADDR) Serial.print(" [SparkFun SEN-15219 Bio Hub]");
            else if (addr == 0x68) Serial.print(" [DS3231 RTC]");
            else if (addr == 0x38) Serial.print(" [FT6336 Touch Controller]");
            Serial.println();
            found++;
        }
    }
    if (found == 0) {
        Serial.println(" [!] NO I2C DEVICES FOUND! Check SDA (GPIO 16) / SCL (GPIO 15) wiring!");
    } else {
        Serial.printf("--- Scan Complete: %d device(s) responding ---\n\n", found);
    }

    // 3. Khởi tạo đồng hồ thời gian thực RTC (Hardware DS3231 + ESP32 Internal System Clock)
    DateTime compileTime(F(__DATE__), F(__TIME__));
    struct timeval tvInit = { static_cast<time_t>(compileTime.unixtime()), 0 };
    settimeofday(&tvInit, nullptr); // Thiết lập đồng hồ hệ thống ESP32 ban đầu theo mốc compile time

    _rtcReady = _rtc.begin(&Wire);
    if (!_rtcReady) {
        Serial.println("[TIME] Hardware RTC DS3231 not detected on I2C bus.");
        Serial.printf("[TIME] Running ESP32 High-Precision Internal Clock (Initial base: %04d-%02d-%02d %02d:%02d:%02d)\n",
                      compileTime.year(), compileTime.month(), compileTime.day(),
                      compileTime.hour(), compileTime.minute(), compileTime.second());
    } else {
        Serial.println("[OK] DS3231 RTC initialized.");
        DateTime nowRtc = _rtc.now();
        // Kiểm tra năm hợp lệ (nếu RTC có pin lưu điện và đang chạy chuẩn: năm 2024 - 2035)
        if (nowRtc.year() >= 2024 && nowRtc.year() <= 2035) {
            struct timeval tvRtc = { static_cast<time_t>(nowRtc.unixtime()), 0 };
            settimeofday(&tvRtc, nullptr); // Đồng bộ đồng hồ ESP32 theo RTC phần cứng
            Serial.printf("[RTC] Hardware RTC Valid: %04d-%02d-%02d %02d:%02d:%02d -> ESP32 Clock Synced.\n",
                          nowRtc.year(), nowRtc.month(), nowRtc.day(),
                          nowRtc.hour(), nowRtc.minute(), nowRtc.second());
        } else {
            Serial.println("[RTC] Date uninitialized! Setting RTC date to compile timestamp...");
            _rtc.adjust(compileTime);
        }
    }

    // 4. Cấu hình & kiểm tra chẩn đoán cảm biến thân nhiệt MAX30205
    Wire.beginTransmission(MAX30205_I2C_ADDR);
    Wire.write(0x01); // Thanh ghi Configuration (0x01)
    Wire.write(0x00); // 0x00: Chế độ đo liên tục (Continuous mode), thoát Shutdown
    if (Wire.endTransmission() == 0) {
        float testTemp = readRawMAX30205();
        if (testTemp > -900.0f) {
            Serial.printf("[OK] MAX30205 initialized: Initial skin temp = %.2f °C\n", testTemp);
        } else {
            Serial.println("[WARN] MAX30205 responded ACK but read error.");
        }
    } else {
        Serial.println("[WARN] MAX30205 not responding at 0x48. Check A0/A1/A2 tied to GND & 3.3V power.");
    }

    // 5. Khởi tạo Bio Sensor Hub SEN-15219 (MAX32664A + MAX30101)
    if (pingI2C(BIO_HUB_I2C_ADDR)) {
        _bioHub.begin(Wire);
        delay(100);

        int configStatus = _bioHub.configBpm(MODE_ONE);
        if (configStatus == 0) {
            _bioHubReady = true;
            _bioHubConnected = true;
            _consecutiveI2CErrors = 0;
            Serial.println("[OK] SEN-15219 Bio Hub configured (MODE_ONE - SpO2 & HR).");
        } else {
            Serial.printf("[WARN] SEN-15219 configBpm returned code: %d\n", configStatus);
            _bioHubReady = false;
            _bioHubConnected = false;
        }
    } else {
        Serial.println("[WARN] SEN-15219 not detected at 0x55 (loose pin friction). Background auto-reconnect armed.");
        _bioHubReady = false;
        _bioHubConnected = false;
    }

    // 6. Khởi tạo bộ đo điện áp pin và quản lý nguồn qua ADC ESP32-S3
    if (_batteryManager.begin()) {
        Serial.printf("[OK] BatteryManager: ADC initialized on GPIO %d (Vbat = %.2fV, %d%%, CHG: %s)\n",
                      BATTERY_ADC_PIN, _batteryManager.getVoltage(), _batteryManager.getPercentage(),
                      _batteryManager.isCharging() ? "YES" : "NO");
    }

    return (_rtcReady || _bioHubReady);
}

void SensorManager::update() {
    unsigned long now = millis();

    // Luôn cập nhật trạng thái nguồn và pin LiPo độc lập với bus I2C
    _batteryManager.update();

    // 1. Xử lý tự động kết nối lại khi tiếp xúc phần cứng được phục hồi
    if (!_bioHubConnected) {
        if (now - _lastReconnectAttemptTime >= 2000) {
            _lastReconnectAttemptTime = now;
            tryReconnectBioHub();
        }
        return; // Không gọi readBpm() khi mất kết nối để tránh spam I2C Error -1
    }

    // 2. Giới hạn tần số đọc Bio Hub đúng chuẩn 250ms (~4Hz)
    if (now - _lastBioHubPollTime < BIO_POLL_INTERVAL_MS) return;
    _lastBioHubPollTime = now;

    // 3. Kiểm tra đường truyền I2C trước khi đọc
    if (!pingI2C(BIO_HUB_I2C_ADDR)) {
        _consecutiveI2CErrors++;
        if (_consecutiveI2CErrors >= 3) {
            _bioHubConnected = false;
            _lastReconnectAttemptTime = now;
            Serial.println("\n[WARN] SEN-15219 pin lost contact (un-soldered header tilted). Isolating I2C bus...");
            recoverI2CBus();
        }
        return;
    }

    _consecutiveI2CErrors = 0;
    _body = _bioHub.readBpm();

    // 4. Nhận diện trạng thái tiếp xúc và tín hiệu quang học:
    // status:
    //   1: Not Ready / Finger Detected
    //   2: Object Detected (tiếp xúc nhẹ)
    //   3: Finger Detected (chuẩn Maxim Fast)
    bool fingerPresent = (_body.status == 1 || _body.status == 2 || _body.status == 3);
    bool validHR = (_body.heartRate >= BIO_MIN_VALID_HR && _body.heartRate <= 220);
    bool validSpO2 = (_body.oxygen >= BIO_MIN_VALID_SPO2 && _body.oxygen <= BIO_MAX_VALID_SPO2);

    // Khi ngón tay tiếp xúc hoặc có sóng xung mạch đập
    if (fingerPresent || validHR || validSpO2) {
        _lastValidOpticalTime = now; // Giữ liên tục bộ đếm thời gian, ngăn timeout rớt nhịp

        if (validHR) {
            _lastValidHR = _body.heartRate;
            if (_body.confidence > 0) {
                _lastValidConf = _body.confidence;
            }
        }

        // Cơ chế chốt giữ mẫu và hiệu chuẩn bù quang học (SpO2 Calibration & Lock-in):
        if (validSpO2) {
            _rawSpO2 = _body.oxygen;
            int calibrated = _body.oxygen + SPO2_CALIBRATION_OFFSET;
            _lastValidSpO2 = constrain(calibrated, 70, 99);
        }
    }
}

float SensorManager::readRawMAX30205() {
    Wire.beginTransmission(MAX30205_I2C_ADDR);
    Wire.write(MAX30205_TEMP_REG);
    if (Wire.endTransmission() != 0) {
        return -999.0f; // Lỗi truyền thông I2C (trả về -999, KHÔNG reset bus để tránh phá vỡ liên lạc quang học)
    }

    if (Wire.requestFrom(static_cast<uint8_t>(MAX30205_I2C_ADDR), static_cast<uint8_t>(2)) == 2) {
        uint8_t msb = Wire.read();
        uint8_t lsb = Wire.read();
        int16_t raw = static_cast<int16_t>((msb << 8) | lsb);
        return static_cast<float>(raw) * 0.00390625f; // Độ phân giải 0.00390625°C/LSB
    }

    return -999.0f;
}

float SensorManager::applyTempEMA(float rawTemp) {
    if (!_isTempInitialized) {
        _filteredSkinTemp = rawTemp;
        _isTempInitialized = true;
    } else {
        _filteredSkinTemp = (TEMP_EMA_ALPHA * rawTemp) + ((1.0f - TEMP_EMA_ALPHA) * _filteredSkinTemp);
    }
    return _filteredSkinTemp;
}

DateTime SensorManager::getCurrentTime() {
    time_t nowSec = time(nullptr);
    return DateTime(static_cast<uint32_t>(nowSec));
}

void SensorManager::setTime(uint32_t unixTime) {
    if (unixTime < 1700000000 || unixTime > 2100000000) {
        Serial.printf("[TIME] Discarding invalid Unix timestamp: %u\n", unixTime);
        return;
    }

    // 1. Cập nhật ngay lập tức đồng hồ hệ thống nội bộ của ESP32 (Microsecond precision)
    struct timeval tv = { static_cast<time_t>(unixTime), 0 };
    settimeofday(&tv, nullptr);
    _timeSynced = true;

    // 2. Nếu có chip RTC phần cứng (DS3231/DS1307), đồng bộ luôn vào phần cứng
    if (_rtcReady) {
        _rtc.adjust(DateTime(unixTime));
    }

    DateTime synced(unixTime);
    Serial.println("\n========================================================");
    Serial.printf("[TIME SYNC SUCCESS] >> %04d-%02d-%02d %02d:%02d:%02d (Unix: %u)\n",
                  synced.year(), synced.month(), synced.day(),
                  synced.hour(), synced.minute(), synced.second(),
                  unixTime);
    Serial.println("========================================================\n");
}

SensorData SensorManager::getLatestData() {
    SensorData data;
    data.timestamp = getCurrentTime().unixtime();

    // 1. Thu thập và làm mịn thân nhiệt da từ MAX30205
    float rawTemp = readRawMAX30205();
    data.rawSkinTemp = rawTemp;
    data.tempValid = (rawTemp > -900.0f);

    if (data.tempValid) {
        float smoothedSkin = applyTempEMA(rawTemp);
        data.coreTemp = smoothedSkin + TEMP_OFFSET_C;
    } else {
        data.coreTemp = 0.0f;
    }

    // 2. Xử lý timeout quang học Sample & Hold (Persistence hold chống rớt nhịp)
    if (_lastValidOpticalTime > 0 && (millis() - _lastValidOpticalTime < OPTICAL_TIMEOUT_MS)) {
        data.heartRate = _lastValidHR;
        data.spO2 = _lastValidSpO2;
        data.rawSpO2 = _rawSpO2;
        data.confidence = _lastValidConf;
        data.fingerDetected = true;
    } else {
        // Mất tiếp xúc quang học quá timeout (đã rời ngón tay) -> Reset chỉ số hiển thị
        _lastValidHR = 0;
        _lastValidSpO2 = 0;
        _rawSpO2 = 0;
        _lastValidConf = 0;
        data.heartRate = 0;
        data.spO2 = 0;
        data.rawSpO2 = 0;
        data.confidence = 0;
        // Kiểm tra xem có tiếp xúc nhiệt không
        data.fingerDetected = (data.rawSkinTemp >= SKIN_DETECT_THRESHOLD_C);
    }

    // 3. Đọc dữ liệu trạng thái nguồn & pin LiPo mới nhất
    data.battery = _batteryManager.getInfo();

    return data;
}

VitalPacket SensorManager::createPacket(const SensorData& data, uint8_t ewsScore, AlertLevel level, bool isRealtime, bool isPeriodic) {
    VitalPacket pkt;
    pkt.timestamp = data.timestamp;
    pkt.heartRate = static_cast<uint8_t>(constrain(data.heartRate, 0, 255));
    pkt.spO2 = static_cast<uint8_t>(constrain(data.spO2, 0, 100));
    pkt.tempCenti = static_cast<int16_t>(data.coreTemp * 100.0f);
    pkt.ewsScore = ewsScore;

    uint8_t flags = 0;
    if (data.fingerDetected)     flags |= 0x01;
    if (data.tempValid)          flags |= 0x02;
    flags |= ((static_cast<uint8_t>(level) & 0x03) << 2);
    if (data.battery.isLow)      flags |= (1 << 4); // bit 4: Cảnh báo pin yếu
    if (data.battery.isCharging) flags |= (1 << 5); // bit 5: Đang cắm sạc
    if (isRealtime)              flags |= (1 << 6); // bit 6: Gửi real-time khi bất thường
    if (isPeriodic)              flags |= (1 << 7); // bit 7: Gửi định kỳ 5 phút
    pkt.statusFlags = flags;

    return pkt;
}

