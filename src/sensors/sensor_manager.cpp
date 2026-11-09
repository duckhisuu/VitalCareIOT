#include "sensor_manager.h"
#include <Preferences.h>
#include <driver/gpio.h>
#include <esp32-hal-i2c.h>
#include <sys/time.h>
#include <time.h>

SensorManager::SensorManager()
    : _bioHub(BIO_RESET_PIN, BIO_MFIO_PIN),
      _filteredSkinTemp(0.0f),
      _isTempInitialized(false),
      _lastValidHR(0),
      _filteredHR(0.0f),
      _lastValidSpO2(0),
      _rawSpO2(0),
      _lastValidConf(0),
      _lastValidOpticalTime(0),
      _lastValidSpO2Time(0),
      _lastBioHubPollTime(0),
      _noContactCount(0),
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
      _cachedRawTemp(-999.0f) {}

void SensorManager::recoverI2CBus() {
    // QUAN TRỌNG TRÊN ESP32-S3:
    // TUYỆT ĐỐI KHÔNG gọi pinMode() lên chân SDA/SCL khi bus đang bình thường!
    // Gọi pinMode() sẽ kích hoạt gpio_config() làm ngắt kết nối GPIO Matrix của ngoại vi I2C0,
    // khiến toàn bộ giao tiếp I2C bị treo timeout nếu hàm return sớm.
    // Sử dụng gpio_get_level() đọc trực tiếp thanh ghi GPIO.in mà không đụng tới cấu hình Matrix I2C0.
    int sdaLevel = gpio_get_level(static_cast<gpio_num_t>(I2C_SDA_PIN));
    int sclLevel = gpio_get_level(static_cast<gpio_num_t>(I2C_SCL_PIN));
    if (sdaLevel == 1 && sclLevel == 1) {
        // Bus đang ở trạng thái nhàn rỗi (Idle HIGH) hoàn toàn khỏe mạnh
        return;
    }

    Wire.end();

    pinMode(I2C_SDA_PIN, INPUT_PULLUP);
    pinMode(I2C_SCL_PIN, OUTPUT);
    digitalWrite(I2C_SCL_PIN, HIGH);
    delayMicroseconds(10);

    // Chuẩn phục hồi I2C Bus của NXP: Phát 9 xung Clock SCL để ép Slave nhả đường SDA bị kẹt LOW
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
    Wire.setTimeOut(20); // 20ms timeout ngắn, chống treo CPU
}

bool SensorManager::pingI2C(uint8_t addr) {
    Wire.beginTransmission(addr);
    return (Wire.endTransmission() == 0);
}

bool SensorManager::configureBioHubWrist(bool allowFastResume) {
    _bioHub.begin(Wire);

    // 1. Nếu Bio Hub đã từng chốt _userSelectedMode = MODE_TWO trong RAM phiên này:
    if (allowFastResume && _bioHubModeConfigured) {
        // Nếu MAX30101 trên SEN-15219 vẫn đang bật (chỉ nhiễu I2C thoáng qua, chip chưa mất nguồn) -> nối lại tức thì (<5ms)!
        if (_bioHub.readMAX30101State() == 1) {
            _bioHubReady = true;
            _bioHubConnected = true;
            _consecutiveI2CErrors = 0;
            return true;
        }

        // Trường hợp rút ra cắm lại nóng (chip mất nguồn nhưng _userSelectedMode đã = MODE_TWO):
        // Cấu hình trực tiếp các thanh ghi không qua delay(1000) của configBpm() để không làm khựng đồng hồ màn hình!
        _bioHub.maximFastAlgoControl(DISABLE);
        _bioHub.max30101Control(DISABLE);
        _bioHub.agcAlgoControl(DISABLE);
        delay(15);

        _bioHub.setAlgoRange(90);
        _bioHub.setAlgoStepSize(30);
        _bioHub.setAlgoSensitivity(40);
        _bioHub.setAlgoSamples(10);

        uint8_t st = _bioHub.setOutputMode(ALGO_DATA);
        if (st == 0) st = _bioHub.setFifoThreshold(0x01);
        if (st == 0) st = _bioHub.agcAlgoControl(ENABLE);
        if (st == 0) st = _bioHub.max30101Control(ENABLE);
        if (st == 0) st = _bioHub.maximFastAlgoControl(MODE_TWO);

        if (st == 0) {
            _bioHub.setAdcRange(4096);
            _bioHub.setPulseWidth(411);
            _bioHub.setSampleRate(100);
            _bioHubReady = true;
            _bioHubConnected = true;
            _consecutiveI2CErrors = 0;
            if (Serial) {
                Serial.println("[OK] SEN-15219 Bio Hub fast-reconnected for WRIST (no loop freeze)!");
            }
            return true;
        }
        return false;
    }

    // 2. Khởi tạo lần đầu khi mới cấp nguồn hoặc sau Warm-Reset (nạp code mới không ngắt nguồn 3.3V):
    // Phải tắt thuật toán đang chạy từ phiên trước (do BIO_RESET_PIN = -1) trước khi nạp thông số AGC mới!
    _bioHub.maximFastAlgoControl(DISABLE);
    _bioHub.max30101Control(DISABLE);
    _bioHub.agcAlgoControl(DISABLE);
    delay(30);

    // Cấu hình AGC tối ưu riêng cho vị trí CỔ TAY (Wrist Profile):
    _bioHub.setAlgoRange(90);        // Target ADC 90%: Ép chip tăng dòng LED Red/IR cực đại để chiếu xuyên mô dày
    _bioHub.setAlgoStepSize(30);     // Step size 30%: Hội tụ dòng LED nhanh hơn
    _bioHub.setAlgoSensitivity(40);  // Độ nhạy AGC 40%
    _bioHub.setAlgoSamples(10);      // 10 mẫu trung bình

    int configStatus = _bioHub.configBpm(MODE_TWO); // Gán _userSelectedMode = MODE_TWO bên trong thư viện SparkFun
    if (configStatus != 0) {
        // Thử lại 1 lần nếu MAX32664A vừa thoát chu kỳ DSP
        delay(60);
        _bioHub.maximFastAlgoControl(DISABLE);
        _bioHub.max30101Control(DISABLE);
        delay(30);
        configStatus = _bioHub.configBpm(MODE_TWO);
    }

    if (configStatus == 0) {
        _bioHub.setAdcRange(4096);  // Độ nhạy ADC cao (15.63pA/LSB) bắt được biên độ xung yếu ở mô dày
        _bioHub.setPulseWidth(411); // Tăng độ rộng xung lên 411us (18-bit ADC, tối đa độ nhạy mô cổ tay)
        _bioHub.setSampleRate(100); // Tần số lấy mẫu 100Hz tối ưu cho 411us
        _bioHubModeConfigured = true;
        _bioHubReady = true;
        _bioHubConnected = true;
        _consecutiveI2CErrors = 0;
        if (Serial) {
            Serial.println("[OK] SEN-15219 Bio Hub configured for WRIST (MODE_TWO, AGC=90%, 411us 18-bit - SpO2 & HR).");
        }
        return true;
    }

    if (Serial) {
        Serial.printf("[WARN] SEN-15219 configBpm returned code: %d\n", configStatus);
    }
    _bioHubReady = false;
    _bioHubConnected = false;
    return false;
}

void SensorManager::reinitBioHub() {
    if (Serial) Serial.println("\n[BIO-HUB] Reset & Re-initialization sequence started...");
    recoverI2CBus();

    if (!pingI2C(BIO_HUB_I2C_ADDR)) {
        if (Serial) Serial.println("[BIO-HUB] SparkFun SEN-15219 not detected at 0x55 (check pin contact).");
        _bioHubConnected = false;
        return;
    }

    configureBioHubWrist(false);
}

bool SensorManager::tryReconnectBioHub() {
    recoverI2CBus();

    if (!pingI2C(BIO_HUB_I2C_ADDR)) {
        return false;
    }

    return configureBioHubWrist(true);
}

bool SensorManager::begin() {
    // 1. Khởi tạo Bus I2C với cấu hình chân phần cứng chuẩn (tránh gọi lặp setPins gây log_e nếu đã init ở setup)
    if (!i2cIsInit(0)) {
        Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_FREQUENCY_HZ);
    }
    Wire.setTimeOut(20); // 20ms timeout chống treo bus I2C
    delay(100);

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

    // 3. Khởi tạo đồng hồ thời gian thực RTC (lưu chuẩn UTC theo BLE_PROTOCOL.md)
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
    // Chỉ nạp compileUtc khi đồng hồ hệ thống chưa có giờ (khởi động nguội hoàn toàn)
    if (curSysUtc < 1700000000L) {
        struct timeval tvInit = { static_cast<time_t>(compileUtc), 0 };
        settimeofday(&tvInit, nullptr); // Đồng hồ tạm chuẩn UTC khi chưa có RTC/App (_timeSynced vẫn = false)
    } else {
        _timeSynced = true; // Giữ nguyên giờ chuẩn đã đồng bộ từ trước (sống sót qua Reset mềm / Deep Sleep)
    }

    _rtcReady = _rtc.begin(&Wire);
    Wire.setTimeOut(20); // Đảm bảo giữ nguyên timeout ngắn 20ms sau _rtc.begin(&Wire)
    if (!_rtcReady) {
        Serial.println("[TIME] Hardware RTC DS3231 not detected on I2C bus.");
        Serial.println("[TIME] RTC_VALID = 0 -> App Flutter sẽ tự động gửi SET_TIME (UTC + tzMinutes) ngay khi kết nối.");
    } else {
        Serial.println("[OK] DS3231 RTC initialized.");
        DateTime nowRtc = _rtc.now(); // DS3231 lưu UTC theo chuẩn BLE_PROTOCOL.md
        if (nowRtc.year() >= 2025 && nowRtc.year() <= 2035) {
            uint32_t rtcSec = nowRtc.unixtime();

            // Tự động chuyển đổi 1 lần duy nhất nếu chip DS3231 đang lưu giờ địa phương Việt Nam (UTC+7)
            // từ bản firmware cũ (tránh bị cộng lặp +7h thành 23:44 khi thực tế là 16:44)
            if (utcSchema != 1) {
                if (rtcSec > compileUtc + 3 * 3600UL && rtcSec < compileUtc + 12 * 3600UL) {
                    rtcSec -= TIMEZONE_OFFSET_SEC;
                    _rtc.adjust(DateTime(rtcSec));
                    nowRtc = DateTime(rtcSec);
                    Serial.println("[RTC] Auto-migrated DS3231 from legacy Vietnam Local Time (UTC+7) -> pure UTC!");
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
            // Nếu DS3231 mới gắn chưa có pin hoặc chưa có giờ mà hệ thống đã có giờ hợp lệ -> tự ghi vào DS3231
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

    // 4. Cấu hình & kiểm tra chẩn đoán cảm biến thân nhiệt MAX30205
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
        Wire.write(0x00); // 0x00: Chế độ đo liên tục (Continuous mode), thoát Shutdown
        Wire.endTransmission();
        delay(20);

        float testTemp = readRawMAX30205();
        if (testTemp > -900.0f) {
            Serial.printf("[OK] MAX30205 initialized at 0x%02X: Initial temp = %.2f °C\n", _max30205Addr, testTemp);
        } else {
            Serial.printf("[WARN] MAX30205 at 0x%02X responded ACK but read error.\n", _max30205Addr);
        }
    } else {
        Serial.println("[WARN] MAX30205 not responding on 0x48..0x4F. Check A0/A1/A2 and 3.3V power.");
    }

    // 5. Khởi tạo Bio Sensor Hub SEN-15219 (MAX32664A + MAX30101)
    if (pingI2C(BIO_HUB_I2C_ADDR)) {
        delay(80);
        configureBioHubWrist(false);
    } else {
        Serial.println("[WARN] SEN-15219 not detected at 0x55 (loose pin friction). Background auto-reconnect armed.");
        _bioHubReady = false;
        _bioHubConnected = false;
    }
    _lastReconnectAttemptTime = millis();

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

    // 1. Xử lý tự động kết nối lại nền (không chặn vòng lặp chính) khi tiếp xúc phần cứng phục hồi
    if (!_bioHubConnected) {
        if (now - _lastReconnectAttemptTime >= 5000) {
            _lastReconnectAttemptTime = now;
            tryReconnectBioHub();
        }
        return; // Không gọi readBpm() khi mất kết nối để tránh spam I2C Error -1
    }

    // 2. Giới hạn tần số đọc Bio Hub đúng chuẩn 200ms (~5Hz)
    if (now - _lastBioHubPollTime < BIO_POLL_INTERVAL_MS) return;
    _lastBioHubPollTime = now;

    // 3. Đọc dữ liệu sinh trắc học trực tiếp từ FIFO Bio Hub
    // Không gửi frame ping rỗng trước mỗi lần đọc để tránh làm ngắt quãng vi điều khiển MAX32664
    _body = _bioHub.readBpm();

    // Kiểm tra mất giao tiếp I2C kéo dài:
    // Khi không đeo tay, (0,0,0,0) là trạng thái nhàn rỗi hoàn toàn bình thường.
    // Chỉ kiểm tra sau 25 chu kỳ (~5 giây) và phải thất bại liên tiếp 3 lần ping (tránh NACK thoáng qua khi Cortex-M4 bận tính DSP)
    bool isSilent = (_body.heartRate == 0 && _body.oxygen == 0 && _body.confidence == 0 && _body.status == 0);
    if (isSilent) {
        _consecutiveI2CErrors++;
        if (_consecutiveI2CErrors >= 25) {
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
                _lastReconnectAttemptTime = now;
                if (Serial) {
                    Serial.println("\n[WARN] SEN-15219 lost contact on I2C bus. Re-arming background reconnect...");
                }
                recoverI2CBus();
                return;
            } else {
                _consecutiveI2CErrors = 0; // Bus I2C vẫn phản hồi tốt, chỉ là chưa có tay tiếp xúc
            }
        }
    } else {
        _consecutiveI2CErrors = 0;
    }

    // 4. Cơ chế ngắt nhận diện siêu tốc khi tháo khỏi cổ tay (Fast Detachment Detection)
    if (_body.status == 0 && _body.heartRate == 0) {
        _noContactCount++;
        // Sau 2 chu kỳ đọc liên tiếp không tiếp xúc (~400ms), xóa ngay trạng thái
        if (_noContactCount >= 2) {
            _lastValidHR = 0;
            _lastValidSpO2 = 0;
            _rawSpO2 = 0;
            _lastValidConf = 0;
            _lastValidOpticalTime = 0;
            _lastValidSpO2Time = 0;
            _filteredHR = 0.0f;
            return;
        }
    } else {
        _noContactCount = 0;
    }

    // 5. Nhận diện trạng thái tiếp xúc và tín hiệu quang học ở cổ tay:
    // Ở MODE_TWO:
    // status: 0: No Object, 1: Calculating, 2: Object Detected (Wrist), 3: Finger
    // rValue: Tỷ số hấp thụ quang học AC/DC Red chia AC/DC IR
    bool hasPulse = (_body.heartRate >= BIO_MIN_VALID_HR && _body.heartRate <= 220);
    bool hasDirectSpO2 = (_body.oxygen >= BIO_MIN_RAW_SPO2 && _body.oxygen <= BIO_MAX_VALID_SPO2);
    bool hasValidRValue = (_body.rValue >= 0.35f && _body.rValue <= 1.85f);
    bool opticalContact = (_body.status > 0 || hasPulse || hasDirectSpO2 || hasValidRValue);

    if (opticalContact || hasPulse || hasDirectSpO2) {
        _lastValidOpticalTime = now; // Cập nhật mốc thời gian có tín hiệu quang học

        if (hasPulse) {
            // Hiệu chỉnh nhịp tim từ động mạch cổ tay (triệt tiêu sóng phản xạ dicrotic):
            // Thuật toán gốc của MAX32664 Version A được thiết kế cho mao mạch đầu ngón tay.
            // Khi đeo ở cổ tay (động mạch quay), sóng dội dicrotic notch rất lớn khiến thuật toán đếm dư 10-15 bpm.
            // WRIST_HR_CALIBRATION_COEFF = 0.88f đưa mức 72-76 bpm về đúng chuẩn 63-67 bpm của Garmin.
            float correctedHR = _body.heartRate * WRIST_HR_CALIBRATION_COEFF;
            if (_filteredHR <= 10.0f) {
                _filteredHR = correctedHR;
            } else {
                // Bộ lọc EMA nhịp tim ổn định: 70% lịch sử + 30% mẫu mới
                _filteredHR = (0.70f * _filteredHR) + (0.30f * correctedHR);
            }
            _lastValidHR = (int)(_filteredHR + 0.5f);
            if (_body.confidence > 0) {
                _lastValidConf = _body.confidence;
            }
        }

        // Cơ chế tính toán & hiệu chuẩn SpO2 chuyên biệt cho CỔ TAY (Wrist SpO2 Lock-in):
        int candidateSpO2 = 0;

        // Ưu tiên 1: Lấy SpO2 trực tiếp từ chip nếu đã hội tụ
        if (hasDirectSpO2) {
            _rawSpO2 = _body.oxygen;
            int calibrated = _body.oxygen;
            if (_body.oxygen < 80) {
                calibrated += 8; // Bù suy hao khi tưới máu kém ở cổ tay
            } else if (_body.oxygen < 90) {
                calibrated += 4; // Bù nhẹ ở dải cận thấp
            } else if (_body.oxygen < 95) {
                calibrated += 1; // Bù rất nhẹ
            } else {
                // >= 95%: Giữ nguyên độ biến thiên tự nhiên của người dùng (96, 97, 98, 99, 100%)
                calibrated += 0;
            }
            candidateSpO2 = constrain(calibrated, 70, 100);
        }
        // Ưu tiên 2: Thuật toán dự phòng từ rValue khi chip phân loại Low Perfusion ở cổ tay (oxygen = 0)
        else if (hasPulse && hasValidRValue && (_lastValidSpO2 == 0 || (now - _lastValidSpO2Time > 5000))) {
            // Đường cong hồi quy quang học từ tỷ số quang học R ở cổ tay:
            // R = 0.50 -> ~97%, R = 0.65 -> ~95%, R = 0.80 -> ~92%
            float rCalc = 104.5f - 15.0f * _body.rValue;
            candidateSpO2 = constrain((int)(rCalc + 0.5f), 75, 100);
            _rawSpO2 = candidateSpO2;
        }

        if (candidateSpO2 >= 70 && candidateSpO2 <= 100) {
            // Bộ lọc EMA cân bằng: 40% cũ + 60% mới (phản hồi linh hoạt theo nhịp thở/thay đổi sinh lý)
            if (_lastValidSpO2 == 0) {
                _lastValidSpO2 = candidateSpO2;
            } else {
                _lastValidSpO2 = (int)(0.40f * _lastValidSpO2 + 0.60f * candidateSpO2 + 0.5f);
            }
            _lastValidSpO2Time = now; // Lưu mốc thời gian vừa có mẫu SpO2 thành công
        }
    }
}

float SensorManager::readRawMAX30205() {
    uint32_t now = millis();

    // 1. Nếu MAX30205 không gắn hoặc mất kết nối -> tuyệt đối không gọi requestFrom liên tục gây I2C timeout + log_e!
    // Chỉ dò nhẹ 10 giây/lần hỗ trợ cắm nóng (hot-plug) dưới 1ms.
    if (!_max30205Ready) {
        if (now - _lastTempProbeMs < 10000UL) {
            return -999.0f;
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
            return -999.0f;
        }
    }

    // 2. Đệm giá trị nhiệt độ 500ms (2Hz) để giảm tải bus I2C và tránh xung đột với cảm ứng/quang học
    if (_cachedRawTemp > -900.0f && (now - _lastTempReadMs < 500UL)) {
        return _cachedRawTemp;
    }
    _lastTempReadMs = now;

    // 3. Giao dịch STOP + START chuẩn (không dùng endTransmission(false) để tránh lỗi nonStop trên ESP32 Wire)
    uint8_t addr = _max30205Addr ? _max30205Addr : MAX30205_I2C_ADDR;
    Wire.beginTransmission(addr);
    Wire.write(MAX30205_TEMP_REG);
    if (Wire.endTransmission(true) != 0) {
        if (++_max30205FailCount >= 3) {
            _max30205Ready = false;
            _cachedRawTemp = -999.0f;
            _lastTempProbeMs = now;
        }
        return _cachedRawTemp;
    }

    if (Wire.requestFrom(static_cast<uint8_t>(addr), static_cast<uint8_t>(2)) == 2) {
        uint8_t msb = Wire.read();
        uint8_t lsb = Wire.read();
        int16_t raw = static_cast<int16_t>((msb << 8) | lsb);
        float temp = static_cast<float>(raw) * 0.00390625f; // Độ phân giải 0.00390625°C/LSB
        if (temp > 0.0f && temp < 65.0f) {
            _max30205FailCount = 0;
            _cachedRawTemp = temp;
            return temp;
        }
    }

    if (++_max30205FailCount >= 3) {
        _max30205Ready = false;
        _cachedRawTemp = -999.0f;
        _lastTempProbeMs = now;
    }
    return _cachedRawTemp;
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

uint32_t SensorManager::getEpochUtc() const {
    if (!_timeSynced) return 0; // BLE_PROTOCOL.md mục 3.1: Trả về 0 nếu chưa chỉnh giờ
    return static_cast<uint32_t>(time(nullptr));
}

uint32_t SensorManager::getRecordTimestamp() const {
    // BLE_PROTOCOL.md mục 3.5: Nếu giờ chưa được chỉnh, ts trong CSV là số giây kể từ khi khởi động
    if (!_timeSynced) {
        return static_cast<uint32_t>(millis() / 1000UL);
    }
    return static_cast<uint32_t>(time(nullptr));
}

uint8_t SensorManager::getFingerStatus(const SensorData& d) const {
    if (!d.fingerDetected) return 0;
    return (d.heartRate > 0) ? 3 : 1; // 3 = tiếp xúc tốt có mạch đập (chuẩn mục 3.1 & 3.5); 1 = đang dò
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

    // 1. Lưu giờ chuẩn UTC vào đồng hồ hệ thống ESP32
    struct timeval tv = { static_cast<time_t>(epochUtc), 0 };
    settimeofday(&tv, nullptr);
    _timeSynced = true;

    // 2. Nếu có chip RTC phần cứng (DS3231), lưu chuẩn UTC theo BLE_PROTOCOL.md mục 3.3
    if (_rtcReady) {
        _rtc.adjust(DateTime(epochUtc));
    }

    // 3. Lưu cờ định dạng UTC & múi giờ vào NVS để giữ nguyên sau khi tắt nguồn / Deep Sleep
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
    SensorData data;
    data.timestamp = getCurrentTime().unixtime();

    // 1. Thu thập và làm mịn thân nhiệt da từ MAX30205
    float rawTemp = readRawMAX30205();
    data.rawSkinTemp = rawTemp;
    bool hasTempSensor = (rawTemp > 0.0f && rawTemp < 65.0f);

    unsigned long now = millis();
    bool hasRecentOptical = (_lastValidOpticalTime > 0 && (now - _lastValidOpticalTime < OPTICAL_TIMEOUT_MS));

    float smoothedSkin = 0.0f;
    if (hasTempSensor) {
        smoothedSkin = applyTempEMA(rawTemp);
        // Khi có tiếp xúc quang học và nhiệt độ da đạt ngưỡng tiếp xúc:
        if (smoothedSkin >= SKIN_DETECT_THRESHOLD_C && hasRecentOptical) {
            float wristOffset = TEMP_OFFSET_C;
            if (smoothedSkin < 30.5f) {
                wristOffset += 0.4f; // Môi trường lạnh / da cổ tay lạnh (<30.5°C) -> bù thêm
            } else if (smoothedSkin > 32.5f) {
                wristOffset -= 0.4f; // Da ấm hoặc ép rất sát (>32.5°C) -> giảm bớt độ lệch
            }
            data.coreTemp = smoothedSkin + wristOffset;
            if (data.coreTemp > 42.5f) data.coreTemp = 42.5f;
            if (data.coreTemp < 35.8f && smoothedSkin >= 29.5f) data.coreTemp = 36.2f; // Giữ ngưỡng sinh lý hợp lý
            data.tempValid = true;
        } else {
            // Khi không đeo hoặc vừa tháo ra khỏi tay
            data.coreTemp = smoothedSkin;
            data.tempValid = false;
        }
    } else {
        data.coreTemp = 0.0f;
        data.tempValid = false;
    }

    // 2. Xử lý timeout quang học và cơ chế ngắt nhanh khi tháo tay (Fast Detachment)
    // Tín hiệu quang học (optical) là Master Switch quyết định trạng thái đeo thiết bị:
    if (hasRecentOptical) {
        data.fingerDetected = true;
        data.heartRate = _lastValidHR;
        data.confidence = _lastValidConf;

        // Giữ SpO2 tối đa SPO2_HOLD_TIMEOUT_MS (25 giây) nếu vẫn đang đeo thiết bị
        if (_lastValidSpO2Time > 0 && (now - _lastValidSpO2Time < SPO2_HOLD_TIMEOUT_MS)) {
            data.spO2 = _lastValidSpO2;
            data.rawSpO2 = _rawSpO2;
        } else {
            // Quá 25 giây không thu nhận được mẫu SpO2 mới hợp lệ -> Chờ đo lại
            data.spO2 = 0;
            data.rawSpO2 = 0;
        }
    } else {
        // Thiết bị đã tháo khỏi cơ thể -> Xóa ngay lập tức về trạng thái chờ (--)
        _lastValidHR = 0;
        _lastValidSpO2 = 0;
        _rawSpO2 = 0;
        _lastValidConf = 0;
        _lastValidOpticalTime = 0;
        _lastValidSpO2Time = 0;
        _filteredHR = 0.0f;
        data.heartRate = 0;
        data.spO2 = 0;
        data.rawSpO2 = 0;
        data.confidence = 0;
        data.fingerDetected = false;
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

