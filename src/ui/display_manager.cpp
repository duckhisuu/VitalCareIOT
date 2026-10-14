#include "display_manager.h"
#include <cmath>

// =============================================================================
// CẤU HÌNH PHẦN CỨNG LOVYANGFX CHO MÀN HÌNH ILI9341 ES3C28P (THUẦN TÚY SPI)
// =============================================================================
LGFX_ES3C28P::LGFX_ES3C28P() {
    // 1. Cấu hình SPI Bus cho LCD Panel
    {
        auto cfg = _bus_instance.config();
        cfg.spi_host   = SPI2_HOST;
        cfg.spi_mode   = 0;
        cfg.freq_write = LCD_SPI_FREQ;
        cfg.pin_sclk   = LCD_PIN_SCLK;
        cfg.pin_mosi   = LCD_PIN_MOSI;
        cfg.pin_miso   = LCD_PIN_MISO;
        cfg.pin_dc     = LCD_PIN_DC;
        _bus_instance.config(cfg);
        _panel_instance.setBus(&_bus_instance);
    }

    // 2. Cấu hình Panel ILI9341
    {
        auto cfg = _panel_instance.config();
        cfg.pin_cs           = LCD_PIN_CS;
        cfg.pin_rst          = LCD_PIN_RST;
        cfg.panel_width      = LCD_PANEL_WIDTH;
        cfg.panel_height     = LCD_PANEL_HEIGHT;
        cfg.offset_x         = 0;
        cfg.offset_y         = 0;
        cfg.rgb_order        = false;
        cfg.invert           = true;
        cfg.bus_shared       = false;
        _panel_instance.config(cfg);
    }

    // 3. Cấu hình đèn nền PWM
    {
        auto cfg = _light_instance.config();
        cfg.pin_bl      = LCD_PIN_BL;
        cfg.invert      = false;
        cfg.freq        = LCD_BL_PWM_FREQ;
        cfg.pwm_channel = LCD_BL_PWM_CHANNEL;
        _light_instance.config(cfg);
        _panel_instance.setLight(&_light_instance);
    }

    setPanel(&_panel_instance);
}

// =============================================================================
// BỘ QUẢN LÝ GIAO DIỆN DISPLAY MANAGER
// =============================================================================
DisplayManager::DisplayManager() 
    : _screenMode(ScreenMode::LIVE_DASHBOARD), 
      _bleConnected(false) {}

bool DisplayManager::begin() {
    _tft.init();
    _tft.setBrightness(LCD_DEFAULT_BRIGHTNESS);
    _tft.setRotation(LCD_ROTATION);
    drawStaticLayout();
    return true;
}

void DisplayManager::setBrightness(uint8_t brightness) {
    _tft.setBrightness(brightness);
}

void DisplayManager::setScreenMode(ScreenMode mode) {
    if (_screenMode != mode) {
        _screenMode = mode;
        _cache = DisplayCache();
        _cache.currentMode = mode;
        drawStaticLayout();
    }
}

void DisplayManager::toggleScreenMode() {
    if (_screenMode == ScreenMode::LIVE_DASHBOARD) {
        setScreenMode(ScreenMode::HISTORY_STORAGE);
    } else {
        setScreenMode(ScreenMode::LIVE_DASHBOARD);
    }
}

ScreenMode DisplayManager::getScreenMode() const {
    return _screenMode;
}

void DisplayManager::drawStaticLayout() {
    if (_screenMode == ScreenMode::LIVE_DASHBOARD) {
        drawStaticLiveDashboard();
    } else {
        drawStaticHistoryScreen();
    }
}

// =============================================================================
// MÀN HÌNH 1: THEO DÕI TRỰC TIẾP THỜI GIAN THỰC (LIVE VITAL DASHBOARD)
// =============================================================================
void DisplayManager::drawStaticLiveDashboard() {
    _tft.fillScreen(MedicalColors::BG);

    // 1. Header Bar trên cùng
    _tft.fillRect(0, 0, SCREEN_WIDTH, 26, MedicalColors::HEADER);
    _tft.drawFastHLine(0, 26, SCREEN_WIDTH, MedicalColors::CARD_BORDER);

    // 2. Ba Card thông số sinh hiệu
    _tft.setTextDatum(textdatum_t::middle_center);

    // Card 1: Nhịp tim (x=6, w=98, Tâm x=55)
    _tft.fillRoundRect(6, 32, 98, 110, 6, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 32, 98, 110, 6, MedicalColors::CARD_BORDER);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("NHIP TIM", 55, 44, &fonts::Font2);
    _tft.setTextColor(MedicalColors::HR, MedicalColors::CARD_BG);
    _tft.drawString("bpm", 55, 126, &fonts::Font2);

    // Card 2: SpO2 (x=110, w=100, Tâm x=160)
    _tft.fillRoundRect(110, 32, 100, 110, 6, MedicalColors::CARD_BG);
    _tft.drawRoundRect(110, 32, 100, 110, 6, MedicalColors::CARD_BORDER);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("OXY MAU", 160, 44, &fonts::Font2);
    _tft.setTextColor(MedicalColors::SPO2, MedicalColors::CARD_BG);
    _tft.drawString("% SpO2", 160, 126, &fonts::Font2);

    // Card 3: Thân nhiệt (x=216, w=98, Tâm x=265)
    _tft.fillRoundRect(216, 32, 98, 110, 6, MedicalColors::CARD_BG);
    _tft.drawRoundRect(216, 32, 98, 110, 6, MedicalColors::CARD_BORDER);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("THAN NHIET", 265, 44, &fonts::Font2);
    _tft.setTextColor(MedicalColors::TEMP, MedicalColors::CARD_BG);
    _tft.drawString("`C", 265, 126, &fonts::Font2);

    _cache.isLayoutReady = true;
}

void DisplayManager::updateLiveHeader(const DateTime& now) {
    if (now.second() == _cache.lastSecond && _bleConnected == _cache.lastBleConnected) return;
    _cache.lastSecond = now.second();
    _cache.lastBleConnected = _bleConnected;

    _tft.setTextDatum(textdatum_t::middle_left);
    char timeBuf[48];
    if (_bleConnected) {
        snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d | BLE:ON | IoMT [1/2] < Vuot", 
                 now.hour(), now.minute(), now.second());
    } else {
        snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d | IoMT Monitor [1/2] < Vuot", 
                 now.hour(), now.minute(), now.second());
    }
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::HEADER);
    _tft.drawString(timeBuf, 12, 13, &fonts::Font2);
}

void DisplayManager::updateHeartRate(int hr) {
    if (hr == _cache.lastHR) return;
    _cache.lastHR = hr;

    // Anti-Ghosting: Xóa sạch bounding box số trước khi vẽ số mới
    _tft.fillRect(10, 56, 90, 52, MedicalColors::CARD_BG);

    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::HR, MedicalColors::CARD_BG);
    if (hr > 0) {
        char hrBuf[8];
        snprintf(hrBuf, sizeof(hrBuf), "%d", hr);
        _tft.drawString(hrBuf, 55, 82, &fonts::Font6);
    } else {
        _tft.drawString("--", 55, 82, &fonts::Font6);
    }
}

void DisplayManager::updateSpO2(int spo2) {
    if (spo2 == _cache.lastSpO2) return;
    _cache.lastSpO2 = spo2;

    _tft.fillRect(114, 56, 92, 52, MedicalColors::CARD_BG);

    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::SPO2, MedicalColors::CARD_BG);
    if (spo2 > 0) {
        char spo2Buf[8];
        snprintf(spo2Buf, sizeof(spo2Buf), "%d", spo2);
        _tft.drawString(spo2Buf, 160, 82, &fonts::Font6);
    } else {
        _tft.drawString("--", 160, 82, &fonts::Font6);
    }
}

void DisplayManager::updateTemperature(float coreTemp) {
    int tempTenths = (coreTemp >= SKIN_DETECT_THRESHOLD_C) ? 
                     static_cast<int>(std::round(coreTemp * 10.0f)) : -1;

    if (tempTenths == _cache.lastTempTenths) return;
    _cache.lastTempTenths = tempTenths;

    _tft.fillRect(220, 56, 90, 52, MedicalColors::CARD_BG);

    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEMP, MedicalColors::CARD_BG);
    if (tempTenths > 0) {
        char tempBuf[10];
        snprintf(tempBuf, sizeof(tempBuf), "%.1f", coreTemp);
        _tft.drawString(tempBuf, 265, 82, &fonts::Font4);
    } else {
        _tft.drawString("--.-", 265, 82, &fonts::Font4);
    }
}

void DisplayManager::updateEWSAlert(const EWSResult& ews) {
    if (ews.level == _cache.lastAlertLevel && ews.score == _cache.lastEwsScore) return;
    _cache.lastAlertLevel = ews.level;
    _cache.lastEwsScore = ews.score;

    _tft.fillRect(0, 148, SCREEN_WIDTH, 92, MedicalColors::BG);
    _tft.fillRoundRect(6, 150, 308, 84, 6, ews.statusColor);

    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(ews.textColor, ews.statusColor);
    _tft.drawString(ews.statusTitle, 160, 178, &fonts::Font4);
    _tft.drawString(ews.statusDesc, 160, 208, &fonts::Font2);
}

void DisplayManager::update(const DateTime& now, const SensorData& data, const EWSResult& ews) {
    if (_screenMode != ScreenMode::LIVE_DASHBOARD) return;
    updateLiveHeader(now);
    updateHeartRate(data.heartRate);
    updateSpO2(data.spO2);
    updateTemperature(data.coreTemp);
    updateEWSAlert(ews);
}

// =============================================================================
// MÀN HÌNH 2: LỊCH SỬ ĐO & QUẢN LÝ BỘ NHỚ FLASH LITTLEFS (HISTORY & STORAGE)
// =============================================================================
void DisplayManager::drawStaticHistoryScreen() {
    _tft.fillScreen(MedicalColors::BG);

    // 1. Header Bar
    _tft.fillRect(0, 0, SCREEN_WIDTH, 26, MedicalColors::HEADER);
    _tft.drawFastHLine(0, 26, SCREEN_WIDTH, MedicalColors::CARD_BORDER);

    // 2. Card 1: Giám sát Dung lượng Bộ nhớ Flash LittleFS (x=6, y=32, w=308, h=72)
    _tft.fillRoundRect(6, 32, 308, 72, 6, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 32, 308, 72, 6, MedicalColors::CARD_BORDER);

    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("BO NHO FLASH (LittleFS)", 14, 43, &fonts::Font2);

    _tft.setTextDatum(textdatum_t::middle_right);
    _tft.setTextColor(MedicalColors::SAFE, MedicalColors::CARD_BG);
    _tft.drawString("FIFO Purge: ON (85%)", 304, 43, &fonts::Font2);

    // Khung thanh Gauge tiến trình dung lượng
    _tft.fillRoundRect(14, 54, 292, 10, 3, MedicalColors::STORAGE_BAR);

    // 3. Card 2: Danh sách Bản ghi Lịch sử Đo gần nhất (x=6, y=110, w=308, h=124)
    _tft.fillRoundRect(6, 110, 308, 124, 6, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 110, 308, 124, 6, MedicalColors::CARD_BORDER);

    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("BAN GHI GAN NHAT (CHUNG THUC)", 14, 122, &fonts::Font2);

    _tft.setTextDatum(textdatum_t::middle_right);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("< Vuot sang de doi >", 304, 122, &fonts::Font2);

    _tft.drawFastHLine(14, 133, 292, MedicalColors::CARD_BORDER);

    _cache.isLayoutReady = true;
}

void DisplayManager::updateHistoryHeader(const DateTime& now) {
    if (now.second() == _cache.lastSecond && _bleConnected == _cache.lastBleConnected) return;
    _cache.lastSecond = now.second();
    _cache.lastBleConnected = _bleConnected;

    _tft.setTextDatum(textdatum_t::middle_left);
    char timeBuf[52];
    if (_bleConnected) {
        snprintf(timeBuf, sizeof(timeBuf), "LICH SU | BLE:ON | %02d:%02d:%02d [2/2]", 
                 now.hour(), now.minute(), now.second());
    } else {
        snprintf(timeBuf, sizeof(timeBuf), "LICH SU & BO NHO | %02d:%02d:%02d [2/2]", 
                 now.hour(), now.minute(), now.second());
    }
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::HEADER);
    _tft.drawString(timeBuf, 12, 13, &fonts::Font2);
}

void DisplayManager::updateStorageStatus(const StorageStats& stats) {
    int percentInt = static_cast<int>(stats.usagePercent * 10.0f);
    if (percentInt == _cache.lastUsagePercentInt && stats.totalRecords == _cache.lastTotalRecords) {
        return;
    }
    _cache.lastUsagePercentInt = percentInt;
    _cache.lastTotalRecords = stats.totalRecords;

    // 1. Cập nhật thanh Gauge tiến trình
    int fillW = constrain(static_cast<int>((stats.usagePercent / 100.0f) * 292.0f), 2, 292);
    uint16_t barColor = MedicalColors::STORAGE_OK;
    if (stats.usagePercent >= 85.0f) {
        barColor = MedicalColors::STORAGE_HIGH;
    } else if (stats.usagePercent >= 70.0f) {
        barColor = MedicalColors::STORAGE_MID;
    }

    _tft.fillRoundRect(14, 54, 292, 10, 3, MedicalColors::STORAGE_BAR);
    _tft.fillRoundRect(14, 54, fillW, 10, 3, barColor);

    // 2. Cập nhật Text số liệu dung lượng (Anti-Ghosting bằng fillRect ô chữ)
    _tft.fillRect(14, 68, 292, 32, MedicalColors::CARD_BG);

    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    char bufLine1[64];
    snprintf(bufLine1, sizeof(bufLine1), "Dung: %u KB / %u KB (%.1f%%)  |  Con: %u KB",
             stats.usedBytes / 1024, stats.totalBytes / 1024, stats.usagePercent, stats.freeBytes / 1024);
    _tft.drawString(bufLine1, 14, 76, &fonts::Font2);

    char bufLine2[64];
    snprintf(bufLine2, sizeof(bufLine2), "Mau: %u pkt  |  Uoc tinh: %.1f Ngay (Chu ky 5s)",
             stats.totalRecords, stats.estDaysRemaining);
    _tft.setTextColor(MedicalColors::WARN, MedicalColors::CARD_BG);
    _tft.drawString(bufLine2, 14, 92, &fonts::Font2);
}

void DisplayManager::updateRecentRecordsTable(const VitalPacket* records, size_t count) {
    uint32_t hash = static_cast<uint32_t>(count);
    for (size_t i = 0; i < count && i < 4; i++) {
        hash = (hash * 31) + records[i].timestamp + records[i].heartRate + records[i].spO2;
    }

    if (hash == _cache.lastHistoryTimeHash) return;
    _cache.lastHistoryTimeHash = hash;

    // Xóa sạch vùng danh sách bản ghi trước khi vẽ (Anti-Ghosting)
    _tft.fillRect(14, 137, 292, 92, MedicalColors::CARD_BG);

    if (count == 0) {
        _tft.setTextDatum(textdatum_t::middle_center);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        _tft.drawString("Dang thu thap ban ghi vao Flash LittleFS...", 160, 180, &fonts::Font2);
        return;
    }

    // Hiển thị tối đa 4 bản ghi mới nhất
    _tft.setTextDatum(textdatum_t::middle_left);
    size_t displayCount = (count > 4) ? 4 : count;

    for (size_t i = 0; i < displayCount; i++) {
        const VitalPacket& pkt = records[i];
        int yPos = 148 + (i * 21);

        DateTime t(pkt.timestamp);
        float temp = static_cast<float>(pkt.tempCenti) / 100.0f;

        // Cột 1: Thời gian [HH:MM:SS]
        char timeStr[16];
        snprintf(timeStr, sizeof(timeStr), "[%02d:%02d:%02d]", t.hour(), t.minute(), t.second());
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
        _tft.drawString(timeStr, 14, yPos, &fonts::Font2);

        // Cột 2: HR, SpO2, Temp
        char vitalStr[40];
        snprintf(vitalStr, sizeof(vitalStr), "HR:%3d | %2d%% | %4.1f'C", 
                 pkt.heartRate, pkt.spO2, temp);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        _tft.drawString(vitalStr, 96, yPos, &fonts::Font2);

        // Cột 3: Trạng thái EWS
        _tft.setTextDatum(textdatum_t::middle_right);
        uint16_t statusColor = MedicalColors::SAFE;
        const char* statusStr = "EWS:0 [OK]";
        if (pkt.ewsScore >= 3) {
            statusColor = MedicalColors::ALERT;
            statusStr = "EWS:3+ [NGUY HIEM]";
        } else if (pkt.ewsScore >= 1) {
            statusColor = MedicalColors::WARN;
            statusStr = "EWS:1-2 [THEO DOI]";
        }

        _tft.setTextColor(statusColor, MedicalColors::CARD_BG);
        _tft.drawString(statusStr, 304, yPos, &fonts::Font2);
        _tft.setTextDatum(textdatum_t::middle_left);
    }
}

void DisplayManager::updateHistoryScreen(const DateTime& now, const StorageStats& stats, 
                                        const VitalPacket* records, size_t count) {
    if (_screenMode != ScreenMode::HISTORY_STORAGE) return;
    updateHistoryHeader(now);
    updateStorageStatus(stats);
    updateRecentRecordsTable(records, count);
}
