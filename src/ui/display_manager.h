#pragma once
#include <Arduino.h>
#include <RTClib.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "config.h"
#include "types.h"

/**
 * @brief Lớp phần cứng màn hình LGFX tùy biến cho module ES3C28P (ILI9341 SPI)
 * Chuyên biệt hóa cho giao tiếp SPI tốc độ cao, không can thiệp bus I2C.
 */
class LGFX_ES3C28P : public lgfx::LGFX_Device {
    lgfx::Panel_ILI9341 _panel_instance;
    lgfx::Bus_SPI       _bus_instance;
    lgfx::Light_PWM     _light_instance;

public:
    LGFX_ES3C28P();
};

/**
 * @brief Cấu trúc lưu vết trạng thái giao diện (State Caching)
 * Dùng để phát hiện thay đổi và chỉ redraw pixel cần thiết, loại bỏ hoàn toàn nhấp nháy (Zero-Flicker)
 */
struct DisplayCache {
    ScreenMode currentMode          = ScreenMode::LIVE_DASHBOARD;
    uint8_t    lastSecond           = 255;
    int        lastHR               = -999;
    int        lastSpO2             = -999;
    int        lastTempTenths       = -999;
    AlertLevel lastAlertLevel       = static_cast<AlertLevel>(255);
    int        lastEwsScore         = -999;
    bool       isLayoutReady        = false;

    // Bộ nhớ đệm dành riêng cho Màn hình Lịch sử & Bộ nhớ
    int        lastUsagePercentInt  = -1;
    size_t     lastTotalRecords     = 0xFFFFFFFF;
    uint32_t   lastHistoryTimeHash  = 0;
    bool       lastBleConnected     = false;
};

/**
 * @brief Bộ quản trị giao diện người dùng Dashboard y tế đa màn hình
 * Hỗ trợ Màn hình 1 (Live Vital Dashboard) và Màn hình 2 (History & Storage)
 */
class DisplayManager {
public:
    DisplayManager();

    /**
     * @brief Khởi tạo màn hình TFT, cấu hình xoay ngang và dựng layout mặc định
     * @return true nếu khởi tạo thành công
     */
    bool begin();

    /**
     * @brief Dựng khung giao diện tĩnh tùy theo chế độ màn hình hiện tại
     */
    void drawStaticLayout();

    /**
     * @brief Cập nhật dữ liệu cho Màn hình 1: Theo dõi sinh tồn trực tiếp
     */
    void update(const DateTime& now, const SensorData& data, const EWSResult& ews);

    /**
     * @brief Cập nhật dữ liệu cho Màn hình 2: Lịch sử đo & Quản trị bộ nhớ Flash
     */
    void updateHistoryScreen(const DateTime& now, const StorageStats& stats, 
                             const VitalPacket* records, size_t count);

    /**
     * @brief Thiết lập chế độ màn hình hiển thị
     */
    void setScreenMode(ScreenMode mode);

    /**
     * @brief Chuyển đổi qua lại giữa Màn hình 1 và Màn hình 2 (Toggle Screen)
     */
    void toggleScreenMode();

    /**
     * @brief Lấy chế độ màn hình hiện tại
     */
    ScreenMode getScreenMode() const;

    /**
     * @brief Điều chỉnh độ sáng đèn nền (0 - 255)
     */
    void setBrightness(uint8_t brightness);

    /**
     * @brief Cập nhật trạng thái kết nối Bluetooth BLE lên thanh tiêu đề
     */
    void setBleConnected(bool connected) { _bleConnected = connected; }

private:
    LGFX_ES3C28P _tft;
    DisplayCache _cache;
    ScreenMode   _screenMode;
    bool         _bleConnected;

    // Vẽ layout tĩnh theo từng màn hình
    void drawStaticLiveDashboard();
    void drawStaticHistoryScreen();

    // Các hàm cập nhật Màn hình 1 (Live)
    void updateLiveHeader(const DateTime& now);
    void updateHeartRate(int hr);
    void updateSpO2(int spo2);
    void updateTemperature(float coreTemp);
    void updateEWSAlert(const EWSResult& ews);

    // Các hàm cập nhật Màn hình 2 (History & Storage)
    void updateHistoryHeader(const DateTime& now);
    void updateStorageStatus(const StorageStats& stats);
    void updateRecentRecordsTable(const VitalPacket* records, size_t count);
};
