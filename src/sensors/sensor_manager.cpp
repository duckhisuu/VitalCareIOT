#include "sensor_manager.h"
#include <Preferences.h>
#include <driver/gpio.h>
#include <esp32-hal-i2c.h>
#include <sys/time.h>
#include <time.h>

SensorManager::SensorManager()
    : _bioHub(BIO_RESET_PIN, BIO_MFIO_PIN),
      _body{},
      _hasBioSample(false),
      _lastBioHubPollTime(0),
      _lastFifoCount(0),
      _rtcReady(false),
      _timeSynced(false),
      _tzMinutes(DEFAULT_TZ_MINUTES),
      _bioHubReady(false),
      _bioHubConnected(false),
      _bioHubModeConfigured(false),
      _consecutiveI2CErrors(0),
      _lastReconnectAttemptTime(0),
      _max30205Addr(MAX30205_I2C_ADDR),
      _max30205Ready(false),
      _max30205FailCount(0),
      _lastTempProbeMs(0),
      _lastTempReadMs(0),
      _cachedSkinValid(false),
      _cachedRawTemp(0.0f) {}

void SensorManager::recoverI2CBus() {
    // Phát 9 xung clock SCL theo chuẩn NXP UM10204 để giải phóng slave giữ SDA thấp
    if (i2cIsInit(0)) {
        Wire.end();
    }

    pinMode(I2C_SDA_PIN, INPUT_PULLUP);
    pinMode(I2C_SCL_PIN, OUTPUT);
    digitalWrite(I2C_SCL_PIN, HIGH);
    delayMicroseconds(10);

    for (uint8_t i = 0; i < 9; i++) {
        digitalWrite(I2C_SCL_PIN, LOW);
        delayMicroseconds(5);
        digitalWrite(I2C_SCL_PIN, HIGH);
        delayMicroseconds(5);
    }

    // Điều kiện STOP chuẩn: SDA LOW -> HIGH khi SCL HIGH
    pinMode(I2C_SDA_PIN, OUTPUT);
    digitalWrite(I2C_SDA_PIN, LOW);
    delayMicroseconds(5);
    digitalWrite(I2C_SCL_PIN, HIGH);
    delayMicroseconds(5);
    digitalWrite(I2C_SDA_PIN, HIGH);
    delayMicroseconds(10);

    Wire.setPins(I2C_SDA_PIN, I2C_SCL_PIN);
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_FREQUENCY_HZ);
    Wire.setTimeOut(20);
}

bool SensorManager::pingI2C(uint8_t addr) {
    Wire.beginTransmission(addr);
    return (Wire.endTransmission() == 0);
}

static uint8_t retryOnBusy(uint8_t (*fn)(SparkFun_Bio_Sensor_Hub&), SparkFun_Bio_Sensor_Hub& hub,
                           uint8_t maxAttempts = 4, uint16_t retryDelayMs = 80) {
    uint8_t st = 0xFF;
    for (uint8_t i = 0; i < maxAttempts; i++) {
        st = fn(hub);
        if (st == 0 || (st != 0xFE && st != 0x05)) {
            return st;
        }
        delay(retryDelayMs);
    }
    return st;
}

static void disableBioHubPipeline(SparkFun_Bio_Sensor_Hub& hub, uint16_t settleMs) {
    hub.maximFastAlgoControl(DISABLE);
    hub.max30101Control(DISABLE);
    hub.agcAlgoControl(DISABLE);
    delay(settleMs);
}

static uint8_t enableModeOneDirect(SparkFun_Bio_Sensor_Hub& hub) {
    uint8_t st = hub.setOutputMode(ALGO_DATA);
    if (st == 0) st = hub.setFifoThreshold(0x01);
    if (st == 0) st = retryOnBusy([](SparkFun_Bio_Sensor_Hub& h) { return h.agcAlgoControl(ENABLE); }, hub);
    if (st == 0) st = retryOnBusy([](SparkFun_Bio_Sensor_Hub& h) { return h.max30101Control(ENABLE); }, hub);
    if (st == 0) st = retryOnBusy([](SparkFun_Bio_Sensor_Hub& h) { return h.maximFastAlgoControl(MODE_ONE); }, hub);
    return st;
}

static void drainBioHubFifo(SparkFun_Bio_Sensor_Hub& hub, uint8_t maxReads = 32) {
    for (uint8_t i = 0; i < maxReads; i++) {
        uint8_t avail = hub.numSamplesOutFifo();
        if (avail == 0 || avail >= 0xF0) {
            break;
        }
        hub.readBpm();
    }
}

static int configureBpmModeOneWithRetry(SparkFun_Bio_Sensor_Hub& hub) {
    disableBioHubPipeline(hub, 100);
    // Dùng đúng MODE_ONE & cấu hình AGC/LED mặc định của thư viện SparkFun (giống StickS3)
    int status = hub.configBpm(MODE_ONE);
    for (uint8_t attempt = 0; attempt < 3 && (status == 0xFE || status == 0x05); attempt++) {
        delay(100);
        status = hub.configBpm(MODE_ONE);
    }
    return status;
}

bool SensorManager::configureBioHub(bool allowFastResume) {
    _bioHub.begin(Wire);

    // 1. Nối lại nhanh khi chỉ gặp nhiễu I2C thoáng qua hoặc cắm nóng sau khi đã init MODE_ONE
    if (allowFastResume && _bioHubModeConfigured) {
        if (_bioHub.readMAX30101State() == 1) {
            drainBioHubFifo(_bioHub, 16);
            _bioHubReady = true;
            _bioHubConnected = true;
            _consecutiveI2CErrors = 0;
            return true;
        }

        disableBioHubPipeline(_bioHub, 100);
        if (enableModeOneDirect(_bioHub) == 0) {
            drainBioHubFifo(_bioHub, 16);
            _bioHubReady = true;
            _bioHubConnected = true;
            _consecutiveI2CErrors = 0;
            if (Serial) {
                Serial.println("[OK] SEN-15219 Bio Hub fast-reconnected (MODE_ONE, default raw settings).");
            }
            return true;
        }
        return false;
    }

    // 2. Khởi tạo lần đầu hoặc phục hồi sau Warm-Reset (không cần chân RST/MFIO rời)
    int configStatus = configureBpmModeOneWithRetry(_bioHub);

    if (configStatus != 0) {
        _bioHub.setOperatingMode(SFE_BIO_RESET);
        delay(1100);
        configStatus = configureBpmModeOneWithRetry(_bioHub);
    }

    if (configStatus != 0) {
        _bioHub.setOperatingMode(EXIT_BOOTLOADER);
        delay(150);
        configStatus = configureBpmModeOneWithRetry(_bioHub);
    }

    if (configStatus == 0) {
        drainBioHubFifo(_bioHub, 32);
        _bioHubModeConfigured = true;
        _bioHubReady = true;
        _bioHubConnected = true;
        _consecutiveI2CErrors = 0;
        if (Serial) {
            Serial.println("[OK] SEN-15219 Bio Hub initialized (MODE_ONE, factory default AGC/LED, RAW output).");
        }
        return true;
    }

    if (Serial) {
        Serial.printf("[WARN] SEN-15219 configBpm(MODE_ONE) returned code: %d\n", configStatus);
    }
    _bioHubReady = false;
    _bioHubConnected = false;
    _hasBioSample = false;
    _body = bioData{};
    return false;
}

void SensorManager::reinitBioHub() {
    if (Serial) Serial.println("\n[BIO-HUB] Reset & Re-initialization sequence started...");
    recoverI2CBus();

    if (!pingI2C(BIO_HUB_I2C_ADDR)) {
        if (Serial) Serial.println("[BIO-HUB] SparkFun SEN-15219 not detected at 0x55.");
        _bioHubConnected = false;
        _hasBioSample = false;
        _body = bioData{};
        return;
    }

    configureBioHub(false);
}

bool SensorManager::tryReconnectBioHub() {
    recoverI2CBus();
    if (!pingI2C(BIO_HUB_I2C_ADDR)) {
        return false;
    }
    return configureBioHub(true);
}

bool SensorManager::begin() {
    if (!i2cIsInit(0)) {
        Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_FREQUENCY_HZ);
    }
    Wire.setTimeOut(20);
    delay(100);

    Serial.println("\n--- [I2C BUS DIAGNOSTIC SCAN] ---");
    uint8_t found = 0;
    for (uint8_t addr = 1; addr < 127; addr++) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            Serial.printf(" -> Found device at 0x%02X", addr);
            if (addr == MAX30205_I2C_ADDR)     Serial.print(" [MAX30205 Body Temp]");
            else if (addr == BIO_HUB_I2C_ADDR) Serial.print(" [SparkFun SEN-15219 Bio Hub]");
            else if (addr == 0x68)             Serial.print(" [DS3231 RTC]");
            else if (addr == 0x38)             Serial.print(" [FT6336 Touch Controller]");
            Serial.println();
            found++;
        }
    }
    if (found == 0) {
        Serial.println(" [!] NO I2C DEVICES FOUND! Check SDA (GPIO 16) / SCL (GPIO 15) wiring!");
    } else {
        Serial.printf("--- Scan Complete: %d device(s) responding ---\n\n", found);
    }

    // 1. Khởi tạo RTC DS3231 (lưu chuẩn UTC + múi giờ trong NVS)
    Preferences prefs;
    bool nvsOk = prefs.begin("vital_rtc", false);
    uint8_t utcSchema = 0;
    if (nvsOk) {
        int16_t savedTz = prefs.getShort("tz_min", DEFAULT_TZ_MINUTES);
        if (savedTz >= -720 && savedTz <= 840) {
            _tzMinutes = savedTz;
        }
        utcSchema = prefs.getUChar("utc_v1", 0);
    }

    DateTime compileLocal(F(__DATE__), F(__TIME__));
    uint32_t compileUtc = compileLocal.unixtime() - static_cast<int32_t>(DEFAULT_TZ_MINUTES) * 60;
    time_t curSysUtc = time(nullptr);
    if (curSysUtc < 1700000000L) {
        struct timeval tvInit = { static_cast<time_t>(compileUtc), 0 };
        settimeofday(&tvInit, nullptr);
    } else {
        _timeSynced = true;
    }

    _rtcReady = _rtc.begin(&Wire);
    Wire.setTimeOut(20);
    if (!_rtcReady) {
        Serial.println("[TIME] Hardware RTC DS3231 not detected on I2C bus.");
        Serial.println("[TIME] RTC_VALID = 0 -> Waiting for BLE SET_TIME (UTC + tzMinutes).");
    } else {
        Serial.println("[OK] DS3231 RTC initialized.");
        DateTime nowRtc = _rtc.now();
        if (nowRtc.year() >= 2025 && nowRtc.year() <= 2035) {
            uint32_t rtcSec = nowRtc.unixtime();
            if (utcSchema != 1) {
                if (rtcSec > compileUtc + 3 * 3600UL && rtcSec < compileUtc + 12 * 3600UL) {
                    rtcSec -= TIMEZONE_OFFSET_SEC;
                    _rtc.adjust(DateTime(rtcSec));
                    nowRtc = DateTime(rtcSec);
                    Serial.println("[RTC] Auto-migrated DS3231 from legacy UTC+7 -> pure UTC!");
                }
                if (nvsOk) {
                    prefs.putUChar("utc_v1", 1);
                    prefs.putShort("tz_min", _tzMinutes);
                }
            }

            struct timeval tvRtc = { static_cast<time_t>(rtcSec), 0 };
            settimeofday(&tvRtc, nullptr);
            _timeSynced = true;
            DateTime localNow = getCurrentTime();
            Serial.printf("[RTC] DS3231 UTC Valid: %04d-%02d-%02d %02d:%02d:%02dZ -> Local: %02d:%02d:%02d (TZ=%+d min)\n",
                          nowRtc.year(), nowRtc.month(), nowRtc.day(),
                          nowRtc.hour(), nowRtc.minute(), nowRtc.second(),
                          localNow.hour(), localNow.minute(), localNow.second(),
                          static_cast<int>(_tzMinutes));
        } else {
            time_t validUtc = time(nullptr);
            if (validUtc >= 1700000000L && validUtc <= 2200000000L) {
                _rtc.adjust(DateTime(static_cast<uint32_t>(validUtc)));
                _timeSynced = true;
                Serial.printf("[RTC] Seeded DS3231 with current system UTC: %u\n", (unsigned)validUtc);
            } else {
                Serial.println("[RTC] Date uninitialized -> Waiting for BLE SET_TIME.");
            }
        }
    }
    if (nvsOk) {
        prefs.end();
    }

    // 2. Khởi tạo bộ ước tính nhiệt độ cơ thể (nạp offset hiệu chuẩn từ NVS nếu có)
    uint32_t nowMs = millis();
    _tempEstimator.begin(nowMs);
    Serial.printf("[TEMP] BodyTempEstimator ready (offset=%.2f C, %s)\n",
                  _tempEstimator.current().offsetC,
                  _tempEstimator.current().calibrated ? "calibrated" : "default 2.2C");

    // 3. Khởi tạo cảm biến nhiệt độ da MAX30205 (đọc thô raw / 256.0f)
    _max30205Ready = false;
    _max30205Addr = MAX30205_I2C_ADDR;
    for (uint8_t a = 0x48; a <= 0x4F; a++) {
        Wire.beginTransmission(a);
        if (Wire.endTransmission() == 0) {
            _max30205Addr = a;
            _max30205Ready = true;
            break;
        }
    }

    if (_max30205Ready) {
        Wire.beginTransmission(_max30205Addr);
        Wire.write(0x01); // Configuration register
        Wire.write(0x00); // Continuous mode
        Wire.endTransmission();
        delay(20);

        float testTemp = 0.0f;
        if (readRawMAX30205(testTemp)) {
            Serial.printf("[OK] MAX30205 initialized at 0x%02X: Initial RAW skin = %.2f C\n", _max30205Addr, testTemp);
        } else {
            Serial.printf("[WARN] MAX30205 at 0x%02X responded ACK but read failed.\n", _max30205Addr);
        }
    } else {
        Serial.println("[WARN] MAX30205 not responding on 0x48..0x4F.");
    }

    // 4. Khởi tạo SparkFun SEN-15219 (MODE_ONE, mặc định, trả dữ liệu THÔ)
    if (pingI2C(BIO_HUB_I2C_ADDR)) {
        delay(80);
        configureBioHub(false);
    } else {
        Serial.println("[WARN] SEN-15219 not detected at 0x55. Background auto-reconnect armed.");
        _bioHubReady = false;
        _bioHubConnected = false;
    }
    _lastReconnectAttemptTime = millis();

    // 5. Khởi tạo bộ giám sát pin LiPo qua ADC GPIO 9
    if (_batteryManager.begin()) {
        Serial.printf("[OK] BatteryManager: ADC initialized on GPIO %d (Vbat = %.2fV, %d%%, CHG: %s)\n",
                      BATTERY_ADC_PIN, _batteryManager.getVoltage(), _batteryManager.getPercentage(),
                      _batteryManager.isCharging() ? "YES" : "NO");
    }

    return (_rtcReady || _bioHubReady || _max30205Ready);
}

void SensorManager::update() {
    uint32_t now = millis();

    // 1. Luôn cập nhật điện áp pin LiPo độc lập với bus I2C
    _batteryManager.update();

    // 2. Cập nhật nhiệt độ da thô MAX30205 (1 Hz) và bộ ước tính nhiệt độ cơ thể (cửa sổ 10 s / 3 phút)
    float rawSkinC = 0.0f;
    bool skinValid = readRawMAX30205(rawSkinC);
    _tempEstimator.update(now, skinValid, rawSkinC);

    // 3. Tự động kết nối lại SEN-15219 mỗi 5 s nếu mất kết nối I2C
    if (!_bioHubConnected) {
        if (now - _lastReconnectAttemptTime >= 5000UL) {
            _lastReconnectAttemptTime = now;
            tryReconnectBioHub();
        }
        return;
    }

    // 4. Đọc SEN-15219 mỗi 250 ms (4 Hz, giống StickS3)
    if (now - _lastBioHubPollTime < BIO_POLL_INTERVAL_MS) return;
    _lastBioHubPollTime = now;

    uint8_t avail = _bioHub.numSamplesOutFifo();
    _lastFifoCount = avail;

    if (avail >= 0xF0) {
        if (++_consecutiveI2CErrors >= 12) {
            bool alive = false;
            for (uint8_t retry = 0; retry < 3; retry++) {
                if (pingI2C(BIO_HUB_I2C_ADDR)) {
                    alive = true;
                    break;
                }
                delayMicroseconds(1500);
            }
            if (!alive) {
                _bioHubConnected = false;
                _hasBioSample = false;
                _body = bioData{};
                _lastReconnectAttemptTime = now;
                if (Serial) Serial.println("[WARN] SEN-15219 lost contact on I2C bus. Re-arming reconnect...");
                recoverI2CBus();
                return;
            }
            _consecutiveI2CErrors = 0;
        }
        return;
    }

    if (avail == 0) {
        // FIFO chưa có mẫu mới -> giữ nguyên mẫu thô vừa đọc gần nhất, kiểm tra sống I2C nếu im lặng > 5 s
        if (++_consecutiveI2CErrors >= 20) {
            bool alive = false;
            for (uint8_t retry = 0; retry < 3; retry++) {
                if (pingI2C(BIO_HUB_I2C_ADDR)) {
                    alive = true;
                    break;
                }
                delayMicroseconds(1500);
            }
            if (!alive) {
                _bioHubConnected = false;
                _hasBioSample = false;
                _body = bioData{};
                _lastReconnectAttemptTime = now;
                if (Serial) Serial.println("[WARN] SEN-15219 silent/disconnected on I2C. Re-arming reconnect...");
                recoverI2CBus();
                return;
            }
            _consecutiveI2CErrors = 0;
        }
        return;
    }

    // Xả tối đa 16 mẫu tồn đọng trong FIFO và lấy ĐÚNG mẫu THÔ mới nhất (KHÔNG chọn lọc / lọc / bù)
    uint8_t toRead = (avail > 16) ? 16 : avail;
    bioData latestSample{};
    for (uint8_t i = 0; i < toRead; i++) {
        latestSample = _bioHub.readBpm();
    }
    _body = latestSample;
    _hasBioSample = true;

    bool isSilent = (_body.heartRate == 0 && _body.oxygen == 0 && _body.confidence == 0 && _body.status == 0);
    if (isSilent) {
        if (++_consecutiveI2CErrors >= 12) {
            bool alive = false;
            for (uint8_t retry = 0; retry < 3; retry++) {
                if (pingI2C(BIO_HUB_I2C_ADDR)) {
                    alive = true;
                    break;
                }
                delayMicroseconds(1500);
            }
            if (!alive) {
                _bioHubConnected = false;
                _hasBioSample = false;
                _body = bioData{};
                _lastReconnectAttemptTime = now;
                if (Serial) Serial.println("[WARN] SEN-15219 disconnected on I2C. Re-arming reconnect...");
                recoverI2CBus();
                return;
            }
            _consecutiveI2CErrors = 0;
        }
    } else {
        _consecutiveI2CErrors = 0;
    }
}

bool SensorManager::readRawMAX30205(float& outTempC) {
    uint32_t now = millis();

    // Hot-plug dò nhẹ mỗi 10 giây nếu MAX30205 chưa gắn / mất kết nối
    if (!_max30205Ready) {
        if (now - _lastTempProbeMs < 10000UL) {
            _cachedSkinValid = false;
            return false;
        }
        _lastTempProbeMs = now;
        for (uint8_t a = 0x48; a <= 0x4F; a++) {
            if (pingI2C(a)) {
                _max30205Addr = a;
                _max30205Ready = true;
                _max30205FailCount = 0;
                Wire.beginTransmission(_max30205Addr);
                Wire.write(0x01);
                Wire.write(0x00);
                Wire.endTransmission(true);
                break;
            }
        }
        if (!_max30205Ready) {
            _cachedSkinValid = false;
            return false;
        }
    }

    // Đọc MAX30205 mỗi 1000 ms (1 Hz, giống StickS3)
    if (_cachedSkinValid && (now - _lastTempReadMs < TEMP_POLL_INTERVAL_MS)) {
        outTempC = _cachedRawTemp;
        return true;
    }
    _lastTempReadMs = now;

    // Giao dịch STOP + START chuẩn (tránh lỗi nonStop trên ESP32 Wire)
    uint8_t addr = _max30205Addr ? _max30205Addr : MAX30205_I2C_ADDR;
    Wire.beginTransmission(addr);
    Wire.write(MAX30205_TEMP_REG);
    if (Wire.endTransmission(true) != 0) {
        if (++_max30205FailCount >= 3) {
            _max30205Ready = false;
            _cachedSkinValid = false;
            _lastTempProbeMs = now;
        }
        outTempC = _cachedRawTemp;
        return _cachedSkinValid;
    }

    if (Wire.requestFrom(static_cast<uint8_t>(addr), static_cast<uint8_t>(2)) == 2) {
        uint8_t msb = Wire.read();
        uint8_t lsb = Wire.read();
        int16_t raw = static_cast<int16_t>((msb << 8) | lsb);
        // Giải mã THÔ 16-bit bù 2: raw / 256.0f (0.00390625 °C/LSB), KHÔNG lọc EMA
        _cachedRawTemp = static_cast<float>(raw) / 256.0f;
        _cachedSkinValid = true;
        _max30205FailCount = 0;
        outTempC = _cachedRawTemp;
        return true;
    }

    if (++_max30205FailCount >= 3) {
        _max30205Ready = false;
        _cachedSkinValid = false;
        _lastTempProbeMs = now;
    }
    outTempC = _cachedRawTemp;
    return _cachedSkinValid;
}

uint32_t SensorManager::getEpochUtc() const {
    if (!_timeSynced) return 0;
    return static_cast<uint32_t>(time(nullptr));
}

uint32_t SensorManager::getRecordTimestamp() const {
    if (!_timeSynced) {
        return static_cast<uint32_t>(millis() / 1000UL);
    }
    return static_cast<uint32_t>(time(nullptr));
}

uint8_t SensorManager::getFingerStatus(const SensorData& d) const {
    // Trả nguyên trạng thái thô từ MAX32664 (0=no obj, 1=obj/calc, 2=other obj, 3=finger)
    return d.bioValid ? d.fingerStatus : 0;
}

DateTime SensorManager::getCurrentTime() {
    time_t utcSec = time(nullptr);
    int32_t localSec = static_cast<int32_t>(utcSec) + (static_cast<int32_t>(_tzMinutes) * 60);
    return DateTime(static_cast<uint32_t>(localSec > 0 ? localSec : 0));
}

void SensorManager::setTimeUtc(uint32_t epochUtc, int16_t tzMinutes) {
    if (epochUtc < 1700000000UL || epochUtc > 2200000000UL) {
        if (Serial) Serial.printf("[TIME] Discarding invalid UTC timestamp: %u\n", epochUtc);
        return;
    }

    if (tzMinutes >= -720 && tzMinutes <= 840) {
        _tzMinutes = tzMinutes;
    }

    struct timeval tv = { static_cast<time_t>(epochUtc), 0 };
    settimeofday(&tv, nullptr);
    _timeSynced = true;

    if (_rtcReady) {
        _rtc.adjust(DateTime(epochUtc));
    }

    Preferences prefs;
    if (prefs.begin("vital_rtc", false)) {
        prefs.putUChar("utc_v1", 1);
        prefs.putShort("tz_min", _tzMinutes);
        prefs.end();
    }

    DateTime localDt = getCurrentTime();
    if (Serial) {
        Serial.println("\n========================================================");
        Serial.printf("[SET_TIME OK] UTC: %u | TZ: %+d min -> Local: %04d-%02d-%02d %02d:%02d:%02d\n",
                      epochUtc, static_cast<int>(_tzMinutes),
                      localDt.year(), localDt.month(), localDt.day(),
                      localDt.hour(), localDt.minute(), localDt.second());
        Serial.println("========================================================\n");
    }
}

void SensorManager::setTime(uint32_t localUnixTime) {
    if (localUnixTime < 1700000000UL || localUnixTime > 2200000000UL) return;
    uint32_t utcSec = static_cast<uint32_t>(static_cast<int64_t>(localUnixTime) - static_cast<int64_t>(_tzMinutes) * 60);
    setTimeUtc(utcSec, _tzMinutes);
}

SensorData SensorManager::getLatestData() {
    SensorData data{};
    data.timestamp = getCurrentTime().unixtime();

    // 1. Nhiệt độ da THÔ (MAX30205) & ước tính nhiệt độ cơ thể (BodyTempEstimator — giống StickS3)
    data.skinTempValid = _cachedSkinValid;
    data.rawSkinTemp   = _cachedSkinValid ? _cachedRawTemp : 0.0f;
    data.bodyTemp      = _tempEstimator.current();
    data.tempValid     = data.bodyTemp.hasEstimate();
    data.coreTemp      = data.tempValid ? data.bodyTemp.bodyC : 0.0f;

    // 2. Nhịp tim & SpO2 THÔ từ MAX32664 — quy tắc đánh giá dùng chung (evaluateBioSample — giống StickS3):
    //    - fingerDetected : bioValid && status == 3
    //    - heartRateValid : fingerDetected && heartRate > 0 && confidence >= 50
    //    - spo2Valid      : heartRateValid && oxygen > 0 && oxygen <= 100
    data.bioValid      = (_bioHubConnected && _hasBioSample);
    if (data.bioValid) {
        data.rawHeartRate  = static_cast<uint16_t>(_body.heartRate);
        data.rawSpO2       = static_cast<uint8_t>(constrain(static_cast<int>(_body.oxygen), 0, 255));
        data.rawConfidence = static_cast<uint8_t>(constrain(static_cast<int>(_body.confidence), 0, 100));
        data.fingerStatus  = static_cast<uint8_t>(_body.status);
    }

    data.fingerDetected = (data.bioValid && data.fingerStatus == BIO_VALID_STATUS);
    data.heartRateValid = (data.fingerDetected && data.rawHeartRate > 0 && data.rawConfidence >= BIO_MIN_CONFIDENCE);
    data.spo2Valid      = (data.heartRateValid && data.rawSpO2 > 0 && data.rawSpO2 <= 100);

    // Số hiển thị trên màn hình bằng ĐÚNG số thô khi hợp lệ (0 nếu chưa đạt ngưỡng tin cậy)
    data.heartRate  = data.heartRateValid ? static_cast<int>(data.rawHeartRate) : 0;
    data.spO2       = data.spo2Valid      ? static_cast<int>(data.rawSpO2)      : 0;
    data.confidence = data.bioValid       ? static_cast<int>(data.rawConfidence) : 0;

    // 3. Pin LiPo
    data.battery = _batteryManager.getInfo();
    return data;
}

VitalPacket SensorManager::createPacket(const SensorData& data, uint8_t ewsScore, AlertLevel level,
                                        bool isRealtime, bool isPeriodic) {
    VitalPacket pkt{};
    pkt.timestamp = data.timestamp;
    pkt.heartRate = static_cast<uint8_t>(constrain(data.heartRate, 0, 255));
    pkt.spO2      = static_cast<uint8_t>(constrain(data.spO2, 0, 100));
    float tDisplay = data.tempValid ? data.coreTemp : (data.skinTempValid ? data.rawSkinTemp : 0.0f);
    pkt.tempCenti = static_cast<int16_t>(lroundf(tDisplay * 100.0f));
    pkt.ewsScore  = ewsScore;

    uint8_t flags = 0;
    if (data.fingerDetected)     flags |= 0x01;
    if (data.tempValid)          flags |= 0x02;
    flags |= ((static_cast<uint8_t>(level) & 0x03) << 2);
    if (data.battery.isLow)      flags |= (1 << 4);
    if (data.battery.isCharging) flags |= (1 << 5);
    if (isRealtime)              flags |= (1 << 6);
    if (isPeriodic)              flags |= (1 << 7);
    pkt.statusFlags = flags;
    return pkt;
}
