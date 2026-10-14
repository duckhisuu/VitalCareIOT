#include <Arduino.h>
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
unsigned long lastScreenAutoSwitchTime = 0;

// Bộ nhớ đệm đọc lịch sử hiển thị
VitalPacket recentRecordsBuffer[4];
size_t      recentRecordsCount = 0;

// =============================================================================
// XỬ LÝ CỬ CHỈ CẢM ỨNG VUỐT MÀN HÌNH (TOUCH SWIPE GESTURE HANDLER)
// =============================================================================
void handleTouchGestures() {
    TouchGesture gesture = touchManager.detectGesture();
    if (gesture == TouchGesture::NONE) return;

    lastScreenAutoSwitchTime = millis(); // Hoãn chuyển trang tự động khi có tương tác chạm

    if (gesture == TouchGesture::SWIPE_LEFT) {
        // Vuốt từ phải sang trái (Swipe Left) -> Chuyển sang Màn hình 2 (Lịch sử & Bộ nhớ)
        if (displayManager.getScreenMode() != ScreenMode::HISTORY_STORAGE) {
            displayManager.setScreenMode(ScreenMode::HISTORY_STORAGE);
            Serial.println("[TOUCH] Swipe Left detected -> Switched to History & Storage Screen.");
        }
    } else if (gesture == TouchGesture::SWIPE_RIGHT) {
        // Vuốt từ trái sang phải (Swipe Right) -> Chuyển về Màn hình 1 (Live Vital Dashboard)
        if (displayManager.getScreenMode() != ScreenMode::LIVE_DASHBOARD) {
            displayManager.setScreenMode(ScreenMode::LIVE_DASHBOARD);
            Serial.println("[TOUCH] Swipe Right detected -> Switched to Live Vital Dashboard.");
        }
    } else if (gesture == TouchGesture::TAP) {
        // Chạm nhẹ (Tap) -> Chuyển đổi qua lại giữa 2 màn hình
        displayManager.toggleScreenMode();
        Serial.println("[TOUCH] Screen Tap detected -> Toggled Screen.");
    }
}

// =============================================================================
// XỬ LÝ NÚT BẤM DỰ PHÒNG & TỰ ĐỘNG CHUYỂN TRANG (BUTTON & AUTO CAROUSEL)
// =============================================================================
void handleNavigationControls() {
    unsigned long now = millis();

    // 1. Xử lý nút BOOT (GPIO 0): Nhấn nhả ngắn (<1.5s) -> Đổi màn hình, Nhấn giữ (>1.5s) -> Cứu hộ / Reset cảm biến quang học
    static uint32_t bootPressStartTime = 0;
    static bool bootHandledLongPress = false;

    bool bootDown = (digitalRead(BTN_BOOT_PIN) == LOW);
    if (bootDown) {
        if (bootPressStartTime == 0) {
            bootPressStartTime = now;
            bootHandledLongPress = false;
        } else if (!bootHandledLongPress && (now - bootPressStartTime >= 1500)) {
            bootHandledLongPress = true;
            Serial.println("[BUTTON] BOOT button held for 1.5s -> Triggering Bio Hub Emergency Re-init...");
            sensorManager.reinitBioHub();
        }
    } else {
        if (bootPressStartTime > 0) {
            if (!bootHandledLongPress && (now - bootPressStartTime >= 50)) {
                lastScreenAutoSwitchTime = now;
                displayManager.toggleScreenMode();
                Serial.printf("[BUTTON] BOOT pressed -> Toggled to: %s\n", 
                              (displayManager.getScreenMode() == ScreenMode::LIVE_DASHBOARD) ? "LIVE DASHBOARD" : "HISTORY & STORAGE");
            }
            bootPressStartTime = 0;
            bootHandledLongPress = false;
        }
    }

    // Nút đổi trang phụ (GPIO 7)
    if (digitalRead(BTN_PAGE_PIN) == LOW && (now - lastButtonPressTime >= BTN_DEBOUNCE_MS)) {
        lastButtonPressTime = now;
        lastScreenAutoSwitchTime = now;
        displayManager.toggleScreenMode();
        Serial.printf("[BUTTON] Page button pressed -> Toggled to: %s\n", 
                      (displayManager.getScreenMode() == ScreenMode::LIVE_DASHBOARD) ? "LIVE DASHBOARD" : "HISTORY & STORAGE");
    }

    // 2. Tự động luân phiên màn hình (Auto Carousel sau 15 giây nếu không có tương tác)
    if (now - lastScreenAutoSwitchTime >= AUTO_CAROUSEL_MS) {
        lastScreenAutoSwitchTime = now;
        displayManager.toggleScreenMode();
        Serial.printf("[AUTO-CAROUSEL] Switched screen to: %s\n",
                      (displayManager.getScreenMode() == ScreenMode::LIVE_DASHBOARD) ? "LIVE DASHBOARD" : "HISTORY & STORAGE");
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

    // 3. Khởi tạo Bus I2C và các cảm biến y tế (MAX30205, SEN-15219, RTC DS3231)
    if (sensorManager.begin()) {
        Serial.println("[INIT] SensorManager: I2C medical peripherals online.");
    } else {
        Serial.println("[WARN] SensorManager: Peripheral initialization warning.");
    }

    // 4. Khởi tạo cảm ứng an toàn qua Wire (tự động phát hiện FT6336/CST816 mà không làm treo bus)
    touchManager.begin(&Wire);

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

    lastScreenAutoSwitchTime = millis();
    Serial.println("[OK] System Ready. Starting telemetry and navigation loop...\n");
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

        // Đánh giá cảnh báo sớm lâm sàng (Early Warning Score Engine)
        EWSResult ews = EWSEngine::evaluate(vitalData.heartRate, vitalData.spO2, vitalData.coreTemp);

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

        // Cập nhật giao diện theo chế độ màn hình đang kích hoạt (State Caching & Anti-Ghosting)
        if (displayManager.getScreenMode() == ScreenMode::LIVE_DASHBOARD) {
            displayManager.update(now, vitalData, ews);
        } else {
            // Màn hình 2: Lịch sử & Bộ nhớ
            recentRecordsCount = storageManager.getRecentRecords(recentRecordsBuffer, 4);
            StorageStats stats = storageManager.getStats();
            displayManager.updateHistoryScreen(now, stats, recentRecordsBuffer, recentRecordsCount);
        }

        // Xuất telemetry giám sát lâm sàng qua cổng nối tiếp (UART/USB CDC)
        Serial.printf("[%02d:%02d:%02d] HR: %3d bpm | SpO2: %3d%% (Raw: %2d%%, Conf: %2d%%) | Temp: %4.1f C | EWS: %d | BLE: %s | Screen: %s\n",
                      now.hour(), now.minute(), now.second(),
                      vitalData.heartRate, vitalData.spO2, vitalData.rawSpO2, vitalData.confidence, vitalData.coreTemp,
                      ews.score,
                      bleManager.isConnected() ? "ON" : "--",
                      (displayManager.getScreenMode() == ScreenMode::LIVE_DASHBOARD) ? "LIVE" : "HISTORY");
    }

    delay(MAIN_LOOP_DELAY_MS);
}