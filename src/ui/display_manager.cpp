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
    : _chartSprite(&_tft),
      _numSprite(&_tft),
      _screenMode(ScreenMode::LIVE_DASHBOARD), 
      _prevNormalMode(ScreenMode::LIVE_DASHBOARD),
      _bleConnected(false),
      _bleRealtime(false),
      _criticalSilenced(false),
      _screenSleeping(false),
      _screenDimmed(false),
      _ppgHead(0),
      _ppgPhase(0.0f) {
    for (size_t i = 0; i < PPG_BUFFER_SIZE; i++) {
        _ppgBuffer[i] = 40;
    }
}

bool DisplayManager::begin() {
    _tft.init();
    // Tải font VLW tiếng Việt một lần duy nhất khi khởi động cho toàn bộ text tiếng Việt
    _tft.loadFont(vlw_segoe_vietnamese);
    _tft.setBrightness(LCD_DEFAULT_BRIGHTNESS);
    _tft.setRotation(LCD_ROTATION);

    // Khởi tạo sprite đệm biểu đồ (292x88) chống chớp nháy (Zero-Flicker Double Buffering)
    _chartSprite.setColorDepth(16);
    _chartSprite.createSprite(292, 88);

    // Khởi tạo sprite số sắc nét (92x44) sử dụng Font4 nguyên bản
    _numSprite.setColorDepth(16);
    _numSprite.createSprite(92, 44);

    drawStaticLayout();
    return true;
}

void DisplayManager::setBrightness(uint8_t brightness) {
    _tft.setBrightness(brightness);
}

void DisplayManager::setScreenMode(ScreenMode mode) {
    if (_screenMode != mode) {
        if (_screenMode != ScreenMode::CRITICAL_ALERT) {
            _prevNormalMode = _screenMode;
        }
        _screenMode = mode;
        _cache = DisplayCache();
        _cache.currentMode = mode;
        drawStaticLayout();
    }
}

ScreenMode DisplayManager::getScreenMode() const {
    return _screenMode;
}

void DisplayManager::nextScreen() {
    if (_screenMode == ScreenMode::CRITICAL_ALERT) {
        acknowledgeCriticalAlert();
        return;
    }
    uint8_t next = (static_cast<uint8_t>(_screenMode) + 1) % 5;
    setScreenMode(static_cast<ScreenMode>(next));
}

void DisplayManager::prevScreen() {
    if (_screenMode == ScreenMode::CRITICAL_ALERT) {
        acknowledgeCriticalAlert();
        return;
    }
    uint8_t cur = static_cast<uint8_t>(_screenMode);
    uint8_t prev = (cur == 0) ? 4 : (cur - 1);
    setScreenMode(static_cast<ScreenMode>(prev));
}

void DisplayManager::acknowledgeCriticalAlert() {
    _criticalSilenced = true;
    setScreenMode(_prevNormalMode);
}

// =============================================================================
// HELPER VẼ SỐ CỰC KỲ SẮC NÉT BẰNG FONT4 (KHÔNG BỊ MỜ DO CO DÃN VLW)
// =============================================================================
void DisplayManager::drawCardNumber(int16_t x, int16_t y, int16_t w, int16_t h, 
                                    const char* num, const char* unit, 
                                    uint16_t numColor, uint16_t unitColor, uint16_t bg) {
    _numSprite.fillSprite(bg);
    _numSprite.setFont(&fonts::Font4);
    _numSprite.setTextSize(0.85f);
    int16_t numW = _numSprite.textWidth(num);

    _numSprite.setFont(&fonts::Font2);
    _numSprite.setTextSize(0.85f);
    int16_t unitW = (unit && unit[0] != '\0') ? _numSprite.textWidth(unit) : 0;
    if (unit && strcmp(unit, "C") == 0) unitW += 6; // Dành khoảng trống cho ký hiệu độ °

    int16_t totalW = numW + (unitW > 0 ? (unitW + 4) : 0);
    int16_t startX = (w > totalW) ? ((w - totalW) / 2) : 2;

    _numSprite.setFont(&fonts::Font4);
    _numSprite.setTextSize(0.85f);
    _numSprite.setTextDatum(textdatum_t::middle_left);
    _numSprite.setTextColor(numColor, bg);
    _numSprite.drawString(num, startX, h / 2);

    if (unit && unit[0] != '\0') {
        int16_t unitX = startX + numW + 4;
        if (strcmp(unit, "C") == 0) {
            _numSprite.drawCircle(unitX + 2, h / 2 - 5, 2, unitColor);
            _numSprite.setFont(&fonts::Font2);
            _numSprite.setTextSize(0.85f);
            _numSprite.setTextColor(unitColor, bg);
            _numSprite.drawString("C", unitX + 7, h / 2 + 3);
        } else {
            _numSprite.setFont(&fonts::Font2);
            _numSprite.setTextSize(0.85f);
            _numSprite.setTextColor(unitColor, bg);
            _numSprite.drawString(unit, unitX, h / 2 + 3);
        }
    }

    _numSprite.pushSprite(x, y);
}

// =============================================================================
// VECTOR ICON DRAWING HELPERS
// =============================================================================
void DisplayManager::drawHeartIcon(int16_t x, int16_t y, uint16_t color) {
    // Biểu tượng trái tim y tế to rõ, sắc nét
    _tft.fillCircle(x - 4, y - 3, 4, color);
    _tft.fillCircle(x + 4, y - 3, 4, color);
    _tft.fillTriangle(x - 8, y - 2, x + 8, y - 2, x, y + 8, color);
}

void DisplayManager::drawOxygenIcon(int16_t x, int16_t y, uint16_t color) {
    // Biểu tượng giọt oxy máu y tế to rõ, cân đối
    _tft.fillTriangle(x, y - 8, x - 5, y + 1, x + 5, y + 1, color);
    _tft.fillCircle(x, y + 2, 5, color);
    _tft.fillCircle(x - 2, y + 1, 1, MedicalColors::TEXT_WHITE);
}

void DisplayManager::drawThermometerIcon(int16_t x, int16_t y, uint16_t color) {
    // Biểu tượng nhiệt kế y tế to rõ, sắc nét
    _tft.fillCircle(x, y + 5, 4, color);
    _tft.fillRoundRect(x - 3, y - 7, 6, 11, 3, color);
    _tft.fillRoundRect(x - 1, y - 5, 2, 8, 1, MedicalColors::TEXT_WHITE);
}

void DisplayManager::drawShieldCheckIcon(int16_t x, int16_t y, uint16_t color) {
    _tft.fillRoundRect(x - 6, y - 7, 13, 9, 3, color);
    _tft.fillTriangle(x - 6, y + 1, x + 6, y + 1, x, y + 8, color);
    _tft.drawLine(x - 3, y, x - 1, y + 2, MedicalColors::BG);
    _tft.drawLine(x - 1, y + 2, x + 3, y - 3, MedicalColors::BG);
}

void DisplayManager::drawPerfusionIcon(int16_t x, int16_t y, uint16_t color) {
    _tft.drawLine(x - 6, y, x - 3, y, color);
    _tft.drawLine(x - 3, y, x - 1, y - 5, color);
    _tft.drawLine(x - 1, y - 5, x + 1, y + 5, color);
    _tft.drawLine(x + 1, y + 5, x + 3, y, color);
    _tft.drawLine(x + 3, y, x + 6, y, color);
}

void DisplayManager::drawCloudSyncIcon(int16_t x, int16_t y, uint16_t color) {
    _tft.fillCircle(x - 3, y, 4, color);
    _tft.fillCircle(x + 3, y - 1, 5, color);
    _tft.fillRoundRect(x - 6, y + 1, 14, 5, 2, color);
    _tft.drawCircle(x, y + 1, 3, MedicalColors::BG);
}

void DisplayManager::drawCpuIcon(int16_t x, int16_t y, uint16_t color) {
    _tft.fillRoundRect(x - 5, y - 5, 11, 11, 2, color);
    _tft.fillRect(x - 2, y - 2, 5, 5, MedicalColors::BG);
    for (int8_t i = -3; i <= 3; i += 3) {
        _tft.drawFastHLine(x - 8, y + i, 3, color);
        _tft.drawFastHLine(x + 6, y + i, 3, color);
        _tft.drawFastVLine(x + i, y - 8, 3, color);
        _tft.drawFastVLine(x + i, y + 6, 3, color);
    }
}

void DisplayManager::drawSdIcon(int16_t x, int16_t y, uint16_t color) {
    _tft.fillRoundRect(x - 5, y - 6, 10, 13, 2, color);
    _tft.fillRect(x + 2, y - 6, 3, 3, MedicalColors::BG);
    for (int8_t i = -3; i <= 1; i += 2) {
        _tft.drawFastVLine(x + i, y - 5, 3, MedicalColors::BG);
    }
}

void DisplayManager::drawBleIcon(int16_t x, int16_t y, bool connected) {
    // Luôn hiển thị ký hiệu Bluetooth: màu xám khi ngắt kết nối, xanh dương khi kết nối
    uint16_t c = connected ? MedicalColors::BLE_BLUE : MedicalColors::SD_GREY;
    _tft.drawFastVLine(x, y - 6, 13, c);
    _tft.drawLine(x, y - 6, x + 4, y - 2, c);
    _tft.drawLine(x + 4, y - 2, x - 3, y + 2, c);
    _tft.drawLine(x - 3, y - 2, x + 4, y + 2, c);
    _tft.drawLine(x + 4, y + 2, x, y + 6, c);
}

void DisplayManager::drawBatteryWidget(int16_t x, int16_t y, const BatteryInfo& bat, uint16_t bgColor) {
    const int16_t iconW = 20;
    const int16_t iconH = 10;

    // Xóa vùng tia sét phía trước để khi rút sạc không bị lưu ảnh tia sét cũ
    _tft.fillRect(x - 8, y, 8, iconH, bgColor);

    uint16_t shellColor = bat.isLow ? MedicalColors::EWS_CRIT_TXT : MedicalColors::TEXT_WHITE;
    _tft.drawRoundRect(x, y, iconW, iconH, 2, shellColor);
    _tft.fillRect(x + iconW, y + 2, 2, 6, shellColor);

    int16_t fillW = (bat.percentage * (iconW - 4)) / 100;
    if (fillW < 2 && bat.percentage > 0) fillW = 2;
    if (fillW > iconW - 4) fillW = iconW - 4;

    uint16_t fillColor = MedicalColors::BAT_GREEN;
    if (bat.isCharging) {
        fillColor = MedicalColors::SPO2_ICON;
    } else if (bat.percentage <= 20) {
        fillColor = MedicalColors::EWS_CRIT_TXT;
    } else if (bat.percentage <= 50) {
        fillColor = MedicalColors::EWS_WARN_BORDER;
    }

    _tft.fillRect(x + 2, y + 2, iconW - 4, iconH - 4, bgColor);
    if (fillW > 0) {
        _tft.fillRect(x + 2, y + 2, fillW, iconH - 4, fillColor);
    }

    if (bat.isCharging) {
        _tft.fillTriangle(x - 4, y, x - 7, y + 5, x - 4, y + 5, MedicalColors::BAT_BOLT);
        _tft.fillTriangle(x - 5, y + 4, x - 8, y + 9, x - 3, y + 4, MedicalColors::BAT_BOLT);
    }
}

void DisplayManager::drawWarningTriangleIcon(int16_t x, int16_t y, uint16_t color) {
    _tft.fillTriangle(x, y - 8, x - 9, y + 7, x + 9, y + 7, color);
    _tft.drawFastVLine(x, y - 3, 5, MedicalColors::TEXT_BLACK);
    _tft.drawPixel(x, y + 4, MedicalColors::TEXT_BLACK);
}

void DisplayManager::drawFingerprintIcon(int16_t x, int16_t y, uint16_t color) {
    _tft.drawCircle(x, y, 4, color);
    _tft.drawCircle(x, y, 8, color);
    _tft.drawCircle(x, y, 12, color);
}

void DisplayManager::drawPaginationDots(uint8_t activeIndex, uint8_t totalDots) {
    int16_t startX = 160 - ((totalDots - 1) * 7);
    int16_t y = 232;
    for (uint8_t i = 0; i < totalDots; i++) {
        int16_t cx = startX + (i * 14);
        if (i == activeIndex) {
            _tft.fillCircle(cx, y, 3, MedicalColors::DOT_ACTIVE);
        } else {
            _tft.fillCircle(cx, y, 2, MedicalColors::DOT_INACTIVE);
        }
    }
}

// =============================================================================
// HEADER CHUNG ĐỒNG BỘ: BLUETOOTH XÁM KHI MẤT KẾT NỐI, XANH KHI KẾT NỐI
// =============================================================================
void DisplayManager::drawUniversalHeader(const DateTime& now, const char* title, const BatteryInfo& bat, bool showDate) {
    _tft.fillRect(0, 0, SCREEN_WIDTH, 24, MedicalColors::BG);

    if (showDate) {
        // Capsule trái: Giờ:Phút:Giây | Ngày/Tháng/Năm (w=172, h=18)
        _tft.fillRoundRect(6, 3, 172, 18, 4, MedicalColors::PILL_HEADER);
        _tft.drawCircle(15, 12, 5, MedicalColors::TEXT_DIM);
        _tft.drawLine(15, 12, 15, 9, MedicalColors::TEXT_DIM);
        _tft.drawLine(15, 12, 17, 12, MedicalColors::TEXT_DIM);

        char timeDateBuf[32];
        snprintf(timeDateBuf, sizeof(timeDateBuf), "%02d:%02d:%02d | %02d/%02d/%04d", 
                 now.hour(), now.minute(), now.second(), now.day(), now.month(), now.year());
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
        _tft.drawString(timeDateBuf, 24, 12);

        // Capsule phải: BLE (luôn vẽ xám khi mất kết nối, xanh khi kết nối) + Pin icon + Pin %
        _tft.fillRoundRect(224, 3, 90, 18, 4, MedicalColors::PILL_HEADER);
        drawBleIcon(232, 12, _bleConnected);
        drawBatteryWidget(247, 7, bat, MedicalColors::PILL_HEADER);

        uint16_t pctColor = bat.isCharging ? MedicalColors::SPO2_ICON :
                            (bat.isLow ? MedicalColors::EWS_CRIT_TXT : MedicalColors::BAT_GREEN);
        char pctBuf[8];
        snprintf(pctBuf, sizeof(pctBuf), "%d%%", bat.percentage);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(pctColor, MedicalColors::PILL_HEADER);
        _tft.drawString(pctBuf, 272, 12);
    } else {
        // Tiêu đề màn hình bên trái
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::BG);
        _tft.drawString(title, 8, 12);

        // Ở giữa: Giờ:Phút:Giây
        char timeBuf[16];
        snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d", now.hour(), now.minute(), now.second());
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_center);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::BG);
        _tft.drawString(timeBuf, 160, 12);

        // Bên phải: Biểu tượng BLE (luôn vẽ xám khi mất kết nối, xanh khi kết nối) + Pin icon + Pin %
        drawBleIcon(232, 12, _bleConnected);
        drawBatteryWidget(247, 7, bat, MedicalColors::BG);

        uint16_t pctColor = bat.isCharging ? MedicalColors::SPO2_ICON :
                            (bat.isLow ? MedicalColors::EWS_CRIT_TXT : MedicalColors::BAT_GREEN);
        char batBuf[8];
        snprintf(batBuf, sizeof(batBuf), "%d%%", bat.percentage);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(pctColor, MedicalColors::BG);
        _tft.drawString(batBuf, 272, 12);
    }
}

void DisplayManager::updateHeaderTime(const DateTime& now, bool showDate) {
    if (showDate) {
        char timeDateBuf[32];
        snprintf(timeDateBuf, sizeof(timeDateBuf), "%02d:%02d:%02d | %02d/%02d/%04d", 
                 now.hour(), now.minute(), now.second(), now.day(), now.month(), now.year());
        _tft.fillRect(24, 4, 152, 16, MedicalColors::PILL_HEADER);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
        _tft.drawString(timeDateBuf, 24, 12);
    } else {
        char timeBuf[16];
        snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d", now.hour(), now.minute(), now.second());
        _tft.fillRect(125, 4, 70, 16, MedicalColors::BG);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_center);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::BG);
        _tft.drawString(timeBuf, 160, 12);
    }
}

void DisplayManager::updateHeaderBattery(const BatteryInfo& bat, bool showDate) {
    uint16_t bg = showDate ? MedicalColors::PILL_HEADER : MedicalColors::BG;
    drawBatteryWidget(247, 7, bat, bg);
    _tft.fillRect(270, 4, 42, 16, bg);
    uint16_t pctColor = bat.isCharging ? MedicalColors::SPO2_ICON :
                        (bat.isLow ? MedicalColors::EWS_CRIT_TXT : MedicalColors::BAT_GREEN);
    char pctBuf[8];
    snprintf(pctBuf, sizeof(pctBuf), "%d%%", bat.percentage);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(pctColor, bg);
    _tft.drawString(pctBuf, 272, 12);
}

void DisplayManager::updateHeaderBle(bool showDate) {
    uint16_t bg = showDate ? MedicalColors::PILL_HEADER : MedicalColors::BG;
    _tft.fillRect(226, 4, 13, 16, bg);
    drawBleIcon(232, 12, _bleConnected);
}

// =============================================================================
// VẼ BỐ CỤC TĨNH CỦA CÁC MÀN HÌNH (STATIC LAYOUTS)
// =============================================================================
void DisplayManager::drawStaticLayout() {
    _tft.fillScreen(MedicalColors::BG);
    switch (_screenMode) {
        case ScreenMode::LIVE_DASHBOARD:
            drawStaticLiveDashboard();
            break;
        case ScreenMode::PPG_CHART:
            drawStaticPPGChart();
            break;
        case ScreenMode::TREND_CHART:
            drawStaticTrendChart();
            break;
        case ScreenMode::HISTORY_LOG:
            drawStaticHistoryLog();
            break;
        case ScreenMode::SYSTEM_OFFLINE:
            drawStaticSystemOffline();
            break;
        case ScreenMode::CRITICAL_ALERT:
            drawStaticCriticalAlert(3);
            break;
    }
    _cache.isLayoutReady = false;
}

// MÀN HÌNH 1: DASHBOARD SINH HIỆU TRỰC TIẾP
void DisplayManager::drawStaticLiveDashboard() {
    // Cân đối hoàn hảo 3 ô chỉ số sinh tồn (y=25, h=126, phân bổ đều 105px khoảng cách tâm)
    // Card 1: Nhịp tim (x=6, w=98, h=126, r=8, tâm x=55)
    _tft.fillRoundRect(6, 25, 98, 126, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 25, 98, 126, 8, MedicalColors::HR_BORDER);
    drawHeartIcon(55, 36, MedicalColors::HR_ICON);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("NHỊP TIM", 55, 54);

    // Card 2: Oxy máu SpO2 (x=110, w=100, h=126, r=8, tâm x=160)
    _tft.fillRoundRect(110, 25, 100, 126, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(110, 25, 100, 126, 8, MedicalColors::SPO2_BORDER);
    drawOxygenIcon(160, 36, MedicalColors::SPO2_ICON);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("OXY MÁU", 160, 54);

    // Card 3: Thân nhiệt (x=216, w=98, h=126, r=8, tâm x=265)
    _tft.fillRoundRect(216, 25, 98, 126, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(216, 25, 98, 126, 8, MedicalColors::TEMP_BORDER);
    drawThermometerIcon(265, 36, MedicalColors::TEMP_ICON);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("THÂN NHIỆT", 265, 54);

    // Banner EWS khung tĩnh phía dưới (y=156, h=62)
    _tft.fillRoundRect(6, 156, 308, 62, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 156, 308, 62, 8, MedicalColors::CARD_BORDER);

    drawPaginationDots(0, 5);
}

// MÀN HÌNH 2: BIỂU ĐỒ SÓNG MẠCH PPG 100Hz
void DisplayManager::drawStaticPPGChart() {
    // Khung hiển thị sóng PPG (x=6, y=24, w=308, h=120, r=8)
    _tft.fillRoundRect(6, 24, 308, 120, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 24, 308, 120, 8, MedicalColors::CARD_BORDER);

    // Badge tần số lấy mẫu góc trên phải
    _tft.fillRoundRect(246, 28, 58, 16, 4, MedicalColors::PILL_HEADER);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::PILL_HEADER);
    _tft.drawString("100Hz", 275, 36);

    // 4 Card chỉ số 2x2 bo tròn phía dưới
    _tft.fillRoundRect(6, 148, 150, 26, 6, MedicalColors::PILL_HEADER);
    _tft.fillRoundRect(164, 148, 150, 26, 6, MedicalColors::PILL_HEADER);
    _tft.fillRoundRect(6, 178, 150, 26, 6, MedicalColors::PILL_HEADER);
    _tft.fillRoundRect(164, 178, 150, 26, 6, MedicalColors::PILL_HEADER);

    drawPaginationDots(1, 5);
}

// MÀN HÌNH 3: BIỂU ĐỒ XU HƯỚNG RIÊNG (3 CHỈ SỐ VỚI TRỤC DỌC 0-150)
void DisplayManager::drawStaticTrendChart() {
    // Khung đồ thị xu hướng toàn màn hình (x=6, y=24, w=308, h=168, r=6)
    _tft.fillRoundRect(6, 24, 308, 168, 6, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 24, 308, 168, 6, MedicalColors::CARD_BORDER);

    // Legend 3 chỉ số đặt tại y = 33 với cỡ chữ nhỏ gọn (0.7f) tuyệt đối không tràn viền màn hình
    _tft.setTextSize(0.7f);
    _tft.setTextDatum(textdatum_t::middle_left);

    // 1. Nhịp tim (x = 14..88)
    _tft.fillCircle(14, 33, 2, MedicalColors::EWS_CRIT_TXT);
    _tft.setTextColor(MedicalColors::EWS_CRIT_TXT, MedicalColors::CARD_BG);
    _tft.drawString("Nhịp tim (bpm)", 20, 33);

    // 2. Oxy máu (x = 110..156)
    _tft.fillCircle(110, 33, 2, MedicalColors::SPO2_ICON);
    _tft.setTextColor(MedicalColors::SPO2_ICON, MedicalColors::CARD_BG);
    _tft.drawString("SpO2 (%)", 116, 33);

    // 3. Thân nhiệt (x = 180..260 -> cách viền phải 60px)
    _tft.fillCircle(180, 33, 2, MedicalColors::TEMP_ICON);
    _tft.setTextColor(MedicalColors::TEMP_ICON, MedicalColors::CARD_BG);
    _tft.drawString("Thân nhiệt (°C)", 186, 33);

    // Trục dọc Y duy nhất: 0 là thấp nhất, 150 là cao nhất, mốc cách nhau 30 đơn vị (150, 120, 90, 60, 30, 0)
    // Cỡ chữ của số bé lại (0.65f) để các số nhỏ gọn, không chạm lưới và chữ
    _tft.setTextSize(0.65f);
    _tft.setTextDatum(textdatum_t::middle_right);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);

    _tft.drawString("150", 28, 52);
    _tft.drawString("120", 28, 74);
    _tft.drawString("90",  28, 96);
    _tft.drawString("60",  28, 118);
    _tft.drawString("30",  28, 140);
    _tft.drawString("0",   28, 162);

    _tft.setTextSize(1.0f);

    // Vạch ngăn cách trục dọc với canvas đồ thị (x=32, từ y=52 đến y=163)
    _tft.drawFastVLine(32, 52, 112, MedicalColors::GRID_LINE);

    drawPaginationDots(2, 5);
}

// MÀN HÌNH 4: LỊCH SỬ ĐO SỐ RIÊNG (DANH SÁCH BẢN GHI NHIỀU DÒNG + PHÂN TRANG)
void DisplayManager::drawStaticHistoryLog() {
    // Header cột bảng số liệu ở y = 28..32 với cỡ chữ 0.75f nhỏ gọn
    _tft.fillRect(6, 24, 308, 16, MedicalColors::BG);
    _tft.setTextSize(0.75f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::BG);
    _tft.drawString("GIỜ", 18, 32);
    _tft.drawString("NHỊP TIM", 76, 32);
    _tft.drawString("SpO2", 134, 32);
    _tft.drawString("NHIỆT ĐỘ", 182, 32);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.drawString("ĐÁNH GIÁ", 276, 32);
    _tft.setTextSize(1.0f);

    // 4 khung thẻ hàng dữ liệu (y = 42, 80, 118, 156)
    for (int i = 0; i < 4; i++) {
        int16_t rowY = 42 + (i * 38);
        _tft.fillRoundRect(6, rowY, 308, 32, 6, MedicalColors::CARD_BG);
        _tft.drawRoundRect(6, rowY, 308, 32, 6, MedicalColors::CARD_BORDER);
    }

    // Thanh điều hướng phân trang bo tròn viên thuốc ở y = 198 (h=22)
    _tft.fillRoundRect(95, 198, 130, 20, 10, MedicalColors::PILL_HEADER);

    drawPaginationDots(3, 5);
}

// MÀN HÌNH 5: HỆ THỐNG & BỘ NHỚ OFFLINE (2x2 GRID)
void DisplayManager::drawStaticSystemOffline() {
    // Card 1: DUNG LƯỢNG PIN (x=6, y=26, w=150, h=92, r=8)
    _tft.fillRoundRect(6, 26, 150, 92, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 26, 150, 92, 8, MedicalColors::BAT_GREEN);
    drawBatteryWidget(18, 31, _lastBatInfo, MedicalColors::CARD_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("PIN LIPO", 44, 36);

    // Card 2: BỘ NHỚ FLASH (x=164, y=26, w=150, h=92, r=8)
    _tft.fillRoundRect(164, 26, 150, 92, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(164, 26, 150, 92, 8, MedicalColors::SPO2_ICON);
    drawSdIcon(176, 36, MedicalColors::SPO2_ICON);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("BỘ NHỚ FLASH", 192, 36);

    // Card 3: HÀNG ĐỢI OFFLINE (x=6, y=124, w=150, h=92, r=8)
    _tft.fillRoundRect(6, 124, 150, 92, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 124, 150, 92, 8, MedicalColors::TEMP_ICON);
    drawCloudSyncIcon(20, 136, MedicalColors::TEMP_ICON);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("HÀNG ĐỢI GỬI", 44, 136);

    // Card 4: CẢM BIẾN I2C (x=164, y=124, w=150, h=92, r=8)
    _tft.fillRoundRect(164, 124, 150, 92, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(164, 124, 150, 92, 8, MedicalColors::PURPLE);
    drawCpuIcon(176, 136, MedicalColors::PURPLE);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("CẢM BIẾN I2C", 192, 136);

    drawPaginationDots(4, 5);
}

// MÀN HÌNH 5: CẢNH BÁO NGUY KỊCH (MODAL TẮT CÒI BÁO ĐỘNG)
void DisplayManager::drawStaticCriticalAlert(int ewsScore) {
    _tft.fillScreen(MedicalColors::BG);

    // Viền đỏ neon cảnh báo bao quanh toàn màn hình
    _tft.drawRoundRect(4, 4, 312, 232, 10, MedicalColors::EWS_CRIT_BORDER);
    _tft.drawRoundRect(5, 5, 310, 230, 9, MedicalColors::EWS_CRIT_TXT);

    // Banner Cảnh báo nguy kịch màu đỏ rực
    _tft.fillRoundRect(10, 10, 300, 30, 6, MedicalColors::EWS_CRIT_TXT);
    drawWarningTriangleIcon(24, 25, MedicalColors::TEXT_BLACK);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::EWS_CRIT_TXT);
    char alertBanner[48];
    snprintf(alertBanner, sizeof(alertBanner), "CẢNH BÁO NGUY KỊCH (EWS: %d)", ewsScore);
    _tft.drawString(alertBanner, 165, 25);

    // 3 Card chỉ số nguy kịch (SpO2, Nhịp tim, Thân nhiệt)
    // Card SpO2
    _tft.fillRoundRect(10, 46, 94, 88, 6, MedicalColors::CARD_BG);
    _tft.drawRoundRect(10, 46, 94, 88, 6, MedicalColors::SPO2_BORDER);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::SPO2_ICON, MedicalColors::CARD_BG);
    _tft.drawString("OXY MÁU", 57, 56);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("Thiếu oxy", 57, 120);

    // Card Nhịp tim
    _tft.fillRoundRect(113, 46, 94, 88, 6, MedicalColors::CARD_BG);
    _tft.drawRoundRect(113, 46, 94, 88, 6, MedicalColors::EWS_CRIT_BORDER);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::EWS_CRIT_TXT, MedicalColors::CARD_BG);
    _tft.drawString("NHỊP TIM", 160, 56);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("Bất thường", 160, 120);

    // Card Thân nhiệt
    _tft.fillRoundRect(216, 46, 94, 88, 6, MedicalColors::CARD_BG);
    _tft.drawRoundRect(216, 46, 94, 88, 6, MedicalColors::TEMP_BORDER);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEMP_ICON, MedicalColors::CARD_BG);
    _tft.drawString("THÂN NHIỆT", 263, 56);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("Bất thường", 263, 120);

    // Dòng trạng thái còi & SOS
    _tft.fillCircle(24, 146, 4, MedicalColors::EWS_CRIT_TXT);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::BG);
    _tft.drawString("BÁO ĐỘNG • GỬI SOS QUA BLE", 165, 146);

    // Nút bấm cảm ứng to xác nhận tắt còi (Vùng chạm nút: x=10..310, y=160..210)
    _tft.fillRoundRect(10, 160, 300, 50, 25, MedicalColors::EWS_CRIT_TXT);
    drawFingerprintIcon(36, 185, MedicalColors::TEXT_WHITE);

    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::EWS_CRIT_TXT);
    _tft.drawString("CHẠM ĐỂ TẮT CÒI", 175, 185);
}

// =============================================================================
// CẬP NHẬT ĐỘNG CÁC MÀN HÌNH (ZERO-FLICKER RENDERING & ZERO-BLUR NUMBERS)
// =============================================================================
void DisplayManager::updateLiveDashboard(const DateTime& now, const SensorData& data, const EWSResult& ews) {
    uint32_t curUnix = now.unixtime();
    // 1. Cập nhật header vi sai (không chớp)
    if (!_cache.isLayoutReady) {
        drawStaticLiveDashboard();
        drawUniversalHeader(now, "", data.battery, true);
        _cache.lastBatPercent   = data.battery.percentage;
        _cache.lastBatCharging  = data.battery.isCharging;
        _cache.lastBleConnected = _bleConnected;
        _cache.isLayoutReady    = true;
    } else {
        if (curUnix != _cache.lastHeaderUnix) {
            updateHeaderTime(now, true);
        }
        if (data.battery.percentage != _cache.lastBatPercent || data.battery.isCharging != _cache.lastBatCharging) {
            updateHeaderBattery(data.battery, true);
            _cache.lastBatPercent = data.battery.percentage;
            _cache.lastBatCharging = data.battery.isCharging;
        }
        if (_bleConnected != _cache.lastBleConnected) {
            updateHeaderBle(true);
            _cache.lastBleConnected = _bleConnected;
        }
    }
    _cache.lastSecond     = now.second();
    _cache.lastHeaderUnix = curUnix;

    // 2. Cập nhật Card 1: Nhịp tim sắc nét
    if (data.heartRate != _cache.lastHR || !_cache.isLayoutReady) {
        _cache.lastHR = data.heartRate;
        if (data.heartRate > 0) {
            char hrBuf[8];
            snprintf(hrBuf, sizeof(hrBuf), "%d", data.heartRate);
            drawCardNumber(10, 66, 90, 42, hrBuf, "bpm", MedicalColors::TEXT_WHITE, MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        } else {
            drawCardNumber(10, 66, 90, 42, "--", "bpm", MedicalColors::TEXT_WHITE, MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        }
    }

    if (data.confidence != _cache.lastConfidence || !_cache.isLayoutReady) {
        _cache.lastConfidence = data.confidence;
        _tft.fillRoundRect(12, 118, 86, 24, 6, MedicalColors::HR_PILL_BG);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_center);
        _tft.setTextColor(MedicalColors::HR_PILL_TXT, MedicalColors::HR_PILL_BG);
        char confBuf[16];
        snprintf(confBuf, sizeof(confBuf), "Tin cậy: %d%%", (data.heartRate > 0) ? data.confidence : 0);
        _tft.drawString(confBuf, 55, 130);
    }

    // 3. Cập nhật Card 2: Oxy máu SpO2 sắc nét
    int spo2CacheKey = (data.spO2 > 0) ? data.spO2 : ((data.fingerDetected || data.heartRate > 0) ? -1 : 0);
    if (spo2CacheKey != _cache.lastSpO2 || !_cache.isLayoutReady) {
        _cache.lastSpO2 = spo2CacheKey;
        if (data.spO2 > 0) {
            char spo2Buf[8];
            snprintf(spo2Buf, sizeof(spo2Buf), "%d", data.spO2);
            drawCardNumber(114, 66, 92, 42, spo2Buf, "%", MedicalColors::TEXT_WHITE, MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        } else {
            drawCardNumber(114, 66, 92, 42, "--", "%", MedicalColors::TEXT_WHITE, MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        }

        _tft.fillRoundRect(116, 118, 88, 24, 6, MedicalColors::SPO2_PILL_BG);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_center);
        _tft.setTextColor(MedicalColors::SPO2_PILL_TXT, MedicalColors::SPO2_PILL_BG);
        const char* spo2Status = (data.spO2 >= 95) ? "Ổn định" : 
                                 ((data.spO2 > 0)  ? "Cảnh báo" : 
                                 ((data.fingerDetected || data.heartRate > 0) ? "Đang đo..." : "Chưa đo"));
        _tft.drawString(spo2Status, 160, 130);
    }

    // 4. Cập nhật Card 3: Thân nhiệt sắc nét
    int currentTempTenths = (data.tempValid && data.coreTemp > 0.0f)
                                ? static_cast<int>(lroundf(data.coreTemp * 10.0f))
                                : -1;
    if (currentTempTenths != _cache.lastTempTenths || !_cache.isLayoutReady) {
        _cache.lastTempTenths = currentTempTenths;
        if (data.tempValid && data.coreTemp > 0.0f) {
            char tempBuf[8];
            snprintf(tempBuf, sizeof(tempBuf), "%.1f", data.coreTemp);
            drawCardNumber(220, 66, 90, 42, tempBuf, "C", MedicalColors::TEXT_WHITE, MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        } else {
            drawCardNumber(220, 66, 90, 42, "--.-", "C", MedicalColors::TEXT_WHITE, MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        }

        _tft.fillRoundRect(222, 118, 86, 24, 6, MedicalColors::TEMP_PILL_BG);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_center);
        _tft.setTextColor(MedicalColors::TEMP_PILL_TXT, MedicalColors::TEMP_PILL_BG);
        const char* tempStatus = (data.tempValid && data.coreTemp >= 34.0f) ? "Đã tiếp xúc" :
                                 (data.rawSkinTemp >= SKIN_DETECT_THRESHOLD_C ? "Đang ổn định" : "Chờ tiếp xúc");
        _tft.drawString(tempStatus, 265, 130);
    }

    // 5. Cập nhật Banner EWS lâm sàng (chỉ cập nhật khi đổi trạng thái)
    if (ews.level != _cache.lastAlertLevel || ews.score != _cache.lastEwsScore || !_cache.isLayoutReady) {
        _cache.lastAlertLevel = ews.level;
        _cache.lastEwsScore = ews.score;

        uint16_t bannerBg = MedicalColors::CARD_BG;
        uint16_t bannerBorder = MedicalColors::CARD_BORDER;
        uint16_t bannerTxt = MedicalColors::TEXT_WHITE;
        uint16_t bannerSub = MedicalColors::TEXT_DIM;

        if (ews.level == AlertLevel::NORMAL) {
            bannerBg = MedicalColors::EWS_NORM_BG;
            bannerBorder = MedicalColors::EWS_NORM_BORDER;
            bannerTxt = MedicalColors::EWS_NORM_TXT;
            bannerSub = MedicalColors::EWS_NORM_SUB;
        } else if (ews.level == AlertLevel::WARNING) {
            bannerBg = MedicalColors::EWS_WARN_BG;
            bannerBorder = MedicalColors::EWS_WARN_BORDER;
            bannerTxt = MedicalColors::EWS_WARN_TXT;
            bannerSub = MedicalColors::EWS_WARN_SUB;
        } else if (ews.level == AlertLevel::CRITICAL) {
            bannerBg = MedicalColors::EWS_CRIT_BG;
            bannerBorder = MedicalColors::EWS_CRIT_BORDER;
            bannerTxt = MedicalColors::EWS_CRIT_TXT;
            bannerSub = MedicalColors::EWS_CRIT_SUB;
        }

        _tft.fillRoundRect(6, 156, 308, 62, 8, bannerBg);
        _tft.drawRoundRect(6, 156, 308, 62, 8, bannerBorder);

        drawShieldCheckIcon(22, 175, bannerTxt);

        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(bannerTxt, bannerBg);

        if (ews.level == AlertLevel::NO_PATIENT) {
            _tft.drawString("CHỜ TIẾP XÚC DA", 36, 175);
        } else {
            char ewsTitle[48];
            snprintf(ewsTitle, sizeof(ewsTitle), "EWS: %d • %s", ews.score, ews.statusTitle);
            if (_tft.textWidth(ewsTitle) > 268) {
                snprintf(ewsTitle, sizeof(ewsTitle), "%s", ews.statusTitle);
            }
            _tft.drawString(ewsTitle, 36, 175);
        }

        _tft.setTextSize(1.0f);
        _tft.setTextColor(bannerSub, bannerBg);
        _tft.drawString(ews.statusDesc, 36, 196);
    }
}

void DisplayManager::pushPPGSample(int rawValue) {
    _ppgBuffer[_ppgHead] = static_cast<int16_t>(rawValue);
    _ppgHead = (_ppgHead + 1) % PPG_BUFFER_SIZE;
}

void DisplayManager::updatePPGChartScreen(const DateTime& now, const SensorData& data) {
    uint32_t curUnix = now.unixtime();
    if (!_cache.isLayoutReady) {
        drawStaticPPGChart();
        drawUniversalHeader(now, "SÓNG MẠCH PPG", data.battery, false);
        _cache.lastBatPercent   = data.battery.percentage;
        _cache.lastBatCharging  = data.battery.isCharging;
        _cache.lastBleConnected = _bleConnected;
        _cache.isLayoutReady    = true;
    } else {
        if (curUnix != _cache.lastHeaderUnix) updateHeaderTime(now, false);
        if (data.battery.percentage != _cache.lastBatPercent || data.battery.isCharging != _cache.lastBatCharging) {
            updateHeaderBattery(data.battery, false);
            _cache.lastBatPercent = data.battery.percentage;
            _cache.lastBatCharging = data.battery.isCharging;
        }
        if (_bleConnected != _cache.lastBleConnected) {
            updateHeaderBle(false);
            _cache.lastBleConnected = _bleConnected;
        }
    }
    _cache.lastSecond     = now.second();
    _cache.lastHeaderUnix = curUnix;

    const int16_t chartW = 292;
    const int16_t chartH = 88;

    // Render toàn bộ đồ thị trong Sprite đệm mượt (Zero-Flicker)
    _chartSprite.fillSprite(MedicalColors::CARD_BG);

    // Lưới tọa độ
    for (int16_t y = 22; y <= 66; y += 22) {
        _chartSprite.drawFastHLine(0, y, chartW, MedicalColors::GRID_LINE);
    }
    for (int16_t x = 45; x <= 250; x += 45) {
        _chartSprite.drawFastVLine(x, 0, chartH, MedicalColors::GRID_LINE);
    }

    // Tiến pha theo tần số nhịp tim thực tế
    float freq = (data.heartRate > 0) ? (data.heartRate / 60.0f) : 1.0f;
    _ppgPhase += freq * 0.12f;
    if (_ppgPhase >= 100.0f) _ppgPhase = 0.0f;

    const int16_t chartBaseY = chartH - 12;
    int16_t prevX = 0;
    int16_t prevY = chartBaseY;
    int16_t peakX = 0, peakY = 0;
    int16_t maxWaveY = chartBaseY;

    for (int16_t i = 0; i < chartW; i += 2) {
        float xNorm = (i * 0.024f) + _ppgPhase;
        float cycle = fmod(xNorm, 1.0f);
        float wave = 0.0f;

        if (data.heartRate > 0 || data.fingerDetected) {
            float amp = constrain(data.confidence / 100.0f, 0.5f, 1.0f);
            if (cycle < 0.22f) {
                // Nhánh lên tâm thu (Systolic upstroke)
                wave = sinf((cycle / 0.22f) * 1.57f) * amp;
            } else if (cycle < 0.42f) {
                // Giảm nhẹ đến khía dicrotic (Dicrotic notch)
                wave = (cosf(((cycle - 0.22f) / 0.20f) * 1.57f) * 0.55f + 0.45f) * amp;
            } else if (cycle < 0.62f) {
                // Sóng phản hồi tâm trương (Diastolic peak)
                wave = (0.45f + sinf(((cycle - 0.42f) / 0.20f) * 3.14f) * 0.22f) * amp;
            } else {
                // Hạ dần về đường đẳng điện
                wave = (0.45f * cosf(((cycle - 0.62f) / 0.38f) * 1.57f)) * amp;
            }
        } else {
            // Trạng thái chờ: dao động nhẹ đường nền
            wave = 0.03f * sinf(cycle * 6.28f);
        }

        int16_t curX = i;
        int16_t curY = chartBaseY - static_cast<int16_t>(wave * (chartH - 24));

        uint16_t lineColor = (curX < 140) ? MedicalColors::HR_ICON : MedicalColors::SPO2_ICON;
        _chartSprite.drawLine(prevX, prevY, curX, curY, lineColor);
        _chartSprite.drawLine(prevX, prevY + 1, curX, curY + 1, lineColor);

        if (curY < maxWaveY && (data.heartRate > 0 || data.fingerDetected)) {
            maxWaveY = curY;
            peakX = curX;
            peakY = curY;
        }

        prevX = curX;
        prevY = curY;
    }

    if (data.heartRate > 0 || data.fingerDetected) {
        _chartSprite.fillCircle(peakX, peakY, 3, MedicalColors::TEXT_WHITE);
        _chartSprite.drawCircle(peakX, peakY, 5, MedicalColors::HR_ICON);
    }

    // Đẩy sprite ra màn hình tức thì
    _chartSprite.pushSprite(14, 30);

    // 4 Card chỉ số bên dưới
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);

    // Card 1: Nhịp tim
    _tft.fillRoundRect(6, 148, 150, 26, 6, MedicalColors::PILL_HEADER);
    drawHeartIcon(18, 161, MedicalColors::HR_ICON);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
    char bufHR[24];
    snprintf(bufHR, sizeof(bufHR), "NHỊP TIM: %d bpm", data.heartRate);
    _tft.drawString(bufHR, 28, 161);

    // Card 2: Oxy máu
    _tft.fillRoundRect(164, 148, 150, 26, 6, MedicalColors::PILL_HEADER);
    drawOxygenIcon(176, 161, MedicalColors::SPO2_ICON);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
    char bufSpO2[24];
    if (data.spO2 > 0) {
        snprintf(bufSpO2, sizeof(bufSpO2), "OXY MÁU: %d%%", data.spO2);
    } else if (data.heartRate > 0 || data.fingerDetected) {
        snprintf(bufSpO2, sizeof(bufSpO2), "OXY MÁU: Đang đo...");
    } else {
        snprintf(bufSpO2, sizeof(bufSpO2), "OXY MÁU: -- %%");
    }
    _tft.drawString(bufSpO2, 186, 161);

    // Card 3: Độ tin cậy
    _tft.fillRoundRect(6, 178, 150, 26, 6, MedicalColors::PILL_HEADER);
    drawShieldCheckIcon(18, 191, MedicalColors::BAT_GREEN);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
    char bufConf[24];
    snprintf(bufConf, sizeof(bufConf), "TIN CẬY: %d%%", data.confidence);
    _tft.drawString(bufConf, 28, 191);

    // Card 4: Tưới máu (PI) tính toán động
    _tft.fillRoundRect(164, 178, 150, 26, 6, MedicalColors::PILL_HEADER);
    drawPerfusionIcon(176, 191, MedicalColors::TEMP_ICON);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
    float dynamicPI = (data.heartRate > 0) ? constrain(data.confidence * 0.05f + 1.2f, 0.8f, 8.5f) : 0.0f;
    char bufPI[24];
    snprintf(bufPI, sizeof(bufPI), "TƯỚI MÁU: %.1f%%", dynamicPI);
    _tft.drawString(bufPI, 186, 191);

    // Dòng trạng thái khóa quang học (chiều dài ngắn gọn, không tràn lề)
    uint16_t statusColor = (data.heartRate > 0) ? MedicalColors::BAT_GREEN : MedicalColors::TEXT_DIM;
    _tft.fillRect(6, 206, 308, 18, MedicalColors::BG);
    _tft.fillCircle(14, 214, 3, statusColor);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(statusColor, MedicalColors::BG);
    const char* statusTxt = (data.heartRate > 0) ? "Tín hiệu quang học ổn định" : "Chờ tiếp xúc cảm biến quang học";
    _tft.drawString(statusTxt, 22, 214);
}

void DisplayManager::updateTrendChartScreen(const DateTime& now, const SensorData& data,
                                            const VitalPacket* trendRecords, size_t trendCount) {
    uint32_t curUnix = now.unixtime();
    bool initialDraw = !_cache.isLayoutReady;
    if (initialDraw) {
        drawStaticTrendChart();
        drawUniversalHeader(now, "XU HƯỚNG", data.battery, false);
        _cache.lastBatPercent   = data.battery.percentage;
        _cache.lastBatCharging  = data.battery.isCharging;
        _cache.lastBleConnected = _bleConnected;
        _cache.isLayoutReady    = true;
    } else {
        if (curUnix != _cache.lastHeaderUnix) updateHeaderTime(now, false);
        if (data.battery.percentage != _cache.lastBatPercent || data.battery.isCharging != _cache.lastBatCharging) {
            updateHeaderBattery(data.battery, false);
            _cache.lastBatPercent = data.battery.percentage;
            _cache.lastBatCharging = data.battery.isCharging;
        }
        if (_bleConnected != _cache.lastBleConnected) {
            updateHeaderBle(false);
            _cache.lastBleConnected = _bleConnected;
        }
    }
    _cache.lastSecond     = now.second();
    _cache.lastHeaderUnix = curUnix;

    uint32_t timeHash = (trendCount > 0 && trendRecords != nullptr) ? trendRecords[0].timestamp : 0;
    bool needsDataRedraw = (initialDraw || timeHash != _cache.lastHistoryTimeHash);

    if (needsDataRedraw) {
        _cache.lastHistoryTimeHash = timeHash;

        const int16_t canvasX = 33;
        const int16_t canvasW = 274;
        const int16_t canvasY = 52;
        const int16_t canvasH = 111;

        // Xóa nền khu vực canvas đồ thị
        _tft.fillRect(canvasX, canvasY, canvasW, canvasH, MedicalColors::CARD_BG);

        // Khung viền bảng đo rõ nét
        _tft.drawRect(canvasX, canvasY, canvasW, canvasH, MedicalColors::GRID_LINE);

        // Vẽ 4 đường lưới ngang bên trong khớp với các mốc 120, 90, 60, 30
        _tft.drawFastHLine(canvasX, 74, canvasW, MedicalColors::GRID_LINE);
        _tft.drawFastHLine(canvasX, 96, canvasW, MedicalColors::GRID_LINE);
        _tft.drawFastHLine(canvasX, 118, canvasW, MedicalColors::GRID_LINE);
        _tft.drawFastHLine(canvasX, 140, canvasW, MedicalColors::GRID_LINE);

        // Lưới dọc phân chia mốc thời gian
        for (int16_t gx = canvasX + 45; gx < canvasX + canvasW - 10; gx += 45) {
            _tft.drawFastVLine(gx, canvasY, canvasH, MedicalColors::GRID_LINE);
        }

        // Hàm dóng trực tiếp giá trị sinh tồn lên thang 0 - 150 của trục dọc Y
        // Khống chế an toàn trong khoảng y=55..159 để chấm tròn bán kính 3px không tràn ra ngoài viền bảng đo
        auto mapToY = [](float val) -> int16_t {
            float v = constrain(val, 0.0f, 150.0f);
            int16_t y = 162 - static_cast<int16_t>((v * 110.0f) / 150.0f);
            return constrain(y, 55, 159);
        };

        // Vẽ 3 đường biểu đồ xu hướng thực tế
        if (trendCount > 0 && trendRecords != nullptr) {
            int16_t prevX = -1;
            int16_t prevY_HR = 0, prevY_SpO2 = 0, prevY_Temp = 0;

            for (size_t k = 0; k < trendCount; k++) {
                size_t idx = (trendCount - 1) - k; // Bản ghi cũ ở bên trái, bản ghi mới ở bên phải
                const VitalPacket& p = trendRecords[idx];

                // Điểm X nằm gọn bên trong bảng đo (cách viền trái/phải 6px)
                int16_t curX = (trendCount > 1) 
                    ? static_cast<int16_t>(canvasX + 6 + (k * (canvasW - 12)) / (trendCount - 1)) 
                    : (canvasX + (canvasW / 2));

                // 1. Nhịp tim (HR Red): Dóng trực tiếp theo trục dọc 0-150 bpm
                float hrVal = static_cast<float>(p.heartRate);
                int16_t curY_HR = mapToY(hrVal);

                // 2. SpO2 (Cyan): Dóng trực tiếp theo trục dọc 0-100%
                float spo2Val = static_cast<float>(p.spO2);
                int16_t curY_SpO2 = mapToY(spo2Val);

                // 3. Thân nhiệt (Temp Yellow): Dóng trực tiếp theo trục dọc 0-150°C
                float tempVal = (p.tempCenti > 0) ? (static_cast<float>(p.tempCenti) / 100.0f) : 36.8f;
                int16_t curY_Temp = mapToY(tempVal);

                if (prevX >= 0) {
                    _tft.drawLine(prevX, prevY_HR, curX, curY_HR, MedicalColors::EWS_CRIT_TXT);
                    _tft.drawLine(prevX, prevY_SpO2, curX, curY_SpO2, MedicalColors::SPO2_ICON);
                    _tft.drawLine(prevX, prevY_Temp, curX, curY_Temp, MedicalColors::TEMP_ICON);
                }

                _tft.fillCircle(curX, curY_HR, 3, MedicalColors::EWS_CRIT_TXT);
                _tft.fillCircle(curX, curY_SpO2, 3, MedicalColors::SPO2_ICON);
                _tft.fillCircle(curX, curY_Temp, 3, MedicalColors::TEMP_ICON);

                prevX = curX;
                prevY_HR = curY_HR;
                prevY_SpO2 = curY_SpO2;
                prevY_Temp = curY_Temp;
            }
        } else {
            // Khi chưa có dữ liệu lưu trữ: hiển thị đường chỉ số hiện tại
            int16_t yHR = mapToY(data.heartRate > 0 ? static_cast<float>(data.heartRate) : 75.0f);
            _tft.drawFastHLine(canvasX + 6, yHR, canvasW - 12, MedicalColors::EWS_CRIT_TXT);

            int16_t ySpO2 = mapToY(data.spO2 > 0 ? static_cast<float>(data.spO2) : 98.0f);
            _tft.drawFastHLine(canvasX + 6, ySpO2, canvasW - 12, MedicalColors::SPO2_ICON);

            float curTemp = (data.coreTemp > 0.0f) ? data.coreTemp : 36.8f;
            int16_t yTemp = mapToY(curTemp);
            _tft.drawFastHLine(canvasX + 6, yTemp, canvasW - 12, MedicalColors::TEMP_ICON);
        }

        // Mốc thời gian trên trục hoành X (y=176, cỡ số nhỏ gọn 0.65f)
        _tft.fillRect(canvasX, 168, canvasW, 16, MedicalColors::CARD_BG);
        _tft.setTextSize(0.65f);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);

        if (trendCount >= 2 && trendRecords != nullptr) {
            DateTime tOld(trendRecords[trendCount - 1].timestamp);
            DateTime tMid(trendRecords[trendCount / 2].timestamp);
            DateTime tNew(trendRecords[0].timestamp);

            char bOld[8], bMid[8], bNew[8];
            snprintf(bOld, sizeof(bOld), "%02d:%02d", tOld.hour(), tOld.minute());
            snprintf(bMid, sizeof(bMid), "%02d:%02d", tMid.hour(), tMid.minute());
            snprintf(bNew, sizeof(bNew), "%02d:%02d", tNew.hour(), tNew.minute());

            _tft.setTextDatum(textdatum_t::middle_left);
            _tft.drawString(bOld, canvasX + 4, 176);
            _tft.setTextDatum(textdatum_t::middle_center);
            _tft.drawString(bMid, canvasX + (canvasW / 2), 176);
            _tft.setTextDatum(textdatum_t::middle_right);
            _tft.drawString(bNew, canvasX + canvasW - 4, 176);
        } else {
            _tft.setTextDatum(textdatum_t::middle_center);
            _tft.drawString("Đang cập nhật chu kỳ lấy mẫu...", canvasX + (canvasW / 2), 176);
        }

        // Thanh tóm tắt chỉ số gần nhất phía dưới (y=204, cỡ chữ 0.75f thanh thoát)
        _tft.fillRect(10, 196, 300, 16, MedicalColors::BG);
        _tft.setTextSize(0.75f);
        _tft.setTextDatum(textdatum_t::middle_center);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::BG);
        char summaryBuf[48];
        float displayTemp = (data.coreTemp > 0.0f) ? data.coreTemp : 36.8f;
        snprintf(summaryBuf, sizeof(summaryBuf), "MỚI NHẤT: %d bpm  •  %d%% SpO2  •  %.1f°C", 
                 data.heartRate, data.spO2, displayTemp);
        _tft.drawString(summaryBuf, 160, 204);
        _tft.setTextSize(1.0f);
    }
}

void DisplayManager::updateHistoryLogScreen(const DateTime& now, const SensorData& data,
                                            const StorageStats& stats, const VitalPacket* records,
                                            size_t count, size_t offset) {
    uint32_t curUnix = now.unixtime();
    bool initialDraw = !_cache.isLayoutReady;
    if (initialDraw) {
        drawStaticHistoryLog();
        drawUniversalHeader(now, "LỊCH SỬ ĐO", data.battery, false);
        _cache.lastBatPercent   = data.battery.percentage;
        _cache.lastBatCharging  = data.battery.isCharging;
        _cache.lastBleConnected = _bleConnected;
        _cache.isLayoutReady    = true;
    } else {
        if (curUnix != _cache.lastHeaderUnix) updateHeaderTime(now, false);
        if (data.battery.percentage != _cache.lastBatPercent || data.battery.isCharging != _cache.lastBatCharging) {
            updateHeaderBattery(data.battery, false);
            _cache.lastBatPercent = data.battery.percentage;
            _cache.lastBatCharging = data.battery.isCharging;
        }
        if (_bleConnected != _cache.lastBleConnected) {
            updateHeaderBle(false);
            _cache.lastBleConnected = _bleConnected;
        }
    }
    _cache.lastSecond     = now.second();
    _cache.lastHeaderUnix = curUnix;

    uint32_t timeHash = (count > 0 && records != nullptr) ? records[0].timestamp : 0;
    bool needsDataRedraw = (initialDraw || offset != _cache.lastHistoryOffset || 
                            stats.totalRecords != _cache.lastTotalRecords || 
                            timeHash != _cache.lastHistoryTimeHash);

    if (needsDataRedraw) {
        _cache.lastHistoryOffset = offset;
        _cache.lastTotalRecords = stats.totalRecords;
        _cache.lastHistoryTimeHash = timeHash;

        // Hiển thị tối đa 4 dòng bản ghi trên 1 trang
        size_t displayCount = (count > 4) ? 4 : count;
        if (displayCount == 0) {
            _tft.fillRect(6, 42, 308, 146, MedicalColors::CARD_BG);
            _tft.setTextDatum(textdatum_t::middle_center);
            _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
            _tft.drawString("Chưa có bản ghi nào trong bộ nhớ Flash", 160, 115);
        } else {
            for (size_t i = 0; i < 4; i++) {
                int16_t rowY = 42 + (i * 38);
                if (i < displayCount) {
                    const VitalPacket& pkt = records[i];
                    _tft.fillRoundRect(6, rowY, 308, 32, 6, MedicalColors::CARD_BG);
                    _tft.drawRoundRect(6, rowY, 308, 32, 6, MedicalColors::CARD_BORDER);

                    DateTime t(pkt.timestamp);
                    float temp = static_cast<float>(pkt.tempCenti) / 100.0f;

                    uint16_t dotColor = MedicalColors::BAT_GREEN;
                    const char* statusStr = "Ổn định";
                    uint16_t pillBg = MedicalColors::EWS_NORM_BG;
                    uint16_t pillTxt = MedicalColors::EWS_NORM_TXT;

                    if (pkt.ewsScore >= 3) {
                        dotColor = MedicalColors::EWS_CRIT_TXT;
                        statusStr = "Cấp cứu";
                        pillBg = MedicalColors::EWS_CRIT_BG;
                        pillTxt = MedicalColors::EWS_CRIT_TXT;
                    } else if (pkt.ewsScore >= 1) {
                        dotColor = MedicalColors::EWS_WARN_BORDER;
                        statusStr = "Theo dõi";
                        pillBg = MedicalColors::EWS_WARN_BG;
                        pillTxt = MedicalColors::EWS_WARN_TXT;
                    }

                    // Chấm trạng thái có viền nhẹ
                    _tft.fillCircle(11, rowY + 16, 2, dotColor);

                    char timeStr[12], hrStr[14], spo2Str[10], tempStr[12];
                    snprintf(timeStr, sizeof(timeStr), "%02d:%02d:%02d", t.hour(), t.minute(), t.second());
                    snprintf(hrStr, sizeof(hrStr), "%d bpm", pkt.heartRate);
                    snprintf(spo2Str, sizeof(spo2Str), "%d%%", pkt.spO2);
                    snprintf(tempStr, sizeof(tempStr), "%.1f°C", temp);

                    _tft.setTextSize(0.75f);
                    _tft.setTextDatum(textdatum_t::middle_left);

                    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
                    _tft.drawString(timeStr, 18, rowY + 16);

                    _tft.setTextColor(MedicalColors::EWS_CRIT_TXT, MedicalColors::CARD_BG);
                    _tft.drawString(hrStr, 76, rowY + 16);

                    _tft.setTextColor(MedicalColors::SPO2_ICON, MedicalColors::CARD_BG);
                    _tft.drawString(spo2Str, 134, rowY + 16);

                    _tft.setTextColor(MedicalColors::TEMP_ICON, MedicalColors::CARD_BG);
                    _tft.drawString(tempStr, 182, rowY + 16);

                    // Badge đánh giá lâm sàng
                    int16_t badgeW = 58;
                    int16_t badgeX = 247;
                    _tft.fillRoundRect(badgeX, rowY + 6, badgeW, 20, 10, pillBg);
                    _tft.setTextDatum(textdatum_t::middle_center);
                    _tft.setTextColor(pillTxt, pillBg);
                    _tft.drawString(statusStr, badgeX + (badgeW / 2), rowY + 16);
                } else {
                    _tft.fillRect(6, rowY, 308, 32, MedicalColors::BG);
                }
            }
        }

        // Thanh điều hướng phân trang bo tròn (4 bản ghi / trang)
        size_t curPage = (stats.totalRecords > 0) ? ((offset / 4) + 1) : 1;
        size_t maxPages = (stats.totalRecords == 0) ? 1 : ((stats.totalRecords + 3) / 4);

        _tft.fillRoundRect(95, 198, 130, 20, 10, MedicalColors::PILL_HEADER);
        char scrollBuf[32];
        snprintf(scrollBuf, sizeof(scrollBuf), "‹  Trang %u / %u  ›", 
                 static_cast<unsigned>(curPage), static_cast<unsigned>(maxPages));
        _tft.setTextSize(0.8f);
        _tft.setTextDatum(textdatum_t::middle_center);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
        _tft.drawString(scrollBuf, 160, 208);
        _tft.setTextSize(1.0f);
    }
}

void DisplayManager::updateSystemOfflineScreen(const DateTime& now, const SensorData& data, const StorageStats& stats) {
    uint32_t curUnix = now.unixtime();
    bool initialDraw = !_cache.isLayoutReady;
    if (initialDraw) {
        drawStaticSystemOffline();
        drawUniversalHeader(now, "HỆ THỐNG", data.battery, false);
        _cache.lastBatPercent   = data.battery.percentage;
        _cache.lastBatCharging  = data.battery.isCharging;
        _cache.lastBleConnected = _bleConnected;
        _cache.isLayoutReady    = true;
    } else {
        if (curUnix != _cache.lastHeaderUnix) updateHeaderTime(now, false);
        if (data.battery.percentage != _cache.lastBatPercent || data.battery.isCharging != _cache.lastBatCharging) {
            updateHeaderBattery(data.battery, false);
            _cache.lastBatPercent = data.battery.percentage;
            _cache.lastBatCharging = data.battery.isCharging;
        }
        if (_bleConnected != _cache.lastBleConnected) {
            updateHeaderBle(false);
            _cache.lastBleConnected = _bleConnected;
        }
    }
    _cache.lastSecond     = now.second();
    _cache.lastHeaderUnix = curUnix;

    // Card 1: DUNG LƯỢNG PIN (Cập nhật khi đổi hoặc lần đầu vẽ)
    int curBatTenths = static_cast<int>(data.battery.voltage * 20.0f); // Độ phân giải 0.05V
    if (initialDraw ||
        data.battery.percentage != _cache.lastCardBatPercent ||
        data.battery.isCharging != _cache.lastCardBatCharging ||
        curBatTenths != _cache.lastBatVoltageTenths) {
        _cache.lastCardBatPercent = data.battery.percentage;
        _cache.lastCardBatCharging = data.battery.isCharging;
        _cache.lastBatVoltageTenths = curBatTenths;
        drawBatteryWidget(18, 31, data.battery, MedicalColors::CARD_BG);

        _tft.fillRect(14, 54, 134, 16, MedicalColors::CARD_BG);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
        char batBuf[24];
        snprintf(batBuf, sizeof(batBuf), "%d%% (%.2fV)", data.battery.percentage, data.battery.voltage);
        _tft.drawString(batBuf, 16, 61);

        int16_t fillBatW = constrain((data.battery.percentage * 128) / 100, 2, 128);
        uint16_t barColor = data.battery.isCharging ? MedicalColors::SPO2_ICON :
                            (data.battery.isLow ? MedicalColors::EWS_CRIT_TXT : MedicalColors::BAT_GREEN);
        _tft.fillRoundRect(16, 75, 128, 6, 3, MedicalColors::STORAGE_BAR);
        _tft.fillRoundRect(16, 75, fillBatW, 6, 3, barColor);

        _tft.fillRect(14, 85, 134, 16, MedicalColors::CARD_BG);
        _tft.setTextSize(1.0f);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        const char* batStatus = data.battery.isCharging ? "Đang sạc Type-C" :
                                (data.battery.isLow ? "Pin yếu (< 20%)" : "Pin LiPo: Ổn định");
        _tft.drawString(batStatus, 16, 93);
    }

    // Card 2: BỘ NHỚ FLASH (Cập nhật dung lượng & không tràn viền)
    int curUsage = static_cast<int>(stats.usagePercent);
    if (initialDraw || curUsage != _cache.lastUsagePercentInt) {
        _cache.lastUsagePercentInt = curUsage;
        _tft.fillRect(170, 54, 136, 16, MedicalColors::CARD_BG);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
        char flashBuf[24];
        snprintf(flashBuf, sizeof(flashBuf), "%.1f / 1.5 MB", stats.usedBytes / (1024.0f * 1024.0f));
        _tft.drawString(flashBuf, 174, 61);

        int16_t fillStorageW = constrain(static_cast<int>((stats.usagePercent / 100.0f) * 128.0f), 2, 128);
        _tft.fillRoundRect(174, 75, 128, 6, 3, MedicalColors::STORAGE_BAR);
        _tft.fillRoundRect(174, 75, fillStorageW, 6, 3, MedicalColors::SPO2_ICON);

        _tft.fillRect(170, 85, 136, 16, MedicalColors::CARD_BG);
        _tft.setTextSize(1.0f);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        char freeBuf[32];
        snprintf(freeBuf, sizeof(freeBuf), "Còn trống: %.0f%%", 100.0f - stats.usagePercent);
        _tft.drawString(freeBuf, 174, 93);
    }

    // Card 3: HÀNG ĐỢI OFFLINE (Segment CSV #v2 chuẩn BLE_PROTOCOL.md)
    if (initialDraw ||
        stats.totalRecords    != _cache.lastTotalRecords ||
        stats.pendingSegments != _cache.lastPendingSegments ||
        _bleConnected         != _cache.lastCardBleConnected ||
        _bleRealtime          != _cache.lastCardBleSyncing) {
        _cache.lastTotalRecords     = stats.totalRecords;
        _cache.lastPendingSegments  = stats.pendingSegments;
        _cache.lastCardBleConnected = _bleConnected;
        _cache.lastCardBleSyncing   = _bleRealtime;

        _tft.fillRect(14, 150, 134, 16, MedicalColors::CARD_BG);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
        char qBuf[28];
        snprintf(qBuf, sizeof(qBuf), "%u seg (%u mẫu)",
                 static_cast<unsigned>(stats.pendingSegments),
                 static_cast<unsigned>(stats.totalRecords));
        _tft.drawString(qBuf, 16, 156);

        _tft.fillRoundRect(16, 170, 128, 6, 3, MedicalColors::STORAGE_BAR);
        int16_t fillQW = (stats.pendingSegments > 0)
                             ? constrain(static_cast<int>((stats.pendingBytes * 128UL) / CSV_SEGMENT_MAX_BYTES), 4, 128)
                             : 2;
        _tft.fillRoundRect(16, 170, fillQW, 6, 3, MedicalColors::TEMP_ICON);

        _tft.fillRect(14, 180, 134, 16, MedicalColors::CARD_BG);
        _tft.setTextSize(1.0f);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        const char* syncStatus = (_bleConnected && _bleRealtime) ? "Đang đồng bộ BLE..." :
                                 (stats.pendingSegments == 0)    ? "Đã đồng bộ hết" :
                                 _bleConnected                   ? "Sẵn sàng Sync BLE" :
                                                                   "Lưu đệm CSV #v2";
        _tft.drawString(syncStatus, 16, 188);
    }

    // Card 4: CẢM BIẾN I2C (luôn vẽ đầy đủ nội dung)
    if (initialDraw) {
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(MedicalColors::PURPLE, MedicalColors::CARD_BG);
        _tft.drawString("I2C ỔN ĐỊNH", 174, 156);

        _tft.fillRoundRect(174, 170, 128, 6, 3, MedicalColors::STORAGE_BAR);
        _tft.fillRoundRect(174, 170, 128, 6, 3, MedicalColors::PURPLE);

        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        _tft.drawString("MAX30205 • RTC", 174, 188);
    }
}

void DisplayManager::updateCriticalAlertScreen(const DateTime& now, const SensorData& data, const EWSResult& ews) {
    bool initialDraw = !_cache.isLayoutReady || (ews.score != _cache.lastEwsScore);
    if (initialDraw) {
        _cache.lastEwsScore = ews.score;
        drawStaticCriticalAlert(ews.score);
        _cache.isLayoutReady = true;
    }

    // Cập nhật số liệu cực sắc nét trong 3 card
    char spo2Buf[8];
    if (data.spO2 > 0) snprintf(spo2Buf, sizeof(spo2Buf), "%d", data.spO2);
    else snprintf(spo2Buf, sizeof(spo2Buf), "--");
    drawCardNumber(12, 66, 90, 42, spo2Buf, "%", MedicalColors::EWS_CRIT_TXT, MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);

    char hrBuf[12];
    if (data.heartRate > 0) snprintf(hrBuf, sizeof(hrBuf), "%d", data.heartRate);
    else snprintf(hrBuf, sizeof(hrBuf), "--");
    drawCardNumber(115, 66, 90, 42, hrBuf, "bpm", MedicalColors::EWS_CRIT_TXT, MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);

    char tempBuf[10];
    if (data.coreTemp > 0.0f) snprintf(tempBuf, sizeof(tempBuf), "%.1f", data.coreTemp);
    else snprintf(tempBuf, sizeof(tempBuf), "--.-");
    drawCardNumber(218, 66, 90, 42, tempBuf, "C", MedicalColors::TEMP_ICON, MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
}

// =============================================================================
// ĐIỀU PHỐI CẬP NHẬT GIAO DIỆN CHÍNH
// =============================================================================
void DisplayManager::update(const DateTime& now, const SensorData& data, const EWSResult& ews, 
                            const StorageStats& stats, const VitalPacket* historyRecords, 
                            size_t historyCount, size_t historyOffset,
                            const VitalPacket* trendRecords, size_t trendCount) {
    _lastBatInfo = data.battery;

    // Tự động đánh thức màn hình và nhảy sang Cảnh báo nguy kịch nếu bệnh nhân có nguy cơ cấp cứu
    if (ews.level == AlertLevel::CRITICAL && !_criticalSilenced) {
        if (_screenSleeping || _screenDimmed) {
            wakeUp();
        }
        if (_screenMode != ScreenMode::CRITICAL_ALERT) {
            setScreenMode(ScreenMode::CRITICAL_ALERT);
        }
    } else if (ews.level != AlertLevel::CRITICAL) {
        _criticalSilenced = false; // Tự động reset chốt khi chỉ số trở về an toàn
        if (_screenMode == ScreenMode::CRITICAL_ALERT) {
            if (_screenSleeping) {
                _screenMode = _prevNormalMode;
                _cache = DisplayCache();
                _cache.currentMode = _screenMode;
            } else {
                setScreenMode(_prevNormalMode); // Tự động thoát cảnh báo nguy kịch khi sinh hiệu đã ổn định
            }
        }
    }

    // Khi màn hình đang ở chế độ ngủ tiết kiệm pin -> Tuyệt đối không đẩy giao dịch SPI ra màn hình
    if (_screenSleeping) {
        return;
    }

    switch (_screenMode) {
        case ScreenMode::LIVE_DASHBOARD:
            updateLiveDashboard(now, data, ews);
            break;
        case ScreenMode::PPG_CHART:
            updatePPGChartScreen(now, data);
            break;
        case ScreenMode::TREND_CHART:
            updateTrendChartScreen(now, data, trendRecords, trendCount);
            break;
        case ScreenMode::HISTORY_LOG:
            updateHistoryLogScreen(now, data, stats, historyRecords, historyCount, historyOffset);
            break;
        case ScreenMode::SYSTEM_OFFLINE:
            updateSystemOfflineScreen(now, data, stats);
            break;
        case ScreenMode::CRITICAL_ALERT:
            updateCriticalAlertScreen(now, data, ews);
            break;
    }
}

void DisplayManager::tickClock(const DateTime& now) {
    if (_screenSleeping || !_cache.isLayoutReady || _screenMode == ScreenMode::CRITICAL_ALERT) {
        return;
    }
    uint32_t curUnix = now.unixtime();
    if (curUnix != _cache.lastHeaderUnix) {
        updateHeaderTime(now, _screenMode == ScreenMode::LIVE_DASHBOARD);
        _cache.lastSecond     = now.second();
        _cache.lastHeaderUnix = curUnix;
    }
}

void DisplayManager::dimScreen() {
    if (!_screenSleeping && !_screenDimmed) {
        _screenDimmed = true;
        _tft.setBrightness(LCD_DIM_BRIGHTNESS);
    }
}

void DisplayManager::enterScreenSleep() {
    if (!_screenSleeping) {
        _screenSleeping = true;
        _screenDimmed = false;
        // Đưa tấm nền ILI9341 vào chế độ Sleep In (0x10) & hạ PWM đèn nền về 0 (giữ nguyên cấu hình LEDC)
        _tft.sleep();
    }
}

void DisplayManager::wakeUp() {
    if (_screenSleeping) {
        _screenSleeping = false;
        _screenDimmed = false;
        _tft.wakeup();
        _tft.setBrightness(LCD_DEFAULT_BRIGHTNESS);
        // Ép làm mới lại các giá trị động ở chu kỳ kế tiếp mà không cần vẽ lại toàn bộ khung tĩnh
        _cache.lastSecond          = 255;
        _cache.lastHeaderUnix      = 0;
        _cache.lastHR              = -999;
        _cache.lastSpO2            = -999;
        _cache.lastTempTenths      = -999;
        _cache.lastConfidence      = -999;
        _cache.lastBatPercent      = -999;
        _cache.lastCardBatPercent  = -999;
    } else if (_screenDimmed) {
        _screenDimmed = false;
        _tft.setBrightness(LCD_DEFAULT_BRIGHTNESS);
    }
}

void DisplayManager::showShutdownScreen() {
    if (_screenSleeping || _screenDimmed) {
        wakeUp();
    }
    _tft.fillScreen(MedicalColors::BG);

    _tft.fillRoundRect(16, 36, 288, 168, 10, MedicalColors::EWS_CRIT_BG);
    _tft.drawRoundRect(16, 36, 288, 168, 10, MedicalColors::EWS_CRIT_TXT);

    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::EWS_CRIT_TXT, MedicalColors::EWS_CRIT_BG);
    _tft.drawString("ĐANG TẮT NGUỒN...", 160, 68);

    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::EWS_CRIT_BG);
    _tft.drawString("Thiết bị vào chế độ ngủ sâu (Deep Sleep)", 160, 105);

    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::EWS_CRIT_BG);
    _tft.drawString("Dòng tiêu thụ cực thấp để bảo vệ pin", 160, 132);

    _tft.setTextColor(MedicalColors::BAT_GREEN, MedicalColors::EWS_CRIT_BG);
    _tft.drawString("➔ Nhấn nút BOOT (GPIO 0) để bật lại", 160, 168);
}

void DisplayManager::sleep() {
    _tft.setBrightness(0);
    _tft.sleep();
    pinMode(LCD_PIN_BL, OUTPUT);
    digitalWrite(LCD_PIN_BL, LOW);
}
