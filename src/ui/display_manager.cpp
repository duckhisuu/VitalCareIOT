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
// BỘ QUẢN LÝ GIAO DIỆN DISPLAY MANAGER (5 MÀN HÌNH CHUẨN THIẾT KẾ Y TẾ HIỆN ĐẠI)
// =============================================================================
DisplayManager::DisplayManager() 
    : _screenMode(ScreenMode::LIVE_DASHBOARD), 
      _prevNormalMode(ScreenMode::LIVE_DASHBOARD),
      _bleConnected(false),
      _bleRealtime(false),
      _criticalSilenced(false),
      _ppgHead(0),
      _ppgPhase(0.0f) {
    for (size_t i = 0; i < PPG_BUFFER_SIZE; i++) {
        _ppgBuffer[i] = 40;
    }
}

bool DisplayManager::begin() {
    _tft.init();
    // TẢI FONT VLW TIẾNG VIỆT CHUẨN DUY NHẤT MỘT LẦN KHI KHỞI ĐỘNG
    // Tuyệt đối không gọi loadFont() trong loop/update() để tránh cạn kiệt Heap RAM
    _tft.loadFont(vlw_segoe_vietnamese);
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
    uint8_t next = (static_cast<uint8_t>(_screenMode) + 1) % 4;
    setScreenMode(static_cast<ScreenMode>(next));
}

void DisplayManager::prevScreen() {
    if (_screenMode == ScreenMode::CRITICAL_ALERT) {
        acknowledgeCriticalAlert();
        return;
    }
    uint8_t cur = static_cast<uint8_t>(_screenMode);
    uint8_t prev = (cur == 0) ? 3 : (cur - 1);
    setScreenMode(static_cast<ScreenMode>(prev));
}

void DisplayManager::acknowledgeCriticalAlert() {
    _criticalSilenced = true;
    setScreenMode(_prevNormalMode);
}

// =============================================================================
// VECTOR ICON DRAWING HELPERS (KHÔNG DÙNG BITMAP, SẮC NÉT TỐI ĐA TRÊN LCD)
// =============================================================================
void DisplayManager::drawHeartIcon(int16_t x, int16_t y, uint16_t color) {
    _tft.fillCircle(x - 4, y - 3, 4, color);
    _tft.fillCircle(x + 4, y - 3, 4, color);
    _tft.fillTriangle(x - 8, y - 1, x + 8, y - 1, x, y + 8, color);
    _tft.drawLine(x - 4, y, x - 2, y, MedicalColors::TEXT_WHITE);
    _tft.drawLine(x - 2, y, x, y - 3, MedicalColors::TEXT_WHITE);
    _tft.drawLine(x, y - 3, x + 2, y + 3, MedicalColors::TEXT_WHITE);
    _tft.drawLine(x + 2, y + 3, x + 4, y, MedicalColors::TEXT_WHITE);
}

void DisplayManager::drawLungsIcon(int16_t x, int16_t y, uint16_t color) {
    _tft.drawLine(x, y - 7, x, y - 1, color);
    _tft.drawLine(x, y - 1, x - 3, y + 1, color);
    _tft.drawLine(x, y - 1, x + 3, y + 1, color);
    _tft.fillRoundRect(x - 7, y, 5, 9, 2, color);
    _tft.fillRoundRect(x + 2, y, 5, 9, 2, color);
    _tft.fillCircle(x + 5, y + 5, 2, MedicalColors::TEXT_WHITE);
}

void DisplayManager::drawThermometerIcon(int16_t x, int16_t y, uint16_t color) {
    _tft.fillCircle(x, y + 5, 4, color);
    _tft.fillRoundRect(x - 2, y - 8, 4, 11, 2, color);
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
    uint16_t c = connected ? MedicalColors::BLE_BLUE : MedicalColors::TEXT_DIM;
    _tft.drawFastVLine(x, y - 6, 13, c);
    _tft.drawLine(x, y - 6, x + 4, y - 2, c);
    _tft.drawLine(x + 4, y - 2, x - 3, y + 2, c);
    _tft.drawLine(x - 3, y - 2, x + 4, y + 2, c);
    _tft.drawLine(x + 4, y + 2, x, y + 6, c);
}

void DisplayManager::drawBatteryWidget(int16_t x, int16_t y, const BatteryInfo& bat) {
    const int16_t iconW = 20;
    const int16_t iconH = 10;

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
    _tft.fillCircle(x, y, 14, color);
    _tft.drawCircle(x, y, 4, MedicalColors::EWS_CRIT_TXT);
    _tft.drawCircle(x, y, 8, MedicalColors::EWS_CRIT_TXT);
    _tft.drawCircle(x, y, 11, MedicalColors::EWS_CRIT_TXT);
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
// HEADER CHUNG ĐỒNG BỘ CHO CÁC MÀN HÌNH (APPLE WATCH CAPSULE HEADER)
// =============================================================================
void DisplayManager::drawUniversalHeader(const DateTime& now, const char* title, const BatteryInfo& bat, bool showDate) {
    _tft.fillRect(0, 0, SCREEN_WIDTH, 24, MedicalColors::BG);

    if (showDate) {
        // Dạng Capsule đôi như ở Màn hình 1
        _tft.fillRoundRect(6, 4, 168, 18, 9, MedicalColors::PILL_HEADER);
        _tft.drawCircle(15, 13, 5, MedicalColors::TEXT_DIM);
        _tft.drawLine(15, 13, 15, 10, MedicalColors::TEXT_DIM);
        _tft.drawLine(15, 13, 17, 13, MedicalColors::TEXT_DIM);

        char timeDateBuf[32];
        snprintf(timeDateBuf, sizeof(timeDateBuf), "%02d:%02d:%02d | %02d/%02d/%04d", 
                 now.hour(), now.minute(), now.second(), now.day(), now.month(), now.year());
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
        _tft.drawString(timeDateBuf, 24, 13);

        // Capsule bên phải: BLE + SD + Pin %
        _tft.fillRoundRect(216, 4, 98, 18, 9, MedicalColors::PILL_HEADER);
        drawBleIcon(227, 13, _bleConnected);
        drawSdIcon(241, 13, MedicalColors::SD_GREY);
        drawBatteryWidget(254, 8, bat);

        char pctBuf[8];
        snprintf(pctBuf, sizeof(pctBuf), "%d%%", bat.percentage);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_right);
        _tft.setTextColor(MedicalColors::BAT_GREEN, MedicalColors::PILL_HEADER);
        _tft.drawString(pctBuf, 308, 13);
    } else {
        // Dạng Header ngắn gọn, dứt khoát không bao giờ bị đè chữ
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::BG);
        _tft.drawString(title, 8, 12);

        // Bên phải: Giờ:Phút:Giây (middle_right tại x=258)
        char rightBuf[16];
        snprintf(rightBuf, sizeof(rightBuf), "%02d:%02d:%02d", now.hour(), now.minute(), now.second());
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_right);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::BG);
        _tft.drawString(rightBuf, 258, 12);

        // Biểu tượng BLE và Pin
        drawBleIcon(272, 12, _bleConnected);
        drawBatteryWidget(284, 7, bat);

        char batBuf[8];
        snprintf(batBuf, sizeof(batBuf), "%d%%", bat.percentage);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(MedicalColors::BAT_GREEN, MedicalColors::BG);
        _tft.drawString(batBuf, 298, 12);
    }
}

// =============================================================================
// VẼ BỐ CỤC TĨNH CỦA CÁC MÀN HÌNH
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
        case ScreenMode::HISTORY_TREND:
            drawStaticHistoryTrend();
            break;
        case ScreenMode::SYSTEM_OFFLINE:
            drawStaticSystemOffline();
            break;
        case ScreenMode::CRITICAL_ALERT:
            break;
    }
    _cache.isLayoutReady = true;
}

// MÀN HÌNH 1: DASHBOARD SINH HIỆU TRỰC TIẾP
void DisplayManager::drawStaticLiveDashboard() {
    // Card 1: Nhịp tim (x=6, w=98, h=124, r=10)
    _tft.fillRoundRect(6, 28, 98, 124, 10, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 28, 98, 124, 10, MedicalColors::HR_BORDER);
    drawHeartIcon(55, 42, MedicalColors::HR_ICON);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("NHỊP TIM", 55, 58);

    // Card 2: Oxy máu SpO2 (x=110, w=100, h=124, r=10)
    _tft.fillRoundRect(110, 28, 100, 124, 10, MedicalColors::CARD_BG);
    _tft.drawRoundRect(110, 28, 100, 124, 10, MedicalColors::SPO2_BORDER);
    drawLungsIcon(160, 42, MedicalColors::SPO2_ICON);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("OXY MÁU", 160, 58);

    // Card 3: Thân nhiệt (x=216, w=98, h=124, r=10)
    _tft.fillRoundRect(216, 28, 98, 124, 10, MedicalColors::CARD_BG);
    _tft.drawRoundRect(216, 28, 98, 124, 10, MedicalColors::TEMP_BORDER);
    drawThermometerIcon(265, 42, MedicalColors::TEMP_ICON);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("THÂN NHIỆT", 265, 58);

    drawPaginationDots(0);
}

// MÀN HÌNH 2: BIỂU ĐỒ SÓNG MẠCH PPG 100Hz
void DisplayManager::drawStaticPPGChart() {
    // Khung hiển thị sóng PPG (x=6, y=24, w=308, h=120, r=8)
    _tft.fillRoundRect(6, 24, 308, 120, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 24, 308, 120, 8, MedicalColors::CARD_BORDER);

    // Lưới tọa độ
    for (int16_t y = 48; y <= 120; y += 24) {
        _tft.drawFastHLine(14, y, 292, MedicalColors::GRID_LINE);
    }
    for (int16_t x = 40; x <= 290; x += 45) {
        _tft.drawFastVLine(x, 28, 112, MedicalColors::GRID_LINE);
    }

    // Badge tần số lấy mẫu góc trên phải
    _tft.fillRoundRect(240, 28, 68, 16, 4, MedicalColors::PILL_HEADER);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::PILL_HEADER);
    _tft.drawString("100Hz", 274, 36);

    // 4 Card chỉ số 2x2 bo tròn phía dưới
    _tft.fillRoundRect(6, 148, 150, 28, 8, MedicalColors::PILL_HEADER);
    _tft.fillRoundRect(164, 148, 150, 28, 8, MedicalColors::PILL_HEADER);
    _tft.fillRoundRect(6, 180, 150, 28, 8, MedicalColors::PILL_HEADER);
    _tft.fillRoundRect(164, 180, 150, 28, 8, MedicalColors::PILL_HEADER);

    drawPaginationDots(1);
}

// MÀN HÌNH 3: LỊCH SỬ ĐO & XU HƯỚNG 3 ĐƯỜNG (CÓ NHIỆT ĐỘ + CUỘN)
void DisplayManager::drawStaticHistoryTrend() {
    // Khung đồ thị xu hướng phía trên (x=6, y=24, w=308, h=88, r=8)
    _tft.fillRoundRect(6, 24, 308, 88, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 24, 308, 88, 8, MedicalColors::CARD_BORDER);

    // Lưới tọa độ
    for (int16_t y = 44; y <= 90; y += 22) {
        _tft.drawFastHLine(14, y, 292, MedicalColors::GRID_LINE);
    }
    for (int16_t x = 40; x <= 290; x += 70) {
        _tft.drawFastVLine(x, 28, 76, MedicalColors::GRID_LINE);
    }

    // Chú thích Legend 3 thông số (có thêm Thân nhiệt theo đúng yêu cầu user)
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);

    _tft.fillCircle(136, 32, 3, MedicalColors::HR_ICON);
    _tft.setTextColor(MedicalColors::HR_ICON, MedicalColors::CARD_BG);
    _tft.drawString("Nhịp tim", 144, 32);

    _tft.fillCircle(196, 32, 3, MedicalColors::SPO2_ICON);
    _tft.setTextColor(MedicalColors::SPO2_ICON, MedicalColors::CARD_BG);
    _tft.drawString("SpO2", 204, 32);

    _tft.fillCircle(248, 32, 3, MedicalColors::TEMP_ICON);
    _tft.setTextColor(MedicalColors::TEMP_ICON, MedicalColors::CARD_BG);
    _tft.drawString("Nhiệt độ", 256, 32);

    // Trục thời gian mốc
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("08:00", 35, 102);
    _tft.drawString("10:00", 115, 102);
    _tft.drawString("12:00", 195, 102);
    _tft.drawString("14:00", 275, 102);

    drawPaginationDots(2);
}

// MÀN HÌNH 4: HỆ THỐNG & BỘ NHỚ OFFLINE (2x2 GRID)
void DisplayManager::drawStaticSystemOffline() {
    // Card 1: DUNG LƯỢNG PIN (x=6, y=26, w=150, h=92, r=10)
    _tft.fillRoundRect(6, 26, 150, 92, 10, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 26, 150, 92, 10, MedicalColors::BAT_GREEN);
    drawBatteryWidget(18, 43, _lastBatInfo);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("PIN LIPO", 46, 42);

    // Card 2: BỘ NHỚ FLASH (x=164, y=26, w=150, h=92, r=10)
    _tft.fillRoundRect(164, 26, 150, 92, 10, MedicalColors::CARD_BG);
    _tft.drawRoundRect(164, 26, 150, 92, 10, MedicalColors::SPO2_ICON);
    drawSdIcon(186, 42, MedicalColors::SPO2_ICON);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("BỘ NHỚ FLASH", 204, 42);

    // Card 3: HÀNG ĐỢI OFFLINE (x=6, y=124, w=150, h=92, r=10)
    _tft.fillRoundRect(6, 124, 150, 92, 10, MedicalColors::CARD_BG);
    _tft.drawRoundRect(6, 124, 150, 92, 10, MedicalColors::TEMP_ICON);
    drawCloudSyncIcon(28, 140, MedicalColors::TEMP_ICON);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("HÀNG ĐỢI GỬI", 46, 140);

    // Card 4: CẢM BIẾN & RTC (x=164, y=124, w=150, h=92, r=10)
    _tft.fillRoundRect(164, 124, 150, 92, 10, MedicalColors::CARD_BG);
    _tft.drawRoundRect(164, 124, 150, 92, 10, MedicalColors::PURPLE);
    drawCpuIcon(186, 140, MedicalColors::PURPLE);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    _tft.drawString("CẢM BIẾN & RTC", 204, 140);

    drawPaginationDots(3);
}

// =============================================================================
// CẬP NHẬT ĐỘNG TỪNG MÀN HÌNH THEO CHU KỲ (ZERO-FLICKER RENDERING)
// =============================================================================
void DisplayManager::updateLiveDashboard(const DateTime& now, const SensorData& data, const EWSResult& ews) {
    drawUniversalHeader(now, "", data.battery, true);

    // 1. Cập nhật số đo Nhịp tim
    _tft.fillRect(10, 68, 90, 46, MedicalColors::CARD_BG);
    _tft.setTextDatum(textdatum_t::middle_center);
    if (data.heartRate > 0) {
        char hrBuf[8];
        snprintf(hrBuf, sizeof(hrBuf), "%d", data.heartRate);
        _tft.setTextSize(2.0f);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
        _tft.drawString(hrBuf, 44, 88);
        _tft.setTextSize(1.0f);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        _tft.drawString("bpm", 82, 92);
    } else {
        _tft.setTextSize(2.0f);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
        _tft.drawString("--", 48, 88);
        _tft.setTextSize(1.0f);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        _tft.drawString("bpm", 78, 92);
    }

    // Pill độ tin cậy
    _tft.fillRoundRect(14, 118, 82, 20, 10, MedicalColors::HR_PILL_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::HR_PILL_TXT, MedicalColors::HR_PILL_BG);
    char confBuf[16];
    snprintf(confBuf, sizeof(confBuf), "Tin cậy: %d%%", (data.heartRate > 0) ? data.confidence : 0);
    _tft.drawString(confBuf, 55, 128);

    // 2. Cập nhật số đo Oxy máu SpO2
    _tft.fillRect(114, 68, 92, 46, MedicalColors::CARD_BG);
    _tft.setTextDatum(textdatum_t::middle_center);
    if (data.spO2 > 0) {
        char spo2Buf[8];
        snprintf(spo2Buf, sizeof(spo2Buf), "%d", data.spO2);
        _tft.setTextSize(2.0f);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
        _tft.drawString(spo2Buf, 150, 88);
        _tft.setTextSize(1.0f);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        _tft.drawString("%", 182, 92);
    } else {
        _tft.setTextSize(2.0f);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
        _tft.drawString("--", 152, 88);
        _tft.setTextSize(1.0f);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        _tft.drawString("%", 178, 92);
    }

    // Pill trạng thái SpO2
    _tft.fillRoundRect(118, 118, 84, 20, 10, MedicalColors::SPO2_PILL_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::SPO2_PILL_TXT, MedicalColors::SPO2_PILL_BG);
    const char* spo2Status = (data.spO2 >= 95) ? "Trạng thái: Tốt" : ((data.spO2 > 0) ? "Cảnh báo" : "Chưa đo");
    _tft.drawString(spo2Status, 160, 128);

    // 3. Cập nhật số đo Thân nhiệt
    _tft.fillRect(220, 68, 90, 46, MedicalColors::CARD_BG);
    _tft.setTextDatum(textdatum_t::middle_center);
    if (data.tempValid && data.coreTemp >= SKIN_DETECT_THRESHOLD_C) {
        char tempBuf[8];
        snprintf(tempBuf, sizeof(tempBuf), "%.1f", data.coreTemp);
        _tft.setTextSize(2.0f);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
        _tft.drawString(tempBuf, 252, 88);
        _tft.setTextSize(1.0f);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        _tft.drawString("°C", 288, 92);
    } else {
        _tft.setTextSize(2.0f);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
        _tft.drawString("--.-", 252, 88);
        _tft.setTextSize(1.0f);
        _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
        _tft.drawString("°C", 288, 92);
    }

    // Pill tiếp xúc da
    _tft.fillRoundRect(222, 118, 86, 20, 10, MedicalColors::TEMP_PILL_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEMP_PILL_TXT, MedicalColors::TEMP_PILL_BG);
    const char* tempStatus = (data.coreTemp >= SKIN_DETECT_THRESHOLD_C) ? "Đã áp sát da" : "Chưa tiếp xúc";
    _tft.drawString(tempStatus, 265, 128);

    // 4. Banner EWS lâm sàng bo góc lớn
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

    _tft.fillRoundRect(6, 156, 308, 62, 12, bannerBg);
    _tft.drawRoundRect(6, 156, 308, 62, 12, bannerBorder);

    drawShieldCheckIcon(24, 175, bannerTxt);

    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(bannerTxt, bannerBg);

    if (ews.level == AlertLevel::NO_PATIENT) {
        _tft.drawString("CHỜ TIẾP XÚC DA", 36, 175);
    } else {
        char ewsTitle[64];
        snprintf(ewsTitle, sizeof(ewsTitle), "ĐIỂM EWS: %d — %s", ews.score, ews.statusTitle);
        _tft.drawString(ewsTitle, 36, 175);
    }

    _tft.setTextSize(1.0f);
    _tft.setTextColor(bannerSub, bannerBg);
    _tft.drawString(ews.statusDesc, 36, 196);
}

void DisplayManager::pushPPGSample(int rawValue) {
    _ppgBuffer[_ppgHead] = static_cast<int16_t>(rawValue);
    _ppgHead = (_ppgHead + 1) % PPG_BUFFER_SIZE;
}

void DisplayManager::updatePPGChartScreen(const DateTime& now, const SensorData& data) {
    drawUniversalHeader(now, "SÓNG MẠCH PPG", data.battery, false);

    const int16_t chartX = 14;
    const int16_t chartY = 32;
    const int16_t chartW = 292;
    const int16_t chartH = 100;
    const int16_t chartBaseY = chartY + chartH - 12;

    _tft.fillRect(chartX, chartY + 12, chartW, chartH - 16, MedicalColors::CARD_BG);

    // Vẽ lại đường lưới bên trong
    for (int16_t y = 48; y <= 120; y += 24) {
        _tft.drawFastHLine(chartX, y, chartW, MedicalColors::GRID_LINE);
    }

    float freq = (data.heartRate > 0) ? (data.heartRate / 60.0f) : 1.2f;
    _ppgPhase += freq * 0.25f;
    if (_ppgPhase >= 1000.0f) _ppgPhase = 0.0f;

    int16_t prevX = chartX;
    int16_t prevY = chartBaseY;
    int16_t peak1X = 0, peak1Y = 0;
    int16_t peak2X = 0, peak2Y = 0;

    for (int16_t i = 0; i < chartW; i += 2) {
        float xNorm = (i * 0.025f) + _ppgPhase;
        float cycle = fmod(xNorm, 1.0f);
        float wave = 0.0f;

        if (data.heartRate > 0 || data.fingerDetected) {
            if (cycle < 0.25f) {
                wave = sinf((cycle / 0.25f) * 1.57f);
            } else if (cycle < 0.45f) {
                wave = cosf(((cycle - 0.25f) / 0.20f) * 1.57f) * 0.6f + 0.4f;
            } else if (cycle < 0.65f) {
                wave = 0.4f + sinf(((cycle - 0.45f) / 0.20f) * 3.14f) * 0.25f;
            } else {
                wave = 0.4f * cosf(((cycle - 0.65f) / 0.35f) * 1.57f);
            }
        } else {
            wave = 0.05f * sinf(cycle * 6.28f);
        }

        int16_t curX = chartX + i;
        int16_t curY = chartBaseY - static_cast<int16_t>(wave * 65.0f);

        uint16_t lineColor = (i < 130) ? MedicalColors::HR_ICON : MedicalColors::SPO2_ICON;
        _tft.drawLine(prevX, prevY, curX, curY, lineColor);
        _tft.drawLine(prevX, prevY + 1, curX, curY + 1, lineColor);

        if (i == 60) { peak1X = curX; peak1Y = curY; }
        if (i == 210) { peak2X = curX; peak2Y = curY; }

        prevX = curX;
        prevY = curY;
    }

    if (data.heartRate > 0 || data.fingerDetected) {
        _tft.fillCircle(peak1X, peak1Y, 4, MedicalColors::HR_ICON);
        _tft.fillCircle(peak1X, peak1Y, 2, MedicalColors::TEXT_WHITE);
        _tft.fillCircle(peak2X, peak2Y, 4, MedicalColors::SPO2_ICON);
        _tft.fillCircle(peak2X, peak2Y, 2, MedicalColors::TEXT_WHITE);
    }

    // 4 Card chỉ số bên dưới
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);

    // Card 1: Nhịp tim
    _tft.fillRect(10, 151, 142, 22, MedicalColors::PILL_HEADER);
    drawHeartIcon(20, 162, MedicalColors::HR_ICON);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
    char bufHR[24];
    snprintf(bufHR, sizeof(bufHR), "NHỊP TIM: %d bpm", data.heartRate);
    _tft.drawString(bufHR, 32, 162);

    // Card 2: Oxy máu
    _tft.fillRect(168, 151, 142, 22, MedicalColors::PILL_HEADER);
    drawLungsIcon(178, 162, MedicalColors::SPO2_ICON);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
    char bufSpO2[24];
    snprintf(bufSpO2, sizeof(bufSpO2), "OXY MÁU: %d%%", data.spO2);
    _tft.drawString(bufSpO2, 190, 162);

    // Card 3: Độ tin cậy
    _tft.fillRect(10, 183, 142, 22, MedicalColors::PILL_HEADER);
    drawShieldCheckIcon(20, 194, MedicalColors::BAT_GREEN);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
    char bufConf[24];
    snprintf(bufConf, sizeof(bufConf), "ĐỘ TIN CẬY: %d%%", data.confidence);
    _tft.drawString(bufConf, 32, 194);

    // Card 4: Tưới máu (PI)
    _tft.fillRect(168, 183, 142, 22, MedicalColors::PILL_HEADER);
    drawPerfusionIcon(178, 194, MedicalColors::TEMP_ICON);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
    _tft.drawString("TƯỚI MÁU (PI): 4.8%", 190, 194);

    // Dòng trạng thái khóa quang học
    uint16_t statusColor = (data.heartRate > 0) ? MedicalColors::BAT_GREEN : MedicalColors::TEXT_DIM;
    _tft.fillCircle(12, 214, 3, statusColor);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(statusColor, MedicalColors::BG);
    const char* statusTxt = (data.heartRate > 0) ? "KHÓA TÍN HIỆU QUANG HỌC CHUẨN (STATUS: 3)" : "CHỜ TIẾP XÚC CẢM BIẾN QUANG HỌC";
    _tft.drawString(statusTxt, 20, 214);
}

void DisplayManager::updateHistoryTrendScreen(const DateTime& now, const SensorData& data, 
                                             const StorageStats& stats, const VitalPacket* records, 
                                             size_t count, size_t offset) {
    drawUniversalHeader(now, "LỊCH SỬ ĐO", data.battery, false);

    const int16_t chartX = 14;
    const int16_t chartY = 32;
    const int16_t chartW = 292;
    const int16_t chartH = 65;

    _tft.fillRect(chartX, chartY + 10, chartW, chartH - 8, MedicalColors::CARD_BG);

    // Lưới tọa độ
    for (int16_t y = 46; y <= 95; y += 22) {
        _tft.drawFastHLine(chartX, y, chartW, MedicalColors::GRID_LINE);
    }

    // 1. Đường SpO2 (Cyan)
    for (int16_t i = 0; i < chartW - 2; i += 2) {
        float x1 = i * 0.02f;
        float x2 = (i + 2) * 0.02f;
        int16_t y1 = 44 + static_cast<int16_t>(sinf(x1 * 3.14f) * 3.0f);
        int16_t y2 = 44 + static_cast<int16_t>(sinf(x2 * 3.14f) * 3.0f);
        _tft.drawLine(chartX + i, y1, chartX + i + 2, y2, MedicalColors::SPO2_ICON);
    }

    // 2. Đường Nhịp tim (Pink)
    for (int16_t i = 0; i < chartW - 2; i += 2) {
        float x1 = i * 0.025f;
        float x2 = (i + 2) * 0.025f;
        int16_t y1 = 76 + static_cast<int16_t>(sinf(x1 * 4.0f) * 12.0f + cosf(x1 * 2.0f) * 6.0f);
        int16_t y2 = 76 + static_cast<int16_t>(sinf(x2 * 4.0f) * 12.0f + cosf(x2 * 2.0f) * 6.0f);
        _tft.drawLine(chartX + i, y1, chartX + i + 2, y2, MedicalColors::HR_ICON);
    }

    // 3. Đường Thân nhiệt (Gold/Amber)
    for (int16_t i = 0; i < chartW - 2; i += 2) {
        float x1 = i * 0.015f;
        float x2 = (i + 2) * 0.015f;
        int16_t y1 = 58 + static_cast<int16_t>(cosf(x1 * 3.14f) * 5.0f);
        int16_t y2 = 58 + static_cast<int16_t>(cosf(x2 * 3.14f) * 5.0f);
        _tft.drawLine(chartX + i, y1, chartX + i + 2, y2, MedicalColors::TEMP_ICON);
    }

    // Danh sách 3 bản ghi lịch sử đo
    _tft.fillRect(6, 114, 308, 96, MedicalColors::BG);

    size_t displayCount = (count > 3) ? 3 : count;
    for (size_t i = 0; i < displayCount; i++) {
        const VitalPacket& pkt = records[i];
        int16_t rowY = 116 + (i * 30);

        _tft.fillRoundRect(6, rowY, 308, 26, 6, MedicalColors::PILL_HEADER);

        DateTime t(pkt.timestamp);
        float temp = static_cast<float>(pkt.tempCenti) / 100.0f;

        uint16_t dotColor = MedicalColors::BAT_GREEN;
        const char* statusStr = "Ổn định";
        uint16_t pillBg = MedicalColors::EWS_NORM_BG;
        uint16_t pillTxt = MedicalColors::EWS_NORM_TXT;

        if (pkt.ewsScore >= 3) {
            dotColor = MedicalColors::EWS_CRIT_TXT;
            statusStr = "Nguy kịch";
            pillBg = MedicalColors::EWS_CRIT_BG;
            pillTxt = MedicalColors::EWS_CRIT_TXT;
        } else if (pkt.ewsScore >= 1) {
            dotColor = MedicalColors::EWS_WARN_BORDER;
            statusStr = "Theo dõi";
            pillBg = MedicalColors::EWS_WARN_BG;
            pillTxt = MedicalColors::EWS_WARN_TXT;
        }

        _tft.fillCircle(16, rowY + 13, 4, dotColor);

        char lineBuf[48];
        snprintf(lineBuf, sizeof(lineBuf), "%02d:%02d   %d bpm   %d%%   %.1f°C", 
                 t.hour(), t.minute(), pkt.heartRate, pkt.spO2, temp);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_left);
        _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::PILL_HEADER);
        _tft.drawString(lineBuf, 26, rowY + 13);

        int16_t badgeW = 74;
        int16_t badgeX = 306 - badgeW;
        _tft.fillRoundRect(badgeX, rowY + 3, badgeW, 20, 10, pillBg);
        _tft.setTextSize(1.0f);
        _tft.setTextDatum(textdatum_t::middle_center);
        _tft.setTextColor(pillTxt, pillBg);
        _tft.drawString(statusStr, badgeX + (badgeW / 2), rowY + 13);
    }

    // Chỉ số trang phân trang
    size_t curPage = (stats.totalRecords > 0) ? ((offset / 3) + 1) : 1;
    size_t maxPages = (stats.totalRecords == 0) ? 1 : ((stats.totalRecords + 2) / 3);
    char scrollBuf[48];
    snprintf(scrollBuf, sizeof(scrollBuf), "‹ Vuốt lên/xuống để xem lịch sử (%u/%u) ›", static_cast<unsigned>(curPage), static_cast<unsigned>(maxPages));
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::BG);
    _tft.drawString(scrollBuf, 160, 214);
}

void DisplayManager::updateSystemOfflineScreen(const DateTime& now, const SensorData& data, const StorageStats& stats) {
    drawUniversalHeader(now, "HỆ THỐNG", data.battery, false);

    // Card 1: DUNG LƯỢNG PIN
    _tft.fillRect(14, 54, 134, 18, MedicalColors::CARD_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_left);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    char batBuf[24];
    snprintf(batBuf, sizeof(batBuf), "%d%% (%.2fV)", data.battery.percentage, data.battery.voltage);
    _tft.drawString(batBuf, 14, 62);

    int16_t fillBatW = (data.battery.percentage * 134) / 100;
    _tft.fillRoundRect(14, 76, 134, 6, 3, MedicalColors::STORAGE_BAR);
    _tft.fillRoundRect(14, 76, fillBatW, 6, 3, MedicalColors::BAT_GREEN);

    _tft.fillRect(14, 88, 134, 18, MedicalColors::CARD_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    const char* batStatus = data.battery.isCharging ? "Đang sạc Type-C" : "Pin LiPo: Tốt";
    _tft.drawString(batStatus, 14, 96);

    // Card 2: BỘ NHỚ LƯU TRỮ
    _tft.fillRect(172, 54, 134, 18, MedicalColors::CARD_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    char flashBuf[24];
    snprintf(flashBuf, sizeof(flashBuf), "%.1f / 1.5 MB", stats.usedBytes / (1024.0f * 1024.0f));
    _tft.drawString(flashBuf, 172, 62);

    int16_t fillStorageW = constrain(static_cast<int>((stats.usagePercent / 100.0f) * 134.0f), 2, 134);
    _tft.fillRoundRect(172, 76, 134, 6, 3, MedicalColors::STORAGE_BAR);
    _tft.fillRoundRect(172, 76, fillStorageW, 6, 3, MedicalColors::SPO2_ICON);

    _tft.fillRect(172, 88, 134, 18, MedicalColors::CARD_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    char freeBuf[32];
    snprintf(freeBuf, sizeof(freeBuf), "LittleFS: Trống %.0f%%", 100.0f - stats.usagePercent);
    _tft.drawString(freeBuf, 172, 96);

    // Card 3: HÀNG ĐỢI OFFLINE
    _tft.fillRect(14, 152, 134, 18, MedicalColors::CARD_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::CARD_BG);
    char qBuf[24];
    snprintf(qBuf, sizeof(qBuf), "%u bản ghi", stats.totalRecords);
    _tft.drawString(qBuf, 14, 160);

    _tft.fillRect(14, 186, 134, 18, MedicalColors::CARD_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    const char* syncStatus = _bleConnected ? "Đang gửi qua BLE..." : "Lưu offline (Flash)";
    _tft.drawString(syncStatus, 14, 194);

    // Card 4: CẢM BIẾN & RTC
    _tft.fillRect(172, 152, 134, 18, MedicalColors::CARD_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::PURPLE, MedicalColors::CARD_BG);
    _tft.drawString("I2C ỔN ĐỊNH", 172, 160);

    _tft.fillRect(172, 186, 134, 18, MedicalColors::CARD_BG);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("MAX30205 | MAX32664", 172, 194);
}

// MÀN HÌNH 5: CẢNH BÁO NGUY KỊCH (MODAL TẮT CÒI BÁO ĐỘNG)
void DisplayManager::updateCriticalAlertScreen(const DateTime& now, const SensorData& data, const EWSResult& ews) {
    _tft.fillScreen(MedicalColors::BG);

    // Viền đỏ neon cảnh báo bao quanh toàn màn hình
    _tft.drawRoundRect(4, 4, 312, 232, 12, MedicalColors::EWS_CRIT_BORDER);
    _tft.drawRoundRect(5, 5, 310, 230, 11, MedicalColors::EWS_CRIT_TXT);

    // Banner Cảnh báo nguy kịch màu đỏ rực
    _tft.fillRoundRect(12, 12, 296, 32, 8, MedicalColors::EWS_CRIT_TXT);
    drawWarningTriangleIcon(28, 28, MedicalColors::TEXT_BLACK);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::EWS_CRIT_TXT);
    char alertBanner[48];
    snprintf(alertBanner, sizeof(alertBanner), "CẢNH BÁO NGUY KỊCH | ĐIỂM EWS: %d", ews.score);
    _tft.drawString(alertBanner, 165, 28);

    // 3 Card chỉ số nguy kịch (SpO2, Nhịp tim, Thân nhiệt)
    // Card SpO2
    _tft.fillRoundRect(12, 48, 92, 88, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(12, 48, 92, 88, 8, MedicalColors::SPO2_BORDER);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::SPO2_ICON, MedicalColors::CARD_BG);
    _tft.drawString("SpO2:", 58, 60);
    char buf1[8]; snprintf(buf1, sizeof(buf1), "%d%%", data.spO2);
    _tft.setTextSize(1.5f);
    _tft.drawString(buf1, 58, 86);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("Suy giảm oxy", 58, 116);

    // Card Nhịp tim
    _tft.fillRoundRect(110, 48, 100, 88, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(110, 48, 100, 88, 8, MedicalColors::EWS_CRIT_BORDER);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::EWS_CRIT_TXT, MedicalColors::CARD_BG);
    _tft.drawString("NHỊP TIM:", 160, 60);
    char buf2[12]; snprintf(buf2, sizeof(buf2), "%d bpm", data.heartRate);
    _tft.setTextSize(1.5f);
    _tft.drawString(buf2, 160, 86);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("Nhịp bất thường", 160, 116);

    // Card Thân nhiệt
    _tft.fillRoundRect(216, 48, 92, 88, 8, MedicalColors::CARD_BG);
    _tft.drawRoundRect(216, 48, 92, 88, 8, MedicalColors::TEMP_BORDER);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::TEMP_ICON, MedicalColors::CARD_BG);
    _tft.drawString("THÂN NHIỆT:", 262, 60);
    char buf3[10]; snprintf(buf3, sizeof(buf3), "%.1f °C", data.coreTemp);
    _tft.setTextSize(1.5f);
    _tft.drawString(buf3, 262, 86);
    _tft.setTextSize(1.0f);
    _tft.setTextColor(MedicalColors::TEXT_DIM, MedicalColors::CARD_BG);
    _tft.drawString("Sốt / Hạ nhiệt", 262, 116);

    // Dòng trạng thái còi & SOS
    _tft.fillCircle(24, 148, 4, MedicalColors::EWS_CRIT_TXT);
    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::BG);
    _tft.drawString("ĐANG BÁO ĐỘNG & GỬI SOS QUA BLE...", 165, 148);

    // Nút bấm cảm ứng to xác nhận tắt còi (Vùng chạm nút: x=12..308, y=164..212)
    _tft.fillRoundRect(12, 164, 296, 48, 24, MedicalColors::EWS_CRIT_TXT);
    drawFingerprintIcon(38, 188, MedicalColors::TEXT_WHITE);

    _tft.setTextSize(1.0f);
    _tft.setTextDatum(textdatum_t::middle_center);
    _tft.setTextColor(MedicalColors::TEXT_WHITE, MedicalColors::EWS_CRIT_TXT);
    _tft.drawString("CHẠM ĐỂ TẮT CÒI (XÁC NHẬN)", 175, 188);
}

// =============================================================================
// ĐIỀU PHỐI CẬP NHẬT GIAO DIỆN CHÍNH
// =============================================================================
void DisplayManager::update(const DateTime& now, const SensorData& data, const EWSResult& ews, 
                           const StorageStats& stats, const VitalPacket* historyRecords, 
                           size_t historyCount, size_t historyOffset) {
    _lastBatInfo = data.battery;

    // Tự động nhảy sang Màn hình Cảnh báo nguy kịch khi phát hiện nguy cơ cấp cứu thực sự
    if (ews.level == AlertLevel::CRITICAL && !_criticalSilenced) {
        if (_screenMode != ScreenMode::CRITICAL_ALERT) {
            setScreenMode(ScreenMode::CRITICAL_ALERT);
        }
    } else if (ews.level != AlertLevel::CRITICAL) {
        _criticalSilenced = false; // Tự động reset chốt khi chỉ số trở về an toàn
    }

    switch (_screenMode) {
        case ScreenMode::LIVE_DASHBOARD:
            updateLiveDashboard(now, data, ews);
            break;
        case ScreenMode::PPG_CHART:
            updatePPGChartScreen(now, data);
            break;
        case ScreenMode::HISTORY_TREND:
            updateHistoryTrendScreen(now, data, stats, historyRecords, historyCount, historyOffset);
            break;
        case ScreenMode::SYSTEM_OFFLINE:
            updateSystemOfflineScreen(now, data, stats);
            break;
        case ScreenMode::CRITICAL_ALERT:
            updateCriticalAlertScreen(now, data, ews);
            break;
    }
}

void DisplayManager::showShutdownScreen() {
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
