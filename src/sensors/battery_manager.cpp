#include "battery_manager.h"
#include <esp_attr.h>
#include <cmath>

namespace {
constexpr uint32_t BAT_RTC_MAGIC = 0x56434254UL; // "VCBT"

struct PersistentBatteryState {
    uint32_t magic;
    uint8_t  percentage;
    uint8_t  wasCharging;
    uint16_t reserved;
    float    lastVolts;
    uint32_t checksum;
};

// Lưu trong vùng RTC Slow Memory không bị xóa khi Deep Sleep hoặc Software Reset
RTC_NOINIT_ATTR PersistentBatteryState s_rtcBatState;

uint32_t computeChecksum(const PersistentBatteryState& st) {
    uint32_t vInt = static_cast<uint32_t>(st.lastVolts * 1000.0f);
    return st.magic ^ (static_cast<uint32_t>(st.percentage) << 8) ^
           (static_cast<uint32_t>(st.wasCharging) << 16) ^ vInt ^ 0xA55A3C69UL;
}
} // namespace

BatteryManager::BatteryManager()
    : _fastVolts(3.85f),
      _slowVolts(3.85f),
      _historyIdx(0),
      _historyFilled(false),
      _minDischargingVolts(4.30f),
      _peakChargingVolts(0.0f),
      _preChargeVolts(0.0f),
      _chgVoltageOffset(BATTERY_CHG_OFFSET_DEFAULT),
      _displayedPct(50),
      _isInitialized(false),
      _screenAwake(true),
      _lastSampleTime(0),
      _lastPctStepTime(0),
      _chargingStartTime(0),
      _lastLoadTransitionTime(0) {
    for (size_t i = 0; i < HISTORY_LEN; i++) {
        _voltHistory[i] = 3.85f;
    }
}

void BatteryManager::setScreenAwake(bool awake) {
    if (_screenAwake != awake) {
        _screenAwake = awake;
        _lastLoadTransitionTime = millis();
    }
}

float BatteryManager::readTrimmedBatteryVolts() {
    // Lấy 16 mẫu ADC liên tiếp và lọc trung bình cắt ngọn (Trimmed Mean: bỏ 4 mẫu thấp nhất & 4 mẫu cao nhất)
    // Giúp triệt tiêu hoàn toàn xung nhiễu SAR ADC trên ESP32-S3
    uint32_t samples[16];
    for (int i = 0; i < 16; i++) {
        samples[i] = analogReadMilliVolts(BATTERY_ADC_PIN);
    }

    // Insertion sort siêu nhanh cho 16 phần tử (< 5 microseconds)
    for (int i = 1; i < 16; i++) {
        uint32_t key = samples[i];
        int j = i - 1;
        while (j >= 0 && samples[j] > key) {
            samples[j + 1] = samples[j];
            j--;
        }
        samples[j + 1] = key;
    }

    uint32_t sum = 0;
    for (int i = 4; i < 12; i++) {
        sum += samples[i];
    }
    float avgPinMv = static_cast<float>(sum) / 8.0f;
    float batVolts = (avgPinMv / 1000.0f) * BATTERY_DIVIDER_RATIO * BATTERY_CALIBRATION_COEFF;

    if (batVolts > 4.35f) batVolts = 4.35f;
    if (batVolts < 0.0f)  batVolts = 0.0f;
    return batVolts;
}

void BatteryManager::savePersistentState() {
    s_rtcBatState.magic       = BAT_RTC_MAGIC;
    s_rtcBatState.percentage  = _displayedPct;
    s_rtcBatState.wasCharging = _info.isCharging ? 1 : 0;
    s_rtcBatState.reserved    = 0;
    s_rtcBatState.lastVolts   = _fastVolts;
    s_rtcBatState.checksum    = computeChecksum(s_rtcBatState);
}

bool BatteryManager::begin() {
    pinMode(BATTERY_ADC_PIN, INPUT);
    analogSetAttenuation(ADC_11db);

    // Đọc 2 cụm mẫu cách nhau 5ms để ổn định tụ lọc đầu vào ADC
    float v1 = readTrimmedBatteryVolts();
    delay(5);
    float v2 = readTrimmedBatteryVolts();
    float initVolts = 0.5f * (v1 + v2);

    _fastVolts = initVolts;
    _slowVolts = initVolts;
    for (size_t i = 0; i < HISTORY_LEN; i++) {
        _voltHistory[i] = initVolts;
    }
    _historyIdx = 0;
    _historyFilled = false;

    uint32_t now = millis();
    _lastSampleTime = now;
    _lastPctStepTime = now;
    _minDischargingVolts = initVolts;
    _peakChargingVolts = initVolts;

    // Ước tính SoC từ điện áp mở mạch (OCV) giả định đang xả và giả định đang sạc
    uint8_t dischargeEstPct = calculatePercentage(initVolts + BATTERY_LOAD_SAG_COMP_V);
    uint8_t chargeEstPct    = calculatePercentage(initVolts - BATTERY_CHG_OFFSET_DEFAULT);

    // Kiểm tra xem bộ nhớ RTC có lưu trạng thái % pin hợp lệ từ phiên trước không
    bool rtcValid = (s_rtcBatState.magic == BAT_RTC_MAGIC) &&
                    (s_rtcBatState.checksum == computeChecksum(s_rtcBatState)) &&
                    (s_rtcBatState.percentage <= 100);

    if (rtcValid) {
        int saved = static_cast<int>(s_rtcBatState.percentage);
        bool plausibleDischarge = (std::abs(saved - static_cast<int>(dischargeEstPct)) <= 22);
        bool plausibleCharge    = (std::abs(saved - static_cast<int>(chargeEstPct)) <= 22);

        if (plausibleDischarge || plausibleCharge) {
            _displayedPct = s_rtcBatState.percentage;
            // Phát hiện nếu người dùng vừa cắm sạc trước/trong khi bật máy
            if ((initVolts - s_rtcBatState.lastVolts >= BATTERY_CHG_JUMP_DETECT_V) ||
                (initVolts >= BATTERY_CHARGING_THRESH)) {
                _info.isCharging = true;
                _chargingStartTime = now;
                if (!s_rtcBatState.wasCharging && s_rtcBatState.lastVolts > 3.0f && initVolts > s_rtcBatState.lastVolts) {
                    _preChargeVolts = s_rtcBatState.lastVolts;
                    _chgVoltageOffset = constrain(initVolts - _preChargeVolts, 0.07f, 0.24f);
                } else {
                    _chgVoltageOffset = BATTERY_CHG_OFFSET_DEFAULT;
                }
            } else {
                _info.isCharging = false;
            }
        } else {
            rtcValid = false; // Thay pin khác -> tính mới từ đầu
        }
    }

    if (!rtcValid) {
        if (initVolts >= BATTERY_CHARGING_THRESH) {
            // Đang cắm sạc ở ngưỡng áp cao ngay lúc cấp nguồn lần đầu
            _info.isCharging = true;
            _chargingStartTime = now;
            _chgVoltageOffset = 0.10f;
            _displayedPct = calculatePercentage(initVolts - _chgVoltageOffset);
        } else {
            _info.isCharging = false;
            _displayedPct = dischargeEstPct;
        }
    }

    _info.voltage    = initVolts;
    _info.percentage = _displayedPct;
    _info.isLow      = (!_info.isCharging && _displayedPct <= 20);
    _isInitialized   = true;

    savePersistentState();
    return true;
}

void BatteryManager::updateChargingState(uint32_t now) {
    // Bỏ qua biến động áp do bật/tắt đèn nền màn hình trong 4.5 giây đầu
    bool inLoadTransition = (_lastLoadTransitionTime > 0 && (now - _lastLoadTransitionTime < 4500));

    // Điện áp cách đây 6 giây trong ring buffer
    float volts6sAgo = _voltHistory[_historyIdx];

    if (!_info.isCharging) {
        if (_slowVolts < _minDischargingVolts) {
            _minDischargingVolts = _slowVolts;
        }

        // Điều kiện 1: Bước nhảy điện áp dương đột ngột khi cắm cáp Type-C (+55mV trong <= 6s)
        bool stepJump = (!inLoadTransition && _historyFilled &&
                         (_fastVolts - volts6sAgo >= BATTERY_CHG_JUMP_DETECT_V));

        // Điều kiện 2: Điện áp trung bình tăng bền vững >= +35mV so với đáy xả (sạc dòng nhỏ / sạc chậm)
        bool steadyClimb = (!inLoadTransition &&
                            (_slowVolts - _minDischargingVolts >= 0.035f));

        // Điều kiện 3: Áp đầu cực vượt ngưỡng duy trì CV của TP4054 (>= 4.185V khi đang có tải)
        bool cvRailActive = (_fastVolts >= BATTERY_CHARGING_THRESH);

        if (stepJump || steadyClimb || cvRailActive) {
            _info.isCharging = true;
            _chargingStartTime = now;
            _peakChargingVolts = _fastVolts;
            _lastPctStepTime = now;

            if (stepJump && volts6sAgo > 3.1f) {
                _preChargeVolts = volts6sAgo;
                _chgVoltageOffset = constrain(_fastVolts - _preChargeVolts, 0.07f, 0.24f);
            } else if (steadyClimb && _minDischargingVolts > 3.1f) {
                _preChargeVolts = _minDischargingVolts;
                _chgVoltageOffset = BATTERY_CHG_OFFSET_DEFAULT;
            } else {
                _preChargeVolts = 0.0f;
                _chgVoltageOffset = 0.10f;
            }
        }
    } else {
        // Trong 8 giây đầu vừa cắm sạc, tinh chỉnh độ dâng áp nội trở thực tế của viên pin
        if (_preChargeVolts > 3.1f && (now - _chargingStartTime <= 8000) && (_fastVolts > _preChargeVolts)) {
            _chgVoltageOffset = constrain(_fastVolts - _preChargeVolts, 0.07f, 0.24f);
        }

        if (_fastVolts > _peakChargingVolts) {
            _peakChargingVolts = _fastVolts;
        }

        // Điều kiện 1: Sụt áp đột ngột khi rút dây sạc (-40mV trong <= 6s)
        bool stepDrop = (!inLoadTransition && _historyFilled &&
                         (_fastVolts - volts6sAgo <= -BATTERY_UNPLUG_DROP_V));

        // Điều kiện 2: Áp rơi thấp hơn đỉnh sạc >= 45mV (khi đang sạc TP4054 áp chỉ tăng hoặc đi ngang 4.20V)
        bool dropFromPeak = (_fastVolts <= (_peakChargingVolts - 0.045f));

        if (stepDrop || dropFromPeak) {
            _info.isCharging = false;
            _minDischargingVolts = _fastVolts;
            _slowVolts = _fastVolts; // Đồng bộ bộ lọc chậm về áp xả thực ngay sau khi rút sạc
            _lastPctStepTime = now;
        }
    }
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
    float dtSec = (_lastSampleTime > 0) ? ((now - _lastSampleTime) / 1000.0f) : 1.0f;
    _lastSampleTime = now;

    // 1. Đọc điện áp sạch nhiễu (16x Trimmed Mean) & cập nhật bộ lọc EMA kép
    float currentVolts = readTrimmedBatteryVolts();
    _fastVolts = (0.35f * currentVolts) + (0.65f * _fastVolts);
    _slowVolts = (0.08f * currentVolts) + (0.92f * _slowVolts);

    // 2. Nhận diện trạng thái Cắm sạc / Rút sạc trước khi ghi đè lịch sử 6s
    updateChargingState(now);

    // Cập nhật ring buffer lịch sử điện áp 6 giây
    _voltHistory[_historyIdx] = _fastVolts;
    _historyIdx = (_historyIdx + 1) % HISTORY_LEN;
    if (_historyIdx == 0) {
        _historyFilled = true;
    }

    // 3. Ước lượng điện áp mạch hở (OCV) và kiểm soát % pin đơn điệu (Monotonic Ratchet + Slew-Rate)
    if (_info.isCharging) {
        // Khi đạt pha bão hòa áp không đổi CV (>= 4.175V), dòng sạc giảm dần theo hàm mũ
        // nên độ lệch áp nội trở giảm từ từ về 0 trong ~30 phút để đạt 100% thực sự
        if (_slowVolts >= 4.175f && _chgVoltageOffset > 0.0f) {
            _chgVoltageOffset -= (0.00008f * dtSec);
            if (_chgVoltageOffset < 0.0f) _chgVoltageOffset = 0.0f;
        }

        float ocvEst = _slowVolts - _chgVoltageOffset;
        uint8_t targetPct = calculatePercentage(ocvEst);

        // Khóa đơn điệu chiều tăng: Khi sạc % pin CHỈ ĐƯỢC TĂNG từ từ (tối đa +1% mỗi 40s), KHÔNG BAO GIỜ GIẢM
        if (targetPct > _displayedPct) {
            if (now - _lastPctStepTime >= BATTERY_CHARGE_STEP_MS) {
                _displayedPct++;
                _lastPctStepTime = now;
            }
        } else {
            _lastPctStepTime = now;
        }
    } else {
        // Bù sụt áp tải động (màn hình bật tiêu thụ ~88mA -> sụt ~30mV; màn hình ngủ ~34mA -> sụt ~10mV)
        float loadSagComp = _screenAwake ? BATTERY_LOAD_SAG_COMP_V : 0.01f;
        float ocvEst = _slowVolts + loadSagComp;
        uint8_t targetPct = calculatePercentage(ocvEst);

        // Khóa đơn điệu chiều giảm: Khi KHÔNG SẠC, % pin TUYỆT ĐỐI KHÔNG BAO GIỜ TĂNG (chặn lỗi 19% -> 21%)
        if (targetPct < _displayedPct) {
            // Giới hạn tốc độ giảm: tối đa -1% mỗi 45s (hoặc 10s nếu pin cạn kiệt < 3.40V)
            uint32_t dischargeStepMs = (_fastVolts < 3.40f) ? 10000UL : BATTERY_DISCHARGE_STEP_MS;
            if (now - _lastPctStepTime >= dischargeStepMs) {
                _displayedPct--;
                _lastPctStepTime = now;
            }
        } else {
            _lastPctStepTime = now;
        }
    }

    _info.voltage    = _fastVolts;
    _info.percentage = _displayedPct;
    _info.isLow      = (!_info.isCharging && _displayedPct <= 20);

    savePersistentState();
}

uint8_t BatteryManager::calculatePercentage(float ocvVoltage) const {
    if (ocvVoltage >= BATTERY_VOLTAGE_MAX) return 100;
    if (ocvVoltage <= BATTERY_VOLTAGE_MIN) return 0;

    // Đường cong xả mạch hở chuẩn (Standard 1S LiPo OCV-SoC Curve 3.30V - 4.20V)
    static const struct {
        float v;
        uint8_t pct;
    } table[] = {
        { 4.19f, 100 },
        { 4.14f,  95 },
        { 4.08f,  90 },
        { 4.00f,  82 },
        { 3.92f,  70 },
        { 3.84f,  56 },
        { 3.78f,  42 },
        { 3.73f,  28 },
        { 3.68f,  18 },
        { 3.60f,   9 },
        { 3.48f,   3 },
        { 3.30f,   0 }
    };
    constexpr size_t NUM_POINTS = sizeof(table) / sizeof(table[0]);

    if (ocvVoltage >= table[0].v) return 100;
    if (ocvVoltage <= table[NUM_POINTS - 1].v) return 0;

    for (size_t i = 0; i < NUM_POINTS - 1; i++) {
        if (ocvVoltage >= table[i + 1].v) {
            float vDelta   = table[i].v - table[i + 1].v;
            float pctDelta = static_cast<float>(table[i].pct - table[i + 1].pct);
            float progress = (ocvVoltage - table[i + 1].v) / vDelta;
            return static_cast<uint8_t>(table[i + 1].pct + (progress * pctDelta) + 0.5f);
        }
    }
    return 0;
}

BatteryInfo BatteryManager::getInfo() const {
    return _info;
}
