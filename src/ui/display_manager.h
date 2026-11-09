#pragma once
#include <Arduino.h>
#include <RTClib.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "config.h"
#include "types.h"
#include "font_vietnamese_clean.h"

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
 * @brief Cấu trúc lưu vết trạng thái giao diện (Zero-Flicker State Caching)
 */
struct DisplayCache {
    ScreenMode currentMode             = ScreenMode::LIVE_DASHBOARD;
    uint8_t    lastSecond              = 255;
    uint32_t   lastHeaderUnix          = 0;
    int        lastHR                  = -999;
    int        lastSpO2                = -999;
    int        lastTempTenths          = -999;
    int        lastConfidence          = -999;
    AlertLevel lastAlertLevel          = static_cast<AlertLevel>(255);
    int        lastEwsScore            = -999;
    bool       isLayoutReady           = false;

    // Bộ nhớ đệm lịch sử & bộ nhớ
    int        lastUsagePercentInt     = -1;
    size_t     lastTotalRecords        = 0xFFFFFFFF;
    size_t     lastHistoryOffset       = 0xFFFFFFFF;
    uint32_t   lastHistoryTimeHash     = 0;

    // Bộ nhớ đệm trạng thái Pin & Bluetooth
    int        lastBatPercent          = -999;
    int        lastCardBatPercent      = -999;
    int        lastBatVoltageTenths    = -999;
    bool       lastBatCharging         = false;
    bool       lastCardBatCharging     = false;
    bool       lastBatLow              = false;
    bool       lastBleConnected        = false;
    bool       lastBleRealtime         = false;
    bool       lastCardBleConnected    = false;
    bool       lastCardBleSyncing      = false;
    uint16_t   lastPendingSegments     = 0xFFFF;
};

/**
 * @brief Bộ quản trị giao diện người dùng y tế cao cấp (Apple Watch / Garmin Style)
 * Hỗ trợ 5 màn hình:
 * 1. Live Vital Dashboard (Màn hình chính)
 * 2. Biểu đồ sóng mạch quang học PPG 100Hz
 * 3. Lịch sử đo & Đồ thị xu hướng 3 đường (HR, SpO2, Thân nhiệt) + Cuộn phân trang
 * 4. Hệ thống & Quản lý bộ nhớ Offline (2x2 grid)
 * 5. Cảnh báo lâm sàng nguy kịch (Modal xác nhận tắt còi)
 */
class DisplayManager {
public:
    DisplayManager();

    bool begin();
    void setBrightness(uint8_t brightness);
    void setScreenMode(ScreenMode mode);
    ScreenMode getScreenMode() const;
    void nextScreen();
    void prevScreen();

    void setBleStatus(bool connected, bool isRealtime = false) {
        _bleConnected = connected;
        _bleRealtime = isRealtime;
    }
    void setBleConnected(bool connected) { setBleStatus(connected, false); }

    // Phương thức cập nhật chung cho toàn bộ giao diện theo ScreenMode hiện tại
    void update(const DateTime& now, const SensorData& data, const EWSResult& ews, 
                const StorageStats& stats, const VitalPacket* historyRecords, 
                size_t historyCount, size_t historyOffset = 0,
                const VitalPacket* trendRecords = nullptr, size_t trendCount = 0);

    // Cập nhật tức thì đồng hồ thanh tiêu đề đúng nhịp mỗi 1.00 giây (0ms trễ)
    void tickClock(const DateTime& now);

    // Cập nhật sóng PPG thời gian thực
    void pushPPGSample(int rawValue);

    // Xử lý xác nhận còi báo động khẩn cấp
    void acknowledgeCriticalAlert();
    bool isCriticalSilenced() const { return _criticalSilenced; }
    void resetCriticalSilence() { _criticalSilenced = false; }

    // Quản lý tiết kiệm pin màn hình (Screen Auto-Sleep / Dim / Wakeup) & Ngủ sâu
    void dimScreen();
    void enterScreenSleep();
    void wakeUp();
    bool isScreenSleeping() const { return _screenSleeping; }
    bool isScreenDimmed() const   { return _screenDimmed; }
    void showShutdownScreen();
    void sleep();

    // Icon Vector Drawing Helpers
    void drawHeartIcon(int16_t x, int16_t y, uint16_t color);
    void drawOxygenIcon(int16_t x, int16_t y, uint16_t color);
    void drawThermometerIcon(int16_t x, int16_t y, uint16_t color);
    void drawShieldCheckIcon(int16_t x, int16_t y, uint16_t color);
    void drawPerfusionIcon(int16_t x, int16_t y, uint16_t color);
    void drawCloudSyncIcon(int16_t x, int16_t y, uint16_t color);
    void drawCpuIcon(int16_t x, int16_t y, uint16_t color);
    void drawSdIcon(int16_t x, int16_t y, uint16_t color);
    void drawBleIcon(int16_t x, int16_t y, bool connected);
    void drawBatteryWidget(int16_t x, int16_t y, const BatteryInfo& bat, uint16_t bgColor = MedicalColors::BG);
    void drawWarningTriangleIcon(int16_t x, int16_t y, uint16_t color);
    void drawFingerprintIcon(int16_t x, int16_t y, uint16_t color);
    void drawPaginationDots(uint8_t activeIndex, uint8_t totalDots = 5);

    // Helper vẽ số cực kỳ sắc nét bằng Font4 qua Sprite (Zero-Flicker & Zero-Blur)
    void drawCardNumber(int16_t x, int16_t y, int16_t w, int16_t h, 
                        const char* num, const char* unit, 
                        uint16_t numColor, uint16_t unitColor, uint16_t bg);

private:
    LGFX_ES3C28P      _tft;
    lgfx::LGFX_Sprite _chartSprite; // Sprite đệm mượt cho biểu đồ PPG & Xu hướng
    lgfx::LGFX_Sprite _numSprite;   // Sprite số sắc nét không mờ
    DisplayCache      _cache;
    ScreenMode        _screenMode;
    ScreenMode        _prevNormalMode;
    bool              _bleConnected;
    bool              _bleRealtime;
    BatteryInfo       _lastBatInfo;
    bool              _criticalSilenced;
    bool              _screenSleeping;
    bool              _screenDimmed;

    // Buffer hiển thị sóng mạch PPG
    static constexpr size_t PPG_BUFFER_SIZE = 140;
    int16_t      _ppgBuffer[PPG_BUFFER_SIZE];
    size_t       _ppgHead;
    float        _ppgPhase;

    // Vẽ bố cục tĩnh từng màn hình
    void drawStaticLayout();
    void drawStaticLiveDashboard();
    void drawStaticPPGChart();
    void drawStaticTrendChart();
    void drawStaticHistoryLog();
    void drawStaticSystemOffline();
    void drawStaticCriticalAlert(int ewsScore = 3);

    // Cập nhật động từng màn hình (Differential Zero-Flicker)
    void updateLiveDashboard(const DateTime& now, const SensorData& data, const EWSResult& ews);
    void updatePPGChartScreen(const DateTime& now, const SensorData& data);
    void updateTrendChartScreen(const DateTime& now, const SensorData& data,
                                const VitalPacket* trendRecords, size_t trendCount);
    void updateHistoryLogScreen(const DateTime& now, const SensorData& data,
                                const StorageStats& stats, const VitalPacket* records,
                                size_t count, size_t offset);
    void updateSystemOfflineScreen(const DateTime& now, const SensorData& data, const StorageStats& stats);
    void updateCriticalAlertScreen(const DateTime& now, const SensorData& data, const EWSResult& ews);

    // Header chung cho các màn hình
    void drawUniversalHeader(const DateTime& now, const char* title, const BatteryInfo& bat, bool showDate = false);
    void updateHeaderTime(const DateTime& now, bool showDate);
    void updateHeaderBattery(const BatteryInfo& bat, bool showDate);
    void updateHeaderBle(bool showDate);
};
