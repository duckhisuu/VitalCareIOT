#include <Arduino.h>
#include <esp_sleep.h>
#include "config.h"
#include "types.h"
#include "sensors/sensor_manager.h"
#include "algorithms/ews_engine.h"
#include "ui/display_manager.h"
#include "ui/touch_manager.h"
#include "storage/storage_manager.h"
#include "ble/ble_manager.h"

// =============================================================================
// KHỞI TẠO CÁC MODULE KIẾN TRÚC PHÂN TẦNG (LAYERED ARCHITECTURE)
// =============================================================================
SensorManager  sensorManager;
DisplayManager displayManager;
TouchManager   touchManager;
StorageManager storageManager;
BleManager     bleManager;

unsigned long lastSampleTime           = 0;
unsigned long lastStorageSaveTime      = 0;
unsigned long lastButtonPressTime      = 0;
unsigned long lastUserActivityTime     = 0;

// Bộ nhớ đệm đọc lịch sử hiển thị
VitalPacket recentRecordsBuffer[4];
size_t      recentRecordsCount = 0;
size_t      historyScrollOffset = 0;

// =============================================================================
// QUẢN LÝ TẮT NGUỒN TIẾT KIỆM PIN (DEEP SLEEP POWER MANAGEMENT)
// =============================================================================
void powerDownSystem() {
    Serial.println("\n[POWER] ==========================================");
    Serial.println("[POWER] Initiating system shutdown (Deep Sleep)...");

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

    // 4. Dừng BLE Advertising
    bleManager.stop();

    // 5. Cấu hình đánh thức từ Deep Sleep bằng nút BOOT (GPIO 0)
    pinMode(BTN_BOOT_PIN, INPUT_PULLUP);
    esp_sleep_enable_ext0_wakeup(GPIO_NUM_0, 0); // Kéo LOW khi nhấn nút BOOT để khởi động lại

    Serial.println("[POWER] Peripherals offline. Entering ESP32-S3 Deep Sleep.");
    Serial.println("[POWER] Press BOOT button (GPIO 0) to wake up.");
    Serial.println("[POWER] ==========================================\n");
    Serial.flush();

    // 6. Đi vào chế độ ngủ sâu
    esp_deep_sleep_start();
}

// =============================================================================
// XỬ LÝ CỬ CHỈ CẢM ỨNG VUỐT MÀN HÌNH (TOUCH SWIPE GESTURE HANDLER)
// =============================================================================
void handleTouchGestures() {
    TouchGesture gesture = touchManager.detectGesture();
    if (gesture == TouchGesture::NONE) return;

    lastUserActivityTime = millis(); // Cập nhật hoạt động người dùng

    if (gesture == TouchGesture::TAP) {
        int16_t tapX = 0, tapY = 0;
        touchManager.getLastTapPoint(&tapX, &tapY);

        // 1. Kiểm tra nếu đang ở Màn hình Cảnh báo nguy kịch -> Chạm vào nút to [CHẠM ĐỂ TẮT CÒI (XÁC NHẬN)]
        if (displayManager.getScreenMode() == ScreenMode::CRITICAL_ALERT) {
            if (tapX >= 10 && tapX <= 310 && tapY >= 160 && tapY <= 225) {
                Serial.printf("[TOUCH] Xác nhận tắt còi báo động khẩn cấp tại (%d, %d)\n", tapX, tapY);
                displayManager.acknowledgeCriticalAlert();
                return;
            }
        }

        // Bỏ qua chạm ngẫu nhiên (chỉ chuyển màn hình khi người dùng thực hiện thao tác vuốt - swipe)
        Serial.printf("[TOUCH] Chạm tại (%d, %d) - Bỏ qua (Chỉ chuyển màn bằng cử chỉ vuốt).\n", tapX, tapY);

    } else if (gesture == TouchGesture::SWIPE_LEFT) {
        // Vuốt từ phải sang trái (Swipe Left) -> Chuyển sang màn hình kế tiếp (0 -> 1 -> 2 -> 3 -> 0)
        displayManager.nextScreen();
        Serial.printf("[TOUCH] Vuốt sang trái -> Chuyển màn hình: %d\n", static_cast<int>(displayManager.getScreenMode()));

    } else if (gesture == TouchGesture::SWIPE_RIGHT) {
        // Vuốt từ trái sang phải (Swipe Right) -> Quay về màn hình trước đó
        displayManager.prevScreen();
        Serial.printf("[TOUCH] Vuốt sang phải -> Chuyển màn hình: %d\n", static_cast<int>(displayManager.getScreenMode()));

    } else if (gesture == TouchGesture::SWIPE_UP) {
        // Vuốt lên (Swipe Up): Ở Màn hình 3 (Lịch sử & Xu hướng), cuộn xuống xem các bản ghi cũ hơn (+3)
        if (displayManager.getScreenMode() == ScreenMode::HISTORY_TREND) {
            StorageStats stats = storageManager.getStats();
            if (stats.totalRecords > 3) {
                if (historyScrollOffset + 3 < stats.totalRecords) {
                    historyScrollOffset += 3;
                    recentRecordsCount = storageManager.getRecentRecords(recentRecordsBuffer, 3, historyScrollOffset);
                    SensorData vitalData = sensorManager.getLatestData();
                    displayManager.update(sensorManager.getCurrentTime(), vitalData, 
                                          EWSEngine::evaluate(vitalData.heartRate, vitalData.spO2, vitalData.coreTemp, vitalData.fingerDetected),
                                          stats, recentRecordsBuffer, recentRecordsCount, historyScrollOffset);
                    Serial.printf("[TOUCH] Vuốt lên -> Cuộn lịch sử: offset = %u (Trang %u/%u)\n", 
                                  static_cast<unsigned>(historyScrollOffset), 
                                  static_cast<unsigned>((historyScrollOffset / 3) + 1), 
                                  static_cast<unsigned>((stats.totalRecords + 2) / 3));
                }
            }
        }

    } else if (gesture == TouchGesture::SWIPE_DOWN) {
        // Vuốt xuống (Swipe Down): Ở Màn hình 3 (Lịch sử & Xu hướng), cuộn lên xem các bản ghi mới hơn (-3)
        if (displayManager.getScreenMode() == ScreenMode::HISTORY_TREND) {
            if (historyScrollOffset >= 3) {
                historyScrollOffset -= 3;
            } else {
                historyScrollOffset = 0;
            }
            StorageStats stats = storageManager.getStats();
            recentRecordsCount = storageManager.getRecentRecords(recentRecordsBuffer, 3, historyScrollOffset);
            SensorData vitalData = sensorManager.getLatestData();
            displayManager.update(sensorManager.getCurrentTime(), vitalData, 
                                  EWSEngine::evaluate(vitalData.heartRate, vitalData.spO2, vitalData.coreTemp, vitalData.fingerDetected),
                                  stats, recentRecordsBuffer, recentRecordsCount, historyScrollOffset);
            Serial.printf("[TOUCH] Vuốt xuống -> Cuộn lịch sử: offset = %u (Trang %u/%u)\n", 
                          static_cast<unsigned>(historyScrollOffset), 
                          static_cast<unsigned>((historyScrollOffset / 3) + 1), 
                          static_cast<unsigned>((stats.totalRecords + 2) / 3));
        }
    }
}

// =============================================================================
// XỬ LÝ NÚT BẤM DỰ PHÒNG (BOOT / PAGE BUTTONS)
// =============================================================================
void handleNavigationControls() {
    unsigned long now = millis();

    // 1. Xử lý nút BOOT (GPIO 0):
    //    - Nhấn nhả ngắn (<1.5s): Đổi màn hình kế tiếp
    //    - Nhấn giữ >= 2.5s: TẮT NGUỒN (Deep Sleep)
    static uint32_t bootPressStartTime = 0;
    static bool bootHandledLongPress = false;

    bool bootDown = (digitalRead(BTN_BOOT_PIN) == LOW);
    if (bootDown) {
        lastUserActivityTime = now;
        if (bootPressStartTime == 0) {
            bootPressStartTime = now;
            bootHandledLongPress = false;
        } else if (!bootHandledLongPress && (now - bootPressStartTime >= BOOT_POWER_OFF_HOLD_MS)) {
            bootHandledLongPress = true;
            Serial.println("[BUTTON] BOOT button held for 2.5s -> Triggering Power Down...");
            powerDownSystem();
            return;
        }
    } else {
        if (bootPressStartTime > 0) {
            if (!bootHandledLongPress && (now - bootPressStartTime >= 50)) {
                lastUserActivityTime = now;
                displayManager.nextScreen();
                Serial.printf("[BUTTON] BOOT pressed -> Next screen: %d\n", static_cast<int>(displayManager.getScreenMode()));
            }
            bootPressStartTime = 0;
            bootHandledLongPress = false;
        }
    }

    // 2. Nút đổi trang phụ (GPIO 7)
    if (digitalRead(BTN_PAGE_PIN) == LOW && (now - lastButtonPressTime >= BTN_DEBOUNCE_MS)) {
        lastButtonPressTime = now;
        lastUserActivityTime = now;
        displayManager.nextScreen();
        Serial.printf("[BUTTON] Page button pressed -> Next screen: %d\n", static_cast<int>(displayManager.getScreenMode()));
    }

    // 3. Tự động tắt nguồn khi không đeo & không tương tác quá thời gian chờ (5 phút)
    if (AUTO_POWER_OFF_TIMEOUT_MS > 0 && (now - lastUserActivityTime >= AUTO_POWER_OFF_TIMEOUT_MS)) {
        Serial.println("[AUTO-SLEEP] Inactivity timeout reached (5 minutes without user/patient). Powering down...");
        powerDownSystem();
    }
}

// =============================================================================
// THIẾT LẬP HỆ THỐNG (SYSTEM SETUP)
// =============================================================================
void setup() {
    Serial.begin(115200);
    delay(1500);

    Serial.println("\n=======================================================");
    Serial.println("  VITALCARE NODE - IoMT Bedside & Wearable Monitor     ");
    Serial.println("  ESP32-S3 Firmware (BLE Sync, Store & Forward)        ");
    Serial.println("=======================================================");

    // 1. Cấu hình các chân nút bấm chuyển trang dự phòng
    pinMode(BTN_PAGE_PIN, INPUT_PULLUP);
    pinMode(BTN_BOOT_PIN, INPUT_PULLUP);

    // 2. Khởi tạo màn hình TFT LovyanGFX (Thuần túy SPI, hoàn toàn không can thiệp I2C)
    if (displayManager.begin()) {
        Serial.println("[INIT] DisplayManager: TFT 320x240 initialized via SPI.");
    } else {
        Serial.println("[ERR]  DisplayManager: Initialization failed!");
    }

    // 3. Khởi tạo cảm ứng FT6336 trước (thực hiện Reset phần cứng GPIO 18 trước khi quét bus)
    Wire.setPins(I2C_SDA_PIN, I2C_SCL_PIN);
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_FREQUENCY_HZ);
    touchManager.begin(&Wire);

    // 4. Khởi tạo các cảm biến y tế (MAX30205, SEN-15219, RTC DS3231, Battery ADC)
    if (sensorManager.begin()) {
        Serial.println("[INIT] SensorManager: I2C medical peripherals & battery online.");
    } else {
        Serial.println("[WARN] SensorManager: Peripheral initialization warning.");
    }

    // 5. Khởi tạo hệ thống tệp lưu trữ Flash LittleFS với Auto-Purge FIFO
    if (storageManager.begin(true)) {
        Serial.println("[INIT] StorageManager: LittleFS storage ready.");
    } else {
        Serial.println("[WARN] StorageManager: LittleFS mount warning.");
    }

    // 6. Khởi tạo Bluetooth Low Energy (GATT Server cho iOS / nRF Connect)
    bleManager.setStorageManager(&storageManager);
    bleManager.setTimeSyncCallback([](uint32_t unixTime) {
        sensorManager.setTime(unixTime);
    });
    if (bleManager.begin()) {
        Serial.println("[INIT] BleManager: BLE GATT Server online (VitalCare-Node).");
    } else {
        Serial.println("[ERR]  BleManager: BLE init failed!");
    }

    lastUserActivityTime = millis();
    Serial.println("[OK] System Ready. Touch screen navigation & Power management active.\n");
}


// =============================================================================
// VÒNG LẶP ĐIỀU PHỐI CHÍNH (MAIN DISPATCH LOOP)
// =============================================================================
void loop() {
    // 1. Polling tần số cao (~50Hz) để thuật toán quang học khóa nhịp liên tục
    sensorManager.update();

    // 2. Quét cử chỉ cảm ứng vuốt màn hình (an toàn qua Wire I2C, non-blocking)
    handleTouchGestures();

    // 3. Quét nút bấm vật lý dự phòng & Tự động đổi màn hình (Auto-Carousel)
    handleNavigationControls();

    // 4. Xử lý tác vụ nền Bluetooth BLE (tự động kết nối lại, truyền tải lịch sử)
    bleManager.update();

    // 5. Chu kỳ 1Hz (1000ms): Thu thập sinh hiệu, tính EWS và refresh giao diện
    unsigned long currentMillis = millis();
    if (currentMillis - lastSampleTime >= UI_UPDATE_INTERVAL_MS) {
        lastSampleTime = currentMillis;

        // Lấy snapshot dữ liệu sinh tồn và thời gian thực
        SensorData vitalData = sensorManager.getLatestData();
        DateTime now = sensorManager.getCurrentTime();

        // Cập nhật hoạt động người dùng khi bệnh nhân đang đeo thiết bị (chống ngủ ngắt quãng)
        if (vitalData.fingerDetected || vitalData.heartRate > 0) {
            lastUserActivityTime = currentMillis;
        }

        // Đánh giá cảnh báo sớm lâm sàng (Early Warning Score Engine)
        EWSResult ews = EWSEngine::evaluate(vitalData.heartRate, vitalData.spO2, vitalData.coreTemp, vitalData.fingerDetected);

        // Đóng gói gói tin chuẩn nhị phân 10 bytes
        VitalPacket packet = sensorManager.createPacket(vitalData, ews.score, ews.level);

        // Đồng bộ trạng thái Bluetooth lên thanh tiêu đề màn hình
        displayManager.setBleConnected(bleManager.isConnected());

        // Bắn gói tin sinh tồn 10 bytes qua BLE Notify nếu có thiết bị kết nối
        if (bleManager.isConnected()) {
            bleManager.sendLivePacket(packet);
        }

        // Lưu trữ Flash LittleFS thông minh (Chỉ lưu khi phát hiện tiếp xúc bệnh nhân)
        if (vitalData.fingerDetected || vitalData.heartRate > 0) {
            uint32_t saveInterval = (ews.score >= 1) ? STORAGE_INTERVAL_ALERT : STORAGE_INTERVAL_NORMAL;
            if (currentMillis - lastStorageSaveTime >= saveInterval) {
                lastStorageSaveTime = currentMillis;
                storageManager.saveRecord(packet);
            }
        }

        // Đọc thông số lưu trữ Flash LittleFS phục vụ hiển thị
        StorageStats stats = storageManager.getStats();
        recentRecordsCount = storageManager.getRecentRecords(recentRecordsBuffer, 3, historyScrollOffset);

        // Cập nhật giao diện toàn diện với 5 màn hình chuẩn y tế
        displayManager.update(now, vitalData, ews, stats, recentRecordsBuffer, recentRecordsCount, historyScrollOffset);

        // Xuất telemetry giám sát lâm sàng qua cổng nối tiếp (UART/USB CDC)
        Serial.printf("[%02d:%02d:%02d] HR: %3d bpm | SpO2: %3d%% (Raw: %2d%%, Conf: %2d%%) | Temp: %4.1f C | BAT: %.2fV (%d%%%s) | EWS: %d | BLE: %s | Screen: %s\n",
                      now.hour(), now.minute(), now.second(),
                      vitalData.heartRate, vitalData.spO2, vitalData.rawSpO2, vitalData.confidence, vitalData.coreTemp,
                      vitalData.battery.voltage, vitalData.battery.percentage, vitalData.battery.isCharging ? " CHG" : "",
                      ews.score,
                      bleManager.isConnected() ? "ON" : "--",
                      (displayManager.getScreenMode() == ScreenMode::LIVE_DASHBOARD) ? "LIVE" : "HISTORY");
    }

    delay(MAIN_LOOP_DELAY_MS);
}