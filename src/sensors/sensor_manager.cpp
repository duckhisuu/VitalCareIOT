#include "sensor_manager.h"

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

    // 3. Khởi tạo đồng hồ thời gian thực RTC DS3231
    _rtcReady = _rtc.begin(&Wire);
    if (!_rtcReady) {
        Serial.println("[WARN] DS3231 RTC not found or uninitialized on I2C bus.");
    } else {
        Serial.println("[OK] DS3231 RTC initialized.");
    }

    // 4. Khởi tạo Bio Sensor Hub SEN-15219 (MAX32664A + MAX30101)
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

    return (_rtcReady || _bioHubReady);
}

void SensorManager::update() {
    unsigned long now = millis();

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
    if (_rtcReady) {
        DateTime now = _rtc.now();
        // Kiểm tra tính hợp lệ thực tế của dữ liệu RTC (tránh giá trị rác khi bus I2C lỗi)
        if (now.hour() <= 23 && now.minute() <= 59 && now.second() <= 59 && now.year() >= 2024 && now.year() <= 2099) {
            return now;
        }
    }
    // Nếu RTC chưa sẵn sàng hoặc dữ liệu I2C bị lỗi, dùng thời gian giả lập từ millis()
    uint32_t totalSec = millis() / 1000;
    uint32_t sec = totalSec % 60;
    uint32_t min = (totalSec / 60) % 60;
    uint32_t hr = (totalSec / 3600) % 24;
    return DateTime(2026, 10, 5, hr, min, sec);
}

void SensorManager::setTime(uint32_t unixTime) {
    if (_rtcReady) {
        _rtc.adjust(DateTime(unixTime));
        Serial.printf("[RTC] Clock successfully synchronized via BLE: Unix %u\n", unixTime);
    }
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

    return data;
}

VitalPacket SensorManager::createPacket(const SensorData& data, uint8_t ewsScore, AlertLevel level) {
    VitalPacket pkt;
    pkt.timestamp = data.timestamp;
    pkt.heartRate = static_cast<uint8_t>(constrain(data.heartRate, 0, 255));
    pkt.spO2 = static_cast<uint8_t>(constrain(data.spO2, 0, 100));
    pkt.tempCenti = static_cast<int16_t>(data.coreTemp * 100.0f);
    pkt.ewsScore = ewsScore;

    uint8_t flags = 0;
    if (data.fingerDetected) flags |= 0x01;
    if (data.tempValid)      flags |= 0x02;
    flags |= ((static_cast<uint8_t>(level) & 0x03) << 2);
    pkt.statusFlags = flags;

    return pkt;
}
