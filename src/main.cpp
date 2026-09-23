#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <RTClib.h>
#include <SparkFun_Bio_Sensor_Hub_Library.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>

// =============================================================================
// 1. CẤU HÌNH PHẦN CỨNG MÀN HÌNH ES3C28P (LOVYANGFX)
// =============================================================================
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ILI9341 _panel_instance;
  lgfx::Bus_SPI       _bus_instance;
  lgfx::Light_PWM     _light_instance;

public:
  LGFX(void) {
    {
      auto cfg = _bus_instance.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.pin_sclk = 12;
      cfg.pin_mosi = 11;
      cfg.pin_miso = 13;
      cfg.pin_dc   = 46;
      _bus_instance.config(cfg);
      _panel_instance.setBus(&_bus_instance);
    }
    {
      auto cfg = _panel_instance.config();
      cfg.pin_cs           = 10;
      cfg.pin_rst          = -1;
      cfg.panel_width      = 240;
      cfg.panel_height     = 320;
      cfg.offset_x         = 0;
      cfg.offset_y         = 0;
      cfg.rgb_order        = false;
      cfg.invert           = true;
      cfg.bus_shared       = false;
      _panel_instance.config(cfg);
    }
    {
      auto cfg = _light_instance.config();
      cfg.pin_bl = 45;
      cfg.invert = false;
      cfg.freq   = 44100;
      cfg.pwm_channel = 7;
      _light_instance.config(cfg);
      _panel_instance.setLight(&_light_instance);
    }
    setPanel(&_panel_instance);
  }
};

LGFX tft;

// =============================================================================
// 2. ĐỊNH NGHĨA I2C & THÔNG SỐ LÂM SÀNG
// =============================================================================
#define I2C_SDA_PIN            16
#define I2C_SCL_PIN            15
#define MAX30205_ADDR          0x48
#define MAX30205_TEMP_REG      0x00

#define TEMP_OFFSET            4.7f
#define SKIN_DETECT_THRESHOLD  30.0f
#define FILTER_ALPHA           0.25f

// Bảng màu y tế 16-bit
#define COLOR_BG               0x0000
#define COLOR_HEADER           0x10A2
#define COLOR_CARD_BG          0x18E3
#define COLOR_CARD_BORDER      0x31A6
#define COLOR_TEXT_DIM         0x8410
#define COLOR_HR               0xF986  // Đỏ tươi
#define COLOR_SPO2             0x06FD  // Xanh lơ
#define COLOR_TEMP             0xFD60  // Vàng cam
#define COLOR_SAFE             0x1D83  // Xanh lá
#define COLOR_WARN             0xFD60  // Cam vàng
#define COLOR_ALERT            0xF800  // Đỏ báo động

RTC_DS3231 rtc;
SparkFun_Bio_Sensor_Hub bioHub(-1, -1);
bioData body;

float filteredSkinTemp = 0.0f;
bool isTempInitialized = false;
int lastValidHR = 0;
int lastValidSpO2 = 0;
int lastValidConf = 0;
unsigned long lastValidOpticalTime = 0;
unsigned long lastUiUpdateTime = 0;

float readRawMAX30205() {
  Wire.beginTransmission(MAX30205_ADDR);
  Wire.write(MAX30205_TEMP_REG);
  if (Wire.endTransmission() != 0) return -999.0f;

  Wire.requestFrom(MAX30205_ADDR, 2);
  if (Wire.available() == 2) {
    uint8_t msb = Wire.read();
    uint8_t lsb = Wire.read();
    int16_t raw = (int16_t)((msb << 8) | lsb);
    return (float)raw * 0.00390625f;
  }
  return -999.0f;
}

float applyTempEMA(float rawTemp) {
  if (!isTempInitialized) {
    filteredSkinTemp = rawTemp;
    isTempInitialized = true;
  } else {
    filteredSkinTemp = (FILTER_ALPHA * rawTemp) + ((1.0f - FILTER_ALPHA) * filteredSkinTemp);
  }
  return filteredSkinTemp;
}

// Bảng điểm EWS chuẩn sinh lý thực tế
int calculateEWS(int hr, int spo2, float coreTemp) {
  if (hr == 0 || spo2 == 0 || coreTemp <= 30.0f) return 0;
  int score = 0;

  // Nhịp tim: dải nghỉ ngơi 60 - 100 bpm là bình thường
  if (hr < 40 || hr > 130) score += 3;
  else if (hr >= 115) score += 2;
  else if (hr <= 50 || hr >= 101) score += 1;

  // Độ bão hòa Oxy máu
  if (spo2 <= 91) score += 3;
  else if (spo2 <= 93) score += 2;
  else if (spo2 <= 95) score += 1;

  // Thân nhiệt lõi
  if (coreTemp >= 39.1f || coreTemp <= 35.0f) score += 3;
  else if (coreTemp >= 38.1f) score += 1;

  return score;
}

// =============================================================================
// 3. VẼ KHUNG GIAO DIỆN TĨNH (320 x 240)
// =============================================================================
void drawStaticLayout() {
  tft.fillScreen(COLOR_BG);

  // 1. Header Bar
  tft.fillRect(0, 0, 320, 26, COLOR_HEADER);
  tft.drawFastHLine(0, 26, 320, COLOR_CARD_BORDER);

  // 2. Ba Card thông số (Mỗi card rộng 98px, cách nhau 6px)
  // Tâm Card 1 = 55, Tâm Card 2 = 160, Tâm Card 3 = 265
  tft.setTextDatum(textdatum_t::middle_center);

  // Card 1: Nhịp tim (x=6, w=98)
  tft.fillRoundRect(6, 32, 98, 110, 6, COLOR_CARD_BG);
  tft.drawRoundRect(6, 32, 98, 110, 6, COLOR_CARD_BORDER);
  tft.setTextColor(COLOR_TEXT_DIM, COLOR_CARD_BG);
  tft.drawString("NHIP TIM", 55, 44, 2);
  tft.setTextColor(COLOR_HR, COLOR_CARD_BG);
  tft.drawString("bpm", 55, 126, 2);

  // Card 2: SpO2 (x=110, w=100)
  tft.fillRoundRect(110, 32, 100, 110, 6, COLOR_CARD_BG);
  tft.drawRoundRect(110, 32, 100, 110, 6, COLOR_CARD_BORDER);
  tft.setTextColor(COLOR_TEXT_DIM, COLOR_CARD_BG);
  tft.drawString("OXY MAU", 160, 44, 2);
  tft.setTextColor(COLOR_SPO2, COLOR_CARD_BG);
  tft.drawString("% SpO2", 160, 126, 2);

  // Card 3: Thân nhiệt (x=216, w=98)
  tft.fillRoundRect(216, 32, 98, 110, 6, COLOR_CARD_BG);
  tft.drawRoundRect(216, 32, 98, 110, 6, COLOR_CARD_BORDER);
  tft.setTextColor(COLOR_TEXT_DIM, COLOR_CARD_BG);
  tft.drawString("THAN NHIET", 265, 44, 2);
  tft.setTextColor(COLOR_TEMP, COLOR_CARD_BG);
  tft.drawString("`C", 265, 126, 2);
}

// =============================================================================
// 4. CẬP NHẬT DỮ LIỆU ĐỘNG (CĂN GIỮA TUYỆT ĐỐI - KHÔNG TRÀN VIỀN)
// =============================================================================
void updateDynamicData(DateTime now, int hr, int spo2, int conf, float coreTemp) {
  // 1. Cập nhật Header
  tft.setTextDatum(textdatum_t::middle_left);
  char timeBuf[40];
  snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d  |  IoMT Bedside Monitor", now.hour(), now.minute(), now.second());
  tft.setTextColor(TFT_WHITE, COLOR_HEADER);
  tft.drawString(timeBuf, 12, 13, 2);

  // Chuyển sang chế độ căn giữa tâm (middle_center) cho tất cả các số
  tft.setTextDatum(textdatum_t::middle_center);

  // 2. Nhịp tim (Tâm x=55, y=82)
  tft.fillRect(10, 56, 90, 52, COLOR_CARD_BG);
  tft.setTextColor(COLOR_HR, COLOR_CARD_BG);
  if (hr > 0) {
    char hrBuf[8];
    snprintf(hrBuf, sizeof(hrBuf), "%d", hr);
    tft.drawString(hrBuf, 55, 82, 6);
  } else {
    tft.drawString("--", 55, 82, 6);
  }

  // 3. SpO2 (Tâm x=160, y=82)
  tft.fillRect(114, 56, 92, 52, COLOR_CARD_BG);
  tft.setTextColor(COLOR_SPO2, COLOR_CARD_BG);
  if (spo2 > 0) {
    char spo2Buf[8];
    snprintf(spo2Buf, sizeof(spo2Buf), "%d", spo2);
    tft.drawString(spo2Buf, 160, 82, 6);
  } else {
    tft.drawString("--", 160, 82, 6);
  }

  // 4. Thân nhiệt (Tâm x=265, y=82) - Dùng Font 4 để không bao giờ bị tràn số
  tft.fillRect(220, 56, 90, 52, COLOR_CARD_BG);
  tft.setTextColor(COLOR_TEMP, COLOR_CARD_BG);
  if (coreTemp >= SKIN_DETECT_THRESHOLD) {
    char tempBuf[10];
    snprintf(tempBuf, sizeof(tempBuf), "%.1f", coreTemp);
    tft.drawString(tempBuf, 265, 82, 4);
  } else {
    tft.drawString("--.-", 265, 82, 4);
  }

  // 5. Khung cảnh báo EWS (Xóa sạch toàn bộ dải ngang trước khi vẽ để tránh lọt màu)
  int ews = calculateEWS(hr, spo2, coreTemp);
  tft.fillRect(0, 148, 320, 92, COLOR_BG); // Quét sạch nền đen triệt để

  if (hr == 0 && coreTemp < SKIN_DETECT_THRESHOLD) {
    tft.fillRoundRect(6, 150, 308, 84, 6, 0x2124);
    tft.setTextColor(COLOR_TEXT_DIM, 0x2124);
    tft.drawString("CHO TIEP XUC BENH NHAN", 160, 178, 4);
    tft.drawString("Dat nhe dau ngon tay vao mat cam bien", 160, 208, 2);
  } else if (ews >= 3) {
    tft.fillRoundRect(6, 150, 308, 84, 6, COLOR_ALERT);
    tft.setTextColor(TFT_WHITE, COLOR_ALERT);
    tft.drawString("CANH BAO NGUY HIEM!", 160, 178, 4);
    tft.drawString("Chi so bat thuong  |  Diem EWS: 3+", 160, 208, 2);
  } else if (ews >= 1) {
    tft.fillRoundRect(6, 150, 308, 84, 6, COLOR_WARN);
    tft.setTextColor(TFT_BLACK, COLOR_WARN);
    tft.drawString("CAN THEO DOI", 160, 178, 4);
    tft.drawString("Giao dong sinh ton  |  Diem EWS: 1-2", 160, 208, 2);
  } else {
    tft.fillRoundRect(6, 150, 308, 84, 6, COLOR_SAFE);
    tft.setTextColor(TFT_WHITE, COLOR_SAFE);
    tft.drawString("TINH TRANG ON DINH", 160, 178, 4);
    tft.drawString("Diem EWS: 0  |  Chi so hoan toan binh thuong", 160, 208, 2);
  }
}

// =============================================================================
// 5. KHỞI TẠO HỆ THỐNG
// =============================================================================
void setup() {
  Serial.begin(115200);
  delay(1500);

  // 1. Khởi tạo màn hình xoay ngang
  tft.init();
  tft.setBrightness(255);
  tft.setRotation(1);
  drawStaticLayout();

  // 2. Khởi tạo I2C cho toàn bộ cảm biến
  Wire.setPins(I2C_SDA_PIN, I2C_SCL_PIN);
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, 100000);
  Wire.setTimeOut(1000);
  delay(300);

  // 3. Khởi tạo RTC DS3231
  rtc.begin(&Wire);

  // 4. Khởi tạo Sensor Hub MAX32664
  bioHub.begin(Wire);
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, 100000);
  delay(200);
  bioHub.configBpm(MODE_ONE);

  Serial.println("[OK] He thong Dashboard ngang da toi uu!");
}

// =============================================================================
// 6. VÒNG LẶP CHÍNH
// =============================================================================
void loop() {
  body = bioHub.readBpm();

  // Bộ lọc Sample & Hold
  if (body.status == 3 && body.confidence >= 70 && body.heartRate > 30) {
    lastValidHR = body.heartRate;
    lastValidConf = body.confidence;
    if (body.oxygen >= 75 && body.oxygen <= 100) {
      lastValidSpO2 = body.oxygen;
    }
    lastValidOpticalTime = millis();
  }

  // Cập nhật giao diện đúng chu kỳ 1Hz (1 giây/lần)
  if (millis() - lastUiUpdateTime >= 1000) {
    lastUiUpdateTime = millis();

    DateTime now = rtc.now();
    float rawTemp = readRawMAX30205();
    float coreTemp = (rawTemp > -900.0f) ? (applyTempEMA(rawTemp) + TEMP_OFFSET) : 0.0f;

    // Timeout 3 giây mất tiếp xúc thì xóa số
    int displayHR = 0;
    int displaySpO2 = 0;
    if (millis() - lastValidOpticalTime < 3000) {
      displayHR = lastValidHR;
      displaySpO2 = lastValidSpO2;
    } else {
      lastValidHR = 0;
      lastValidSpO2 = 0;
    }

    updateDynamicData(now, displayHR, displaySpO2, lastValidConf, coreTemp);
  }

  delay(20);
}