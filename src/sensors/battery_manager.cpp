#include "battery_manager.h"
#include <algorithm>

BatteryManager::BatteryManager()
    : _filteredMilliVolts(3700.0f),
      _isInitialized(false),
      _lastSampleTime(0) {}

bool BatteryManager::begin() {
    pinMode(BATTERY_ADC_PIN, INPUT);
    // ESP32-S3 ADC 11dB cho dải đo full-scale ~3.1V, đo tốt mức áp sau phân áp 2.1V
    analogSetAttenuation(ADC_11db);

    // Lấy 8 mẫu ban đầu để ổn định bộ lọc
    uint32_t sum = 0;
    for (int i = 0; i < 8; i++) {
        sum += analogReadMilliVolts(BATTERY_ADC_PIN);
        delay(5);
    }
    _filteredMilliVolts = static_cast<float>(sum / 8);
    _isInitialized = true;

    update();
    return true;
}

float BatteryManager::readPinMilliVolts() {
    // Đọc ADC với hiệu chuẩn eFuse tích hợp sẵn trên ESP32-S3
    uint32_t rawMv = analogReadMilliVolts(BATTERY_ADC_PIN);
    return static_cast<float>(rawMv);
}

void BatteryManager::update() {
    if (!_isInitialized) {
        begin();
        return;
    }

    uint32_t now = millis();
    if (_lastSampleTime > 0 && (now - _lastSampleTime < BATTERY_POLL_INTERVAL_MS)) {
        return;
    }
    _lastSampleTime = now;

    // Đọc áp chân ADC và lọc qua EMA (alpha = 0.25 để loại bỏ nhiễu ADC)
    float currentMv = readPinMilliVolts();
    _filteredMilliVolts = (0.25f * currentMv) + (0.75f * _filteredMilliVolts);

    // Tính điện áp pin thực tế qua cầu phân áp R14/R15 và hệ số vi chỉnh
    float pinVolts = _filteredMilliVolts / 1000.0f;
    float batVolts = pinVolts * BATTERY_DIVIDER_RATIO * BATTERY_CALIBRATION_COEFF;

    // Giới hạn trong khoảng an toàn đo lường
    if (batVolts > 4.35f) batVolts = 4.35f;
    if (batVolts < 0.0f)  batVolts = 0.0f;

    _info.voltage = batVolts;
    _info.percentage = calculatePercentage(batVolts);

    // Phát hiện trạng thái sạc:
    // Khi cắm nguồn Type-C qua IC sạc TP4054, điện áp pin được bơm lên mức sạc >= 4.18V
    // hoặc có hysteresis chống rung cắm/rút sạc
    if (batVolts >= BATTERY_CHARGING_THRESH) {
        _info.isCharging = true;
    } else if (batVolts < (BATTERY_CHARGING_THRESH - 0.08f)) {
        _info.isCharging = false;
    }

    // Cảnh báo pin yếu khi không cắm sạc và dung lượng dưới 20%
    _info.isLow = (!_info.isCharging && _info.percentage <= 20);
}

uint8_t BatteryManager::calculatePercentage(float voltage) const {
    if (voltage >= BATTERY_VOLTAGE_MAX) return 100;
    if (voltage <= BATTERY_VOLTAGE_MIN) return 0;

    // Bảng nội suy phi tuyến tính chuẩn cho pin Lithium Polymer 1S (3.7V - 4.2V)
    static const struct {
        float v;
        uint8_t pct;
    } table[] = {
        { 4.18f, 100 },
        { 4.10f,  92 },
        { 4.00f,  82 },
        { 3.90f,  70 },
        { 3.82f,  55 },
        { 3.75f,  38 },
        { 3.68f,  22 },
        { 3.58f,  10 },
        { 3.45f,   4 },
        { 3.30f,   0 }
    };
    constexpr size_t NUM_POINTS = sizeof(table) / sizeof(table[0]);

    if (voltage >= table[0].v) return 100;
    if (voltage <= table[NUM_POINTS - 1].v) return 0;

    for (size_t i = 0; i < NUM_POINTS - 1; i++) {
        if (voltage >= table[i + 1].v) {
            float vDelta = table[i].v - table[i + 1].v;
            float pctDelta = table[i].pct - table[i + 1].pct;
            float progress = (voltage - table[i + 1].v) / vDelta;
            return static_cast<uint8_t>(table[i + 1].pct + (progress * pctDelta) + 0.5f);
        }
    }
    return 0;
}

BatteryInfo BatteryManager::getInfo() const {
    return _info;
}
