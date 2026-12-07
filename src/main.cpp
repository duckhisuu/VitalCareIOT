#include <Arduino.h>
#include <esp_sleep.h>
#include <math.h>
#include <time.h>
#include "config.h"
#include "types.h"
#include "sensors/sensor_manager.h"
#include "algorithms/ews_engine.h"
#include "ui/display_manager.h"
#include "ui/touch_manager.h"
#include "storage/storage_manager.h"
#include "ble/ble_manager.h"
#include "audio/audio_alarm.h"

// =============================================================================
// KHỞI TẠO CÁC MODULE KIẾN TRÚC PHÂN TẦNG (LAYERED ARCHITECTURE)
// =============================================================================
SensorManager  sensorManager;
DisplayManager displayManager;
TouchManager   touchManager;
StorageManager storageManager;
BleManager     bleManager;
AudioAlarm     audioAlarm;
AlertFilter    alertFilter;

// Bộ tích lũy cửa sổ trung bình 10 giây (lấy mẫu 1 Hz — đồng bộ LogService StickS3)
struct CsvWindowAccumulator {
    unsigned long windowStartMs = 0;
    unsigned long lastSampleMs  = 0;
    float         skinSum       = 0.0f;   // Nhiệt độ DA thô (MAX30205)
    uint16_t      skinCount     = 0;
    uint32_t      hrSum         = 0;      // Nhịp tim THÔ hợp lệ (status==3, conf>=50)
    uint32_t      confSum       = 0;
    uint16_t      hrCount       = 0;
    uint32_t      spo2Sum       = 0;      // SpO2 THÔ hợp lệ (tính riêng, >0 && <=100)
    uint16_t      spo2Count     = 0;
    uint8_t       maxEwsScore   = 0;
    uint8_t       maxAlertLevel = 0;
    bool          hadAlert      = false;  // Chỉ bật khi CRITICAL (đã qua AlertFilter 8 s)

    void reset(unsigned long nowMs) {
        windowStartMs = nowMs;
        skinSum       = 0.0f;
        skinCount     = 0;
        hrSum         = 0;
        confSum       = 0;
        hrCount       = 0;
        spo2Sum       = 0;
        spo2Count     = 0;
        maxEwsScore   = 0;
        maxAlertLevel = 0;
        hadAlert      = false;
    }
};

CsvWindowAccumulator csvWindow;
uint16_t             bleLiveSeq             = 0;

#ifdef VC_ENABLE_DEMO_ALERT
// CHẾ ĐỘ DEMO (chỉ bật trong bản debug `-D VC_ENABLE_DEMO_ALERT=1`, lệnh Serial "ALERT"):
// Trong một khoảng thời gian, thiết bị phát nhịp tim và SpO2 GIẢ LẬP lên màn hình, còi và gói BLE `live`
// để trình diễn chuỗi cảnh báo. Số giả lập KHÔNG BAO GIỜ được ghi vào CSV trên Flash (KAN-170).
unsigned long demoUntilMs   = 0;
int           demoHeartRate = 0;
int           demoSpO2      = 0;

static bool demoAlertActive() {
    if (demoUntilMs == 0) return false;
    if (static_cast<long>(demoUntilMs - millis()) <= 0) {
        demoUntilMs = 0;
        alertFilter.reset();
        csvWindow.reset(millis());
        if (Serial) Serial.println("[DEMO] Alert demo ended: back to measured values (CSV kept clean).");
        return false;
    }
    return true;
}
#endif

unsigned long lastSampleTime           = 0;
unsigned long lastBleLiveTime          = 0;
unsigned long lastSerialLogTime        = 0;
unsigned long lastButtonPressTime      = 0;
unsigned long lastTouchTime            = 0; // Mốc thời gian ngón tay chạm màn hình/nút bấm gần nhất (điều khiển Ngủ màn hình)
unsigned long lastSystemActiveTime     = 0; // Mốc hoạt động tổng thể: đeo tay, chạm, BLE, sạc (điều khiển Deep Sleep 5 phút)

bool          forceUiRefresh           = true;
bool          historyCacheDirty        = true;
bool          wasPatientDetected       = false;

// Bộ nhớ đệm đọc lịch sử hiển thị màn hình TFT (Truy xuất từ RAM Ring-Buffer, 0 đọc Flash)
VitalPacket recentRecordsBuffer[4];
size_t      recentRecordsCount = 0;
VitalPacket trendRecordsBuffer[16];
size_t      trendRecordsCount = 0;
size_t      historyScrollOffset = 0;

// =============================================================================
// ĐÓNG GÓI GÓI TIN `live` (16 BYTES) & `status` (19 BYTES) CHUẨN BLE_PROTOCOL.md v2
// Giữ nguyên SỐ THÔ cảm biến + gắn cờ chất lượng (đồng bộ SyncService StickS3)
// =============================================================================
static BleLivePacket buildBleLivePacket(const SensorData& d, const EWSResult& ews, uint16_t seq) {
    BleLivePacket pkt{};
    pkt.epochUtc = sensorManager.getEpochUtc(); // 0 nếu chưa đồng bộ giờ UTC

    // Offset 4: nhiệt độ DA thô (raw/256) × 100; Offset 14: nhiệt độ CƠ THỂ ước tính × 100
    pkt.skinTemperatureX100 = d.skinTempValid
                                  ? static_cast<int16_t>(lroundf(d.rawSkinTemp * 100.0f))
                                  : BLE_TEMP_INVALID_VALUE; // -32768 (0x8000)
    pkt.bodyTemperatureX100 = d.bodyTemp.hasEstimate()
                                  ? static_cast<int16_t>(lroundf(d.bodyTemp.bodyC * 100.0f))
                                  : BLE_TEMP_INVALID_VALUE; // -32768 (0x8000)

    // Gửi nguyên số THÔ từ MAX32664; app dựa vào BIO_INVALID / SPO2_INVALID để hiển thị
    if (d.bioValid) {
        pkt.heartRate    = d.rawHeartRate;
        pkt.spo2         = d.rawSpO2;
        pkt.confidence   = d.rawConfidence;
        pkt.fingerStatus = d.fingerStatus;
    }

    uint8_t flags = 0;
    if (!sensorManager.isTimeValid()) flags |= BleSampleFlags::TIME_INVALID;
    flags |= computeTemperatureFlags(d.skinTempValid, d.bodyTemp);
    if (!d.heartRateValid)            flags |= BleSampleFlags::BIO_INVALID;
    if (!d.spo2Valid)                 flags |= BleSampleFlags::SPO2_INVALID;
    if (ews.level == AlertLevel::CRITICAL) {
        flags |= BleSampleFlags::ALERT; // Chỉ bật khi CRITICAL (đã qua bộ lọc 8 s)
    }

    pkt.flags = flags;
    pkt.seq   = seq;
    return pkt;
}

static BleStatusPacket buildBleStatusPacket(const SensorData& d, const StorageStats& stats, bool isDemo) {
    BleStatusPacket st{};
    st.protocolVersion = BLE_PROTOCOL_VERSION; // 2

    uint8_t sFlags = 0;
    if (sensorManager.isTimeValid())      sFlags |= BleStatusFlags::RTC_VALID;
    if (sensorManager.isSensorsReady())   sFlags |= BleStatusFlags::SEN_READY;
    if (bleManager.isSyncing())           sFlags |= BleStatusFlags::SYNCING;
    if (storageManager.hasLogOverflow())  sFlags |= BleStatusFlags::LOG_OVERFLOW;
    if (sensorManager.isTempCalibrated()) sFlags |= BleStatusFlags::TEMP_CALIBRATED;
    if (isDemo)                           sFlags |= BleStatusFlags::DEMO_MODE; // 0x20 (chỉ bản debug)

    st.flags           = sFlags;
    st.battery         = d.battery.percentage;
    st.epochUtc        = sensorManager.getEpochUtc();
    st.tzMinutes       = sensorManager.getTzMinutes();
    st.pendingSegments = stats.pendingSegments;
    st.pendingBytes    = stats.pendingBytes;
    st.fsFreeBytes     = static_cast<uint32_t>(stats.freeBytes);
    return st;
}

// =============================================================================
// ĐÁNH THỨC MÀN HÌNH KHI CÓ TƯƠNG TÁC NGÓN TAY / NÚT BẤM
// =============================================================================
void wakeScreenOnInteraction() {
    unsigned long now = millis();
    lastTouchTime        = now;
    lastSystemActiveTime = now;

    if (displayManager.isScreenSleeping()) {
        displayManager.wakeUp();
        sensorManager.setScreenAwake(true);
        forceUiRefresh = true;
        if (Serial) {
            Serial.println("[POWER] Wake-on-Touch: Màn hình đã thức dậy.");
        }
    } else if (displayManager.isScreenDimmed()) {
        displayManager.wakeUp();
    }
}

// =============================================================================
// QUẢN LÝ TẮT NGUỒN TIẾT KIỆM PIN (DEEP SLEEP POWER MANAGEMENT)
// =============================================================================
void powerDownSystem() {
    if (Serial) {
        Serial.println("\n[POWER] ==========================================");
        Serial.println("[POWER] Initiating system shutdown (Deep Sleep)...");
    }

    // 0. Lưu toàn bộ dữ liệu còn nằm trong bộ đệm RAM 60s xuống Flash trước khi ngủ sâu
    storageManager.flushRamBuffer();

    // 1. Hiển thị màn hình thông báo tắt nguồn
    displayManager.showShutdownScreen();
    delay(1000);

    // 2. Tắt màn hình LCD & đèn nền triệt để
    displayManager.sleep();

    // 3. Đưa chip cảm ứng FT6336 vào trạng thái ngắt / reset để không tiêu thụ điện
    if (TOUCH_PIN_RST >= 0) {
        pinMode(TOUCH_PIN_RST, OUTPUT);
        digitalWrite(TOUCH_PIN_RST, LOW);
    }

    // 4. Tắt bộ giải mã âm thanh & dừng BLE Advertising
    audioAlarm.stop();
    bleManager.stop();

    // 5. Cấu hình đánh thức từ Deep Sleep bằng nút BOOT (GPIO 0)
    pinMode(BTN_BOOT_PIN, INPUT_PULLUP);
    esp_sleep_enable_ext0_wakeup(GPIO_NUM_0, 0); // Kéo LOW khi nhấn nút BOOT để khởi động lại

    if (Serial) {
        Serial.println("[POWER] Peripherals offline. Entering ESP32-S3 Deep Sleep.");
        Serial.println("[POWER] Press BOOT button (GPIO 0) to wake up.");
        Serial.println("[POWER] ==========================================\n");
        Serial.flush();
    }

    // 6. Đi vào chế độ ngủ sâu
    esp_deep_sleep_start();
}

// =============================================================================
// XỬ LÝ CỬ CHỈ CẢM ỨNG VUỐT & CHẠM MÀN HÌNH (TOUCH GESTURE & WAKE-ON-TOUCH)
// =============================================================================
void handleTouchGestures() {
    // 1. Nếu màn hình đang ngủ -> Chỉ quét chạm đánh thức siêu tiết kiệm điện (Wake-on-Touch)
    if (displayManager.isScreenSleeping()) {
        if (touchManager.checkWakeTouch()) {
            wakeScreenOnInteraction();
        }
        return;
    }

    // 2. Màn hình đang thức -> Giải mã cử chỉ vuốt & chạm mượt mà
    TouchGesture gesture = touchManager.detectGesture();

    // Giữ sáng màn hình khi ngón tay đang đặt hoặc rê trên mặt kính
    if (touchManager.isTouching()) {
        wakeScreenOnInteraction();
    }

    if (gesture == TouchGesture::NONE) return;

    wakeScreenOnInteraction();

    if (gesture == TouchGesture::TAP) {
        int16_t tapX = 0, tapY = 0;
        touchManager.getLastTapPoint(&tapX, &tapY);

        // 1. Màn hình Cảnh báo nguy kịch -> Chạm để tạm dừng còi 120 s (kêu lại nếu nặng hơn hoặc hết giờ)
        if (displayManager.getScreenMode() == ScreenMode::CRITICAL_ALERT) {
            if (Serial) Serial.printf("[TOUCH] Xác nhận im còi 120s tại (%d, %d)\n", tapX, tapY);
            alertFilter.acknowledge(millis());
            displayManager.acknowledgeCriticalAlert();
            audioAlarm.stop();
            forceUiRefresh = true;
            return;
        }

        // 2. Màn hình Lịch sử đo số (ScreenMode::HISTORY_LOG) -> Hỗ trợ chạm để cuộn trang
        if (displayManager.getScreenMode() == ScreenMode::HISTORY_LOG) {
            StorageStats stats = storageManager.getStats();
            bool changed = false;

            if (tapY >= 190) {
                if (tapX < 160) {
                    historyScrollOffset = (historyScrollOffset >= 4) ? (historyScrollOffset - 4) : 0;
                    changed = true;
                } else if (stats.totalRecords > 4 && historyScrollOffset + 4 < stats.totalRecords) {
                    historyScrollOffset += 4;
                    changed = true;
                }
            } else if (tapY >= 40) {
                if (stats.totalRecords > 4) {
                    historyScrollOffset = (historyScrollOffset + 4 < stats.totalRecords) ? (historyScrollOffset + 4) : 0;
                    changed = true;
                }
            }

            if (changed) {
                historyCacheDirty = true;
                forceUiRefresh = true;
                if (Serial) {
                    Serial.printf("[TOUCH] Tap cuộn lịch sử tại (%d, %d) -> offset = %u\n",
                                  tapX, tapY, static_cast<unsigned>(historyScrollOffset));
                }
                return;
            }
        }

        if (Serial) Serial.printf("[TOUCH] Chạm tại (%d, %d)\n", tapX, tapY);

    } else if (gesture == TouchGesture::SWIPE_LEFT) {
        if (displayManager.getScreenMode() == ScreenMode::CRITICAL_ALERT) {
            alertFilter.acknowledge(millis());
            audioAlarm.stop();
        }
        displayManager.nextScreen();
        historyCacheDirty = true;
        forceUiRefresh = true;
        if (Serial) Serial.printf("[TOUCH] Vuốt sang trái -> Chuyển màn hình: %d\n", static_cast<int>(displayManager.getScreenMode()));

    } else if (gesture == TouchGesture::SWIPE_RIGHT) {
        if (displayManager.getScreenMode() == ScreenMode::CRITICAL_ALERT) {
            alertFilter.acknowledge(millis());
            audioAlarm.stop();
        }
        displayManager.prevScreen();
        historyCacheDirty = true;
        forceUiRefresh = true;
        if (Serial) Serial.printf("[TOUCH] Vuốt sang phải -> Chuyển màn hình: %d\n", static_cast<int>(displayManager.getScreenMode()));

    } else if (gesture == TouchGesture::SWIPE_UP) {
        if (displayManager.getScreenMode() == ScreenMode::HISTORY_LOG) {
            StorageStats stats = storageManager.getStats();
            if (stats.totalRecords > 4 && historyScrollOffset + 4 < stats.totalRecords) {
                historyScrollOffset += 4;
                historyCacheDirty = true;
                forceUiRefresh = true;
            }
        }

    } else if (gesture == TouchGesture::SWIPE_DOWN) {
        if (displayManager.getScreenMode() == ScreenMode::HISTORY_LOG) {
            historyScrollOffset = (historyScrollOffset >= 4) ? (historyScrollOffset - 4) : 0;
            historyCacheDirty = true;
            forceUiRefresh = true;
        }
    }
}

// =============================================================================
// XỬ LÝ NÚT BẤM & QUẢN LÝ NGỦ MÀN HÌNH TỰ ĐỘNG KHI KHÔNG CHẠM TAY
// =============================================================================
void handleNavigationControls() {
    unsigned long now = millis();

    // 1. Xử lý nút BOOT (GPIO 0):
    //    - Đang tắt màn hình + nhấn ngắn: Đánh thức màn hình
    //    - Đang bật màn hình + nhấn ngắn (<1.5s): Đổi màn hình kế tiếp
    //    - Nhấn giữ >= 2.5s: TẮT NGUỒN HẲN (Deep Sleep)
    static uint32_t bootPressStartTime = 0;
    static bool bootHandledLongPress = false;

    bool bootDown = (digitalRead(BTN_BOOT_PIN) == LOW);
    if (bootDown) {
        lastSystemActiveTime = now;
        if (bootPressStartTime == 0) {
            bootPressStartTime = now;
            bootHandledLongPress = false;
        } else if (!bootHandledLongPress && (now - bootPressStartTime >= BOOT_POWER_OFF_HOLD_MS)) {
            bootHandledLongPress = true;
            if (Serial) Serial.println("[BUTTON] BOOT button held for 2.5s -> Triggering Power Down...");
            powerDownSystem();
            return;
        }
    } else if (bootPressStartTime > 0) {
        if (!bootHandledLongPress && (now - bootPressStartTime >= 50)) {
            if (displayManager.isScreenSleeping()) {
                wakeScreenOnInteraction();
            } else {
                wakeScreenOnInteraction();
                if (displayManager.getScreenMode() == ScreenMode::CRITICAL_ALERT) {
                    alertFilter.acknowledge(now);
                    audioAlarm.stop();
                }
                displayManager.nextScreen();
                historyCacheDirty = true;
                forceUiRefresh = true;
                if (Serial) Serial.printf("[BUTTON] BOOT pressed -> Next screen: %d\n", static_cast<int>(displayManager.getScreenMode()));
            }
        }
        bootPressStartTime = 0;
        bootHandledLongPress = false;
    }

    // 2. Nút đổi trang phụ (nếu chân cấu hình hợp lệ >= 0)
    if (BTN_PAGE_PIN >= 0 && digitalRead(BTN_PAGE_PIN) == LOW && (now - lastButtonPressTime >= BTN_DEBOUNCE_MS)) {
        lastButtonPressTime = now;
        if (displayManager.isScreenSleeping()) {
            wakeScreenOnInteraction();
        } else {
            wakeScreenOnInteraction();
            displayManager.nextScreen();
            historyCacheDirty = true;
            forceUiRefresh = true;
        }
    }

    // 3. Tự động Giảm sáng (10s) -> Ngủ màn hình (15s) khi không có ngón tay chạm vào mặt kính
    //    (Ngoại trừ khi đang có Cảnh báo nguy kịch EWS >= 3 chưa xác nhận)
    bool activeEmergency = (displayManager.getScreenMode() == ScreenMode::CRITICAL_ALERT &&
                            !displayManager.isCriticalSilenced());
    if (activeEmergency) {
        lastTouchTime = now;
    } else if (!displayManager.isScreenSleeping()) {
        unsigned long touchIdleMs = now - lastTouchTime;
        if (SCREEN_SLEEP_TIMEOUT_MS > 0 && touchIdleMs >= SCREEN_SLEEP_TIMEOUT_MS) {
            displayManager.enterScreenSleep();
            sensorManager.setScreenAwake(false);
            if (Serial) {
                Serial.println("[POWER] Không chạm màn hình 15s -> Màn hình vào trạng thái NGỦ (Cảm biến & BLE vẫn hoạt động bình thường).");
            }
        } else if (SCREEN_DIM_TIMEOUT_MS > 0 && !displayManager.isScreenDimmed() && touchIdleMs >= SCREEN_DIM_TIMEOUT_MS) {
            displayManager.dimScreen();
        }
    }

    // 4. Tự động tắt nguồn Deep Sleep sau 5 phút nếu hoàn toàn không đeo, không chạm, không sạc & không kết nối BLE
    if (AUTO_POWER_OFF_TIMEOUT_MS > 0 && (now - lastSystemActiveTime >= AUTO_POWER_OFF_TIMEOUT_MS)) {
        if (Serial) Serial.println("[AUTO-SLEEP] Inactivity timeout reached (5 minutes completely idle). Powering down...");
        powerDownSystem();
    }
}

// =============================================================================
// THIẾT LẬP HỆ THỐNG (SYSTEM SETUP)
// =============================================================================
void setup() {
    // 0. Hạ xung nhịp CPU xuống 80MHz ngay từ đầu để giảm >50% tiêu thụ điện năng MCU
    //    Vẫn giữ nguyên APB Clock 80MHz giúp BLE, SPI 40MHz, I2C và USB hoạt động ổn định 100%
    setCpuFrequencyMhz(CPU_FREQ_MHZ);

    // QUAN TRỌNG TRÊN ESP32-S3 USB-Serial-JTAG (HWCDC):
    // 1. Mở rộng bộ đệm TX lên 1024 bytes trước khi gọi Serial.begin().
    // 2. Đặt TxTimeout = 2ms (TUYỆT ĐỐI KHÔNG đặt = 0 vì HWCDC::write() trong Arduino Core 2.0.17
    //    có lỗi tràn ngược số nguyên không dấu: `uint32_t tries = tx_timeout_ms; tries--;`
    //    khiến 0 - 1 = 4294967295 -> đứng máy vĩnh viễn 49.7 ngày ngay khi nạp code xong!).
    Serial.setTxBufferSize(1024);
    Serial.begin(115200);
    Serial.setTxTimeoutMs(2);
    delay(100);

    Serial.println("\n=======================================================");
    Serial.println("  VITALCARE NODE - IoMT Bedside & Wearable Monitor     ");
    Serial.printf("  ESP32-S3 Ultra-Low-Power Mode (CPU: %u MHz)          \n", getCpuFrequencyMhz());
    Serial.println("=======================================================");

    // 1. Cấu hình các chân nút bấm chuyển trang dự phòng
    if (BTN_PAGE_PIN >= 0) {
        pinMode(BTN_PAGE_PIN, INPUT_PULLUP);
    }
    pinMode(BTN_BOOT_PIN, INPUT_PULLUP);

    // 2. Khởi tạo màn hình TFT LovyanGFX & hiển thị ngay giao diện đầy đủ (không để khung trống lúc boot)
    if (displayManager.begin()) {
        SensorData bootData{};
        StorageStats bootStats{};
        EWSResult bootEws = EWSEngine::evaluate(0, 0, 0.0f, false);
        displayManager.update(DateTime(F(__DATE__), F(__TIME__)), bootData, bootEws, bootStats, nullptr, 0, 0, nullptr, 0);
        Serial.println("[INIT] DisplayManager: TFT 320x240 initialized via SPI.");
    } else {
        Serial.println("[ERR]  DisplayManager: Initialization failed!");
    }

    // 3. Khởi tạo cảm ứng FT6336 trước (thực hiện Reset phần cứng GPIO 18 trước khi quét bus)
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_FREQUENCY_HZ);
    Wire.setTimeOut(20);
    touchManager.begin(&Wire);

    // 4. Khởi tạo các cảm biến y tế (MAX30205, SEN-15219, RTC DS3231, Smart Battery Fuel-Gauge)
    if (sensorManager.begin()) {
        Serial.println("[INIT] SensorManager: I2C medical peripherals & Smart Fuel-Gauge online.");
    } else {
        Serial.println("[WARN] SensorManager: Peripheral initialization warning.");
    }
    sensorManager.setScreenAwake(true);

    // 5. Khởi tạo hệ thống lưu trữ Segment CSV #v3 + Đệm RAM 60s
    if (storageManager.begin(true)) {
        Serial.println("[INIT] StorageManager: Segment CSV #v3 & 60s RAM Buffer ready.");
    } else {
        Serial.println("[WARN] StorageManager: LittleFS mount warning.");
    }

    // 6. Khởi tạo Bluetooth Low Energy chuẩn BLE_PROTOCOL.md v2 (MTU=185, 0 dBm)
    bleManager.setStorageManager(&storageManager);
    bleManager.setTimeSyncCallback([](uint32_t epochUtc, int16_t tzMinutes) {
        sensorManager.setTimeUtc(epochUtc, tzMinutes);
        forceUiRefresh = true;
    });
    bleManager.setTempOffsetCallback([](int16_t offsetX100) {
        if (offsetX100 == BLE_TEMP_INVALID_VALUE) {
            sensorManager.resetBodyTempOffset();
            if (Serial) Serial.println("[TEMP] Offset reset to default (2.20 C).");
        } else {
            float off = offsetX100 / 100.0f;
            bool ok = sensorManager.setBodyTempOffset(off);
            if (Serial) Serial.printf("[TEMP] SET_TEMP_OFFSET %.2f C -> %s\n", off, ok ? "OK" : "REJECTED (0..8C)");
        }
        forceUiRefresh = true;
    });
    bleManager.setTempCalibrateCallback([](int16_t referenceX100) {
        float refC = referenceX100 / 100.0f;
        bool ok = sensorManager.calibrateBodyTemp(refC);
        if (Serial) {
            Serial.printf("[TEMP] CALIBRATE_TEMP ref=%.2f C -> %s (offset=%.2f C)\n",
                          refC, ok ? "OK" : "REJECTED (not stable or out of 0..8C)",
                          sensorManager.getBodyTemp().offsetC);
        }
        forceUiRefresh = true;
    });
    if (bleManager.begin()) {
        Serial.printf("[INIT] BleManager: '%s' online (BLE_PROTOCOL.md v%u, 0 dBm).\n",
                      bleManager.getDeviceName(), BLE_PROTOCOL_VERSION);
    } else {
        Serial.println("[ERR]  BleManager: BLE init failed!");
    }

    // 7. Khởi tạo còi báo động khẩn cấp SOS (mặc định ngủ Standby tiết kiệm ~9mA)
    audioAlarm.begin();

    unsigned long now = millis();
    lastTouchTime        = now;
    lastSystemActiveTime = now;
    csvWindow.reset(now);
    csvWindow.lastSampleMs = now;
    forceUiRefresh       = true;
    Serial.println("[OK] System Ready. RAW Sensors (StickS3 algo), CSV #v3 & BLE Protocol v2 active.\n");
}


// =============================================================================
// ĐỌC LỆNH SERIAL PHI CHẶN (100% NON-BLOCKING, KHÔNG BỊ TREO 1000ms DO Stream::_timeout)
// =============================================================================
static void pollSerialTimeCommandNonBlocking() {
    static char   rxBuf[64];
    static size_t rxLen = 0;

    while (Serial && Serial.available() > 0) {
        char c = static_cast<char>(Serial.read());
        if (c == '\r' || c == '\n') {
            if (rxLen > 0) {
                rxBuf[rxLen] = '\0';
                rxLen = 0;

                String line(rxBuf);
                line.trim();
                if (line.startsWith("TIME ") || line.startsWith("time ")) {
                    String arg = line.substring(5);
                    arg.trim();
                    int y, m, d, hh, mm, ss;
                    if (sscanf(arg.c_str(), "%d-%d-%d %d:%d:%d", &y, &m, &d, &hh, &mm, &ss) == 6 ||
                        sscanf(arg.c_str(), "%d/%d/%d %d:%d:%d", &d, &m, &y, &hh, &mm, &ss) == 6) {
                        DateTime dt(y, m, d, hh, mm, ss);
                        sensorManager.setTime(dt.unixtime());
                        Serial.printf("[SERIAL-CMD] Set local date/time: %04d-%02d-%02d %02d:%02d:%02d\n", y, m, d, hh, mm, ss);
                    } else if (sscanf(arg.c_str(), "%d:%d:%d", &hh, &mm, &ss) >= 2) {
                        if (sscanf(arg.c_str(), "%d:%d:%d", &hh, &mm, &ss) < 3) ss = 0;
                        DateTime cur = sensorManager.getCurrentTime();
                        int curY = (cur.year() >= 2024 && cur.year() <= 2035) ? cur.year() : 2026;
                        int curM = (cur.month() >= 1 && cur.month() <= 12) ? cur.month() : 10;
                        int curD = (cur.day() >= 1 && cur.day() <= 31) ? cur.day() : 27;
                        DateTime dt(curY, curM, curD, hh, mm, ss);
                        sensorManager.setTime(dt.unixtime());
                        Serial.printf("[SERIAL-CMD] Set local time: %02d:%02d:%02d on %04d-%02d-%02d\n", hh, mm, ss, curY, curM, curD);
                    } else if (arg.length() >= 10 && arg[0] >= '0' && arg[0] <= '9') {
                        uint32_t ut = strtoul(arg.c_str(), nullptr, 10);
                        if (ut >= 1700000000UL && ut <= 2200000000UL) {
                            sensorManager.setTimeUtc(ut, sensorManager.getTzMinutes());
                            Serial.printf("[SERIAL-CMD] UTC Unix timestamp set: %u\n", ut);
                        }
                    }
                    forceUiRefresh = true;
                } else if (line.startsWith("ALERT") || line.startsWith("alert")) {
#ifdef VC_ENABLE_DEMO_ALERT
                    // ALERT [spo2] [nhịp tim] [giây] -> số giả lập (mặc định 85%, 128 bpm, 90 giây); ALERT OFF để tắt
                    // Chỉ biên dịch trong bản debug (-D VC_ENABLE_DEMO_ALERT=1) và KHÔNG ghi vào CSV Flash.
                    String arg = line.substring(5);
                    arg.trim();
                    if (arg.equalsIgnoreCase("OFF")) {
                        demoUntilMs = 0;
                        alertFilter.reset();
                        csvWindow.reset(millis());
                        Serial.println("[DEMO] Alert demo stopped: back to measured values (CSV kept clean).");
                    } else {
                        int spo2 = 85, hr = 128, seconds = 90;
                        sscanf(arg.c_str(), "%d %d %d", &spo2, &hr, &seconds);
                        demoSpO2      = constrain(spo2, 50, 100);
                        demoHeartRate = constrain(hr, 20, 250);
                        seconds       = constrain(seconds, 5, 600);
                        demoUntilMs   = millis() + static_cast<unsigned long>(seconds) * 1000UL;
                        if (demoUntilMs == 0) demoUntilMs = 1;
                        csvWindow.reset(millis());
                        Serial.printf("[DEMO] Alert demo ON for %d s: SpO2 %d%%, HR %d bpm (simulated, status DEMO_MODE=0x20, excluded from CSV).\n",
                                      seconds, demoSpO2, demoHeartRate);
                    }
                    forceUiRefresh = true;
#else
                    Serial.println("[SERIAL-CMD] ALERT disabled in release build (use env:esp32-s3-devkitc-1-debug).");
#endif
                } else if (line.startsWith("CAL ") || line.startsWith("cal ")) {
                    float refC = line.substring(4).toFloat();
                    bool ok = sensorManager.calibrateBodyTemp(refC);
                    Serial.printf("[SERIAL-CMD] CALIBRATE_TEMP %.2f C -> %s (offset=%.2f C)\n",
                                  refC, ok ? "OK" : "REJECTED (wait until Stable)",
                                  sensorManager.getBodyTemp().offsetC);
                    forceUiRefresh = true;
                } else if (line.startsWith("OFFSET ") || line.startsWith("offset ")) {
                    String arg = line.substring(7);
                    arg.trim();
                    if (arg.equalsIgnoreCase("RESET")) {
                        sensorManager.resetBodyTempOffset();
                        Serial.println("[SERIAL-CMD] Temp offset reset to default 2.20 C.");
                    } else {
                        float off = arg.toFloat();
                        bool ok = sensorManager.setBodyTempOffset(off);
                        Serial.printf("[SERIAL-CMD] SET_TEMP_OFFSET %.2f C -> %s\n",
                                      off, ok ? "OK" : "REJECTED (range 0..8C)");
                    }
                    forceUiRefresh = true;
                }
            }
        } else if (rxLen < sizeof(rxBuf) - 1) {
            rxBuf[rxLen++] = c;
        } else {
            rxLen = 0; // Tràn bộ đệm rác -> xóa an toàn
        }
    }
}

// =============================================================================
// VÒNG LẶP ĐIỀU PHỐI CHÍNH (MAIN DISPATCH LOOP - POWER OPTIMIZED)
// =============================================================================
void loop() {
    // 0. Nhận lệnh đồng bộ thời gian từ Serial USB CDC hoàn toàn phi chặn (0ms)
    pollSerialTimeCommandNonBlocking();

    // 0b. Nhịp nhảy giây đồng hồ thời gian thực siêu mượt (<20ms jitter, đúng mỗi 1.00s):
    //     Tách biệt hoàn toàn khỏi chu kỳ đọc cảm biến/BLE để đồng hồ luôn nhảy đều từng giây 49 -> 50 -> 51 -> 52
    static time_t lastClockUtcSec = 0;
    if (!displayManager.isScreenSleeping()) {
        time_t curUtcSec = time(nullptr);
        if (curUtcSec != lastClockUtcSec) {
            lastClockUtcSec = curUtcSec;
            displayManager.tickClock(sensorManager.getCurrentTime());
        }
    }

    // 1. Luôn duy trì đọc cảm biến quang học & đo pin nền (kể cả khi màn hình đang ngủ)
    sensorManager.update();

    // 2. Quét cảm ứng (mượt khi màn hình sáng; chế độ Wake-on-Touch siêu nhẹ khi màn hình ngủ)
    handleTouchGestures();

    // 3. Quét nút bấm vật lý & điều phối Tự động ngủ màn hình (15s) / Deep Sleep (5 phút)
    handleNavigationControls();

    // 4. Luôn duy trì kết nối & máy trạng thái truyền Segment CSV #v3 chạy nền
    bleManager.update();

    // 4b. Cập nhật phát còi báo động khẩn cấp SOS (do AlertFilter điều phối 8s/15s/120s)
    audioAlarm.update(alertFilter.isSoundOn(), false);

    // 5. Chu kỳ thu thập sinh hiệu THÔ, tích lũy cửa sổ CSV 10s (1 Hz), bắn BLE & cập nhật UI:
    //    - Luôn dùng nhịp 500ms (chống trôi pha khi ngủ; màn hình ngủ bỏ qua vẽ SPI nên không tốn pin)
    unsigned long currentMillis = millis();
    uint32_t processInterval = displayManager.isScreenSleeping() ? (bleManager.isConnected() ? 250UL : 500UL) : UI_UPDATE_INTERVAL_MS;

    if (forceUiRefresh || (currentMillis - lastSampleTime >= processInterval)) {
        if (forceUiRefresh || (currentMillis - lastSampleTime >= processInterval * 2UL)) {
            lastSampleTime = currentMillis;
        } else {
            lastSampleTime += processInterval;
        }
        forceUiRefresh = false;

        // Lấy snapshot dữ liệu sinh tồn THÔ và thời gian địa phương
        SensorData vitalData = sensorManager.getLatestData();
        bool isDemo = false;
#ifdef VC_ENABLE_DEMO_ALERT
        if (demoAlertActive()) {
            // Số giả lập cho chế độ demo ALERT (debug only): KHÔNG ghi vào CSV Flash
            isDemo                   = true;
            vitalData.bioValid       = true;
            vitalData.rawHeartRate   = static_cast<uint16_t>(demoHeartRate);
            vitalData.rawSpO2        = static_cast<uint8_t>(demoSpO2);
            vitalData.rawConfidence  = 95;
            vitalData.fingerStatus   = BIO_VALID_STATUS;
            vitalData.fingerDetected = true;
            vitalData.heartRateValid = true;
            vitalData.spo2Valid      = true;
            vitalData.heartRate      = demoHeartRate;
            vitalData.spO2           = demoSpO2;
            vitalData.confidence     = 95;
        }
#endif
        DateTime now = sensorManager.getCurrentTime();
        bool skinWorn        = (vitalData.skinTempValid && vitalData.bodyTemp.state != BodyTempState::NotWorn);
        bool patientDetected = (vitalData.fingerDetected || skinWorn);
        bool justDetached    = (wasPatientDetected && !patientDetected);

        // Chống Deep Sleep khi đang đeo, đang kết nối BLE hoặc đang cắm sạc
        if (patientDetected || bleManager.isConnected() || vitalData.battery.isCharging) {
            lastSystemActiveTime = currentMillis;
        }

        // Đánh giá điểm cảnh báo sớm (dựa trên NEWS2 — 3 chỉ số) qua bộ lọc thời gian AlertFilter (8s/15s/120s)
        EWSResult ews = alertFilter.update(currentMillis, vitalData);

        // Đồng bộ trạng thái im còi (nếu hết hạn 120 s hoặc nặng thêm -> mở lại CRITICAL_ALERT)
        if (ews.level == AlertLevel::CRITICAL && !ews.silenced) {
            displayManager.resetCriticalSilence();
            if (displayManager.isScreenSleeping()) {
                wakeScreenOnInteraction();
            }
        }

        // --- A. TÍCH LŨY CỬA SỐ TRUNG BÌNH 10 GIÂY (LẤY MẪU 1 Hz GIỐNG LogService STICKS3) ---
        // Bỏ qua hoàn toàn khi isDemo == true để không bao giờ ghi số giả lập vào CSV trên Flash.
        if (!isDemo) {
            if (ews.level == AlertLevel::CRITICAL) {
                csvWindow.hadAlert = true;
            }
            if (currentMillis - csvWindow.lastSampleMs >= CSV_SAMPLE_INTERVAL_MS) {
                csvWindow.lastSampleMs = (currentMillis - csvWindow.lastSampleMs >= CSV_SAMPLE_INTERVAL_MS * 2UL)
                                             ? currentMillis
                                             : (csvWindow.lastSampleMs + CSV_SAMPLE_INTERVAL_MS);

                if (vitalData.skinTempValid) {
                    csvWindow.skinSum += vitalData.rawSkinTemp;
                    csvWindow.skinCount++;
                }
                if (vitalData.heartRateValid) {
                    csvWindow.hrSum   += static_cast<uint32_t>(vitalData.rawHeartRate);
                    csvWindow.confSum += static_cast<uint32_t>(vitalData.rawConfidence);
                    csvWindow.hrCount++;
                }
                if (vitalData.spo2Valid) {
                    csvWindow.spo2Sum += static_cast<uint32_t>(vitalData.rawSpO2);
                    csvWindow.spo2Count++;
                }
                if (ews.score > csvWindow.maxEwsScore) {
                    csvWindow.maxEwsScore = static_cast<uint8_t>(ews.score);
                }
                if (static_cast<uint8_t>(ews.level) > csvWindow.maxAlertLevel) {
                    csvWindow.maxAlertLevel = static_cast<uint8_t>(ews.level);
                }
            }
        }

        // Chốt sổ mỗi 10 giây (CSV_WINDOW_INTERVAL_MS = 10000ms) -> CSV #v3
        // KAN-171: Ghi bản ghi cho MỌI cửa sổ 10 giây (kể cả khi không đeo hoặc lỗi cảm biến, kèm cờ chất lượng)
        // để khớp thiết bị A và mục 4.6 đặc tả; chỉ bỏ qua khi đang ở chế độ demo ALERT (!isDemo).
        if (currentMillis - csvWindow.windowStartMs >= CSV_WINDOW_INTERVAL_MS) {
            if (!isDemo) {
                CsvRecord rec{};
                rec.ts = sensorManager.getRecordTimestamp();

                uint8_t rFlags = 0;
                if (!sensorManager.isTimeValid()) {
                    rFlags |= BleSampleFlags::TIME_INVALID;
                }
                if (csvWindow.skinCount > 0) {
                    rec.t100 = static_cast<int16_t>(lroundf((csvWindow.skinSum / csvWindow.skinCount) * 100.0f));
                    if (vitalData.bodyTemp.hasEstimate()) {
                        rec.tb100 = static_cast<int16_t>(lroundf(vitalData.bodyTemp.bodyC * 100.0f));
                    }
                    rFlags |= computeTemperatureFlags(true, vitalData.bodyTemp);
                } else {
                    // Toàn bộ cửa sổ 10s lỗi đọc MAX30205: t100 = 0, tb100 = 0, TEMP_INVALID (0x02) + TEMP_UNSTABLE (0x40)
                    BodyTempInfo errTemp = vitalData.bodyTemp;
                    errTemp.state = BodyTempState::Unavailable;
                    rFlags |= computeTemperatureFlags(false, errTemp);
                }

                if (csvWindow.hrCount > 0) {
                    rec.hr   = static_cast<uint16_t>((csvWindow.hrSum + (csvWindow.hrCount / 2)) / csvWindow.hrCount);
                    rec.conf = static_cast<uint8_t>(constrain(
                        static_cast<int>((csvWindow.confSum + (csvWindow.hrCount / 2)) / csvWindow.hrCount), 0, 100));
                } else {
                    rFlags |= BleSampleFlags::BIO_INVALID;
                }

                if (csvWindow.spo2Count > 0) {
                    rec.spo2 = static_cast<uint8_t>(constrain(
                        static_cast<int>((csvWindow.spo2Sum + (csvWindow.spo2Count / 2)) / csvWindow.spo2Count), 1, 100));
                } else {
                    rFlags |= BleSampleFlags::SPO2_INVALID;
                }

                if (csvWindow.hadAlert) {
                    rFlags |= BleSampleFlags::ALERT; // Chỉ bật khi CRITICAL
                }

                rec.flags      = rFlags;
                rec.ewsScore   = csvWindow.maxEwsScore;
                rec.alertLevel = csvWindow.maxAlertLevel;

                bool urgentFlush = csvWindow.hadAlert;
                if (storageManager.appendCsvRecord(rec, sensorManager.getTzMinutes(), urgentFlush)) {
                    historyCacheDirty = true;
                }
            }
            unsigned long nextWinStart = (currentMillis - csvWindow.windowStartMs >= CSV_WINDOW_INTERVAL_MS * 2UL)
                                             ? currentMillis
                                             : (csvWindow.windowStartMs + CSV_WINDOW_INTERVAL_MS);
            csvWindow.reset(nextWinStart);
        }

        // Nếu người dùng vừa tháo thiết bị khỏi cổ tay -> Đẩy ngay bộ đệm RAM xuống Flash để bảo toàn phiên đo
        if (justDetached) {
            storageManager.flushRamBuffer();
        }
        wasPatientDetected = patientDetected;

        // --- B. ĐỒNG BỘ TRẠNG THÁI `status` (19B) & STREAM `live` (16B, 1Hz) QUA BLE ---
        StorageStats stats = storageManager.getStats(); // O(1) từ RAM cache, 0 đọc Flash
        bool bleConn       = bleManager.isConnected();
        bool justConnected = bleManager.checkAndClearJustConnected();
        static bool wasDemoMode = false;
        bool demoChanged   = (isDemo != wasDemoMode);
        wasDemoMode        = isDemo;

        displayManager.setBleStatus(bleConn, bleManager.isSyncing());
        displayManager.setDemoMode(isDemo);
        if (demoChanged && isDemo && displayManager.isScreenSleeping()) {
            wakeScreenOnInteraction(); // Đánh thức màn hình để hiện ngay nhãn DEMO
        }

        // Gửi `status` TRƯỚC `live` và ép notify khi DEMO_MODE đổi trạng thái (KAN-172),
        // đảm bảo app luôn nhận cờ 0x20 DEMO_MODE trước gói `live` giả lập đầu tiên.
        BleStatusPacket statusPkt = buildBleStatusPacket(vitalData, stats, isDemo);
        bleManager.updateStatusPacket(statusPkt, justConnected || demoChanged);

        // Gửi gói `live` 16 bytes đúng nhịp 1.00 Hz (bù pha chống trôi để đạt 60 ± 1 gói/phút theo ST-DEV-010)
        bool liveDue = (currentMillis - lastBleLiveTime >= BLE_LIVE_INTERVAL_MS);
        if (justConnected || justDetached || liveDue) {
            if (justConnected || justDetached || (currentMillis - lastBleLiveTime >= BLE_LIVE_INTERVAL_MS * 2UL)) {
                lastBleLiveTime = currentMillis;
            } else {
                lastBleLiveTime += BLE_LIVE_INTERVAL_MS;
            }
            BleLivePacket livePkt = buildBleLivePacket(vitalData, ews, bleLiveSeq++);
            bleManager.sendLivePacket(livePkt);
        }

        // --- C. CHỈ VẼ MÀN HÌNH SPI KHI MÀN HÌNH ĐANG BẬT ---
        if (!displayManager.isScreenSleeping()) {
            ScreenMode mode = displayManager.getScreenMode();

            if (historyCacheDirty && (mode == ScreenMode::HISTORY_LOG || mode == ScreenMode::TREND_CHART)) {
                recentRecordsCount = storageManager.getRecentRecords(recentRecordsBuffer, 4, historyScrollOffset);
                trendRecordsCount  = storageManager.getRecentRecords(trendRecordsBuffer, 16, 0);
                historyCacheDirty  = false;
            }

            displayManager.update(now, vitalData, ews, stats,
                                  recentRecordsBuffer, recentRecordsCount, historyScrollOffset,
                                  trendRecordsBuffer, trendRecordsCount);
        }

        // Xuất log chẩn đoán Serial mỗi 2 giây (chỉ format chuỗi khi có cổng USB Serial đang mở)
        if (Serial && (currentMillis - lastSerialLogTime >= 2000)) {
            lastSerialLogTime = currentMillis;
            const char* scrState = displayManager.isScreenSleeping() ? "SLEEP" :
                                   (displayManager.isScreenDimmed()  ? "DIM"   : "ON");
            const char* bleState = !bleConn               ? "--"   :
                                   bleManager.isSyncing() ? "SYNC" : "LIVE";
            const bioData& rawBio = sensorManager.getLastBioData();
            const char* tState = (vitalData.bodyTemp.state == BodyTempState::Stable)      ? "stable" :
                                 (vitalData.bodyTemp.state == BodyTempState::Stabilizing) ? "stab"   :
                                 (vitalData.bodyTemp.state == BodyTempState::Measuring)   ? "meas"   :
                                 (vitalData.bodyTemp.state == BodyTempState::NotWorn)     ? "unworn" : "err";
            Serial.printf("[%02d:%02d:%02d]%s HR:%3d | SpO2:%3d%% | Skin:%5.2fC Body:%5.2fC(%s,off=%.2f%s) | BAT:%.2fV(%d%%%s) | EWS:%d | Seg:%u | BLE:%s | LCD:%s | RAW st:%u hr:%u spo2:%u conf:%u fifo:%u\n",
                          now.hour(), now.minute(), now.second(),
                          isDemo ? " [DEMO]" : "",
                          vitalData.heartRate, vitalData.spO2,
                          vitalData.skinTempValid ? vitalData.rawSkinTemp : 0.0f,
                          vitalData.bodyTemp.hasEstimate() ? vitalData.bodyTemp.bodyC : 0.0f,
                          tState,
                          vitalData.bodyTemp.offsetC,
                          vitalData.bodyTemp.calibrated ? ",cal" : "",
                          vitalData.battery.voltage, vitalData.battery.percentage,
                          vitalData.battery.isCharging ? "+" : "",
                          ews.score,
                          static_cast<unsigned>(stats.pendingSegments),
                          bleState,
                          scrState,
                          rawBio.status, rawBio.heartRate, rawBio.oxygen, rawBio.confidence,
                          static_cast<unsigned>(sensorManager.getLastFifoCount()));
        }
    }

    // Nhịp nghỉ thích ứng:
    // - 8ms khi đang truyền Batch Sync CSV #v3 (~18 KB/s qua MTU 185, xong 1 segment 16KB dưới 1 giây)
    // - 50ms khi màn hình ngủ (CPU ở trạng thái WAITI >98% thời gian)
    // - 20ms khi màn hình sáng (mượt cảm ứng vuốt/chạm)
    uint32_t loopDelay = bleManager.isSyncing()            ? 8UL :
                         displayManager.isScreenSleeping() ? MAIN_LOOP_SLEEP_DELAY_MS :
                                                             MAIN_LOOP_DELAY_MS;
    delay(loopDelay);
}
