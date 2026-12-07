#include "body_temp_estimator.h"
#include <Preferences.h>
#include <math.h>

namespace {
constexpr const char* NVS_NS_CFG        = "vital_cfg";
constexpr const char* NVS_KEY_TEMP_OFF  = "temp_off";
constexpr const char* NVS_KEY_TEMP_CAL  = "temp_cal";
} // namespace

void BodyTempEstimator::begin(uint32_t nowMs) {
    _current = BodyTempInfo{};
    _current.offsetC = TEMP_DEFAULT_OFFSET_C;
    _current.calibrated = false;

    Preferences prefs;
    if (prefs.begin(NVS_NS_CFG, true)) {
        bool isCal = prefs.getBool(NVS_KEY_TEMP_CAL, false);
        if (isCal) {
            int16_t savedX100 = prefs.getShort(NVS_KEY_TEMP_OFF,
                                               static_cast<int16_t>(lroundf(TEMP_DEFAULT_OFFSET_C * 100.0f)));
            float off = savedX100 / 100.0f;
            if (off >= TEMP_MIN_OFFSET_C && off <= TEMP_MAX_OFFSET_C) {
                _current.offsetC = off;
                _current.calibrated = true;
            }
        }
        prefs.end();
    }

    _lastSampleMs = nowMs;
    _sampledOnce = false;
    resetWindow();
}

void BodyTempEstimator::update(uint32_t nowMs, bool skinValid, float rawSkinC) {
    if (_sampledOnce && (nowMs - _lastSampleMs < TEMP_SAMPLE_INTERVAL_MS)) {
        // Vẫn cập nhật skinC mới nhất để hiển thị & gửi live chính xác theo từng giây
        if (skinValid) {
            _current.skinC = rawSkinC;
        }
        return;
    }

    _lastSampleMs = nowMs;
    _sampledOnce = true;

    if (!skinValid) {
        resetWindow();
        _current.state = BodyTempState::Unavailable;
        _current.skinC = 0.0f;
        return;
    }

    _current.skinC = rawSkinC;

    // Không đeo / đeo lỏng: xóa cửa sổ để đo lại từ đầu khi đeo lại
    if (rawSkinC < TEMP_MIN_WORN_SKIN_C) {
        resetWindow();
        _current.state = BodyTempState::NotWorn;
        return;
    }

    addSample(nowMs, rawSkinC);
    evaluate();
}

void BodyTempEstimator::addSample(uint32_t nowMs, float skinC) {
    size_t keep = 0;
    for (size_t i = 0; i < _sampleCount; i++) {
        if (nowMs - _samples[i].ms <= TEMP_STABLE_WINDOW_MS) {
            _samples[keep++] = _samples[i];
        }
    }
    _sampleCount = keep;

    if (_sampleCount == MAX_SAMPLES) {
        for (size_t i = 1; i < _sampleCount; i++) {
            _samples[i - 1] = _samples[i];
        }
        _sampleCount--;
    }

    _samples[_sampleCount++] = {nowMs, skinC};
}

void BodyTempEstimator::evaluate() {
    if (_sampleCount == 0) return;

    const Sample& newest = _samples[_sampleCount - 1];

    // Các mẫu trong 1 phút gần nhất
    size_t recentFirst = _sampleCount - 1;
    while (recentFirst > 0 && (newest.ms - _samples[recentFirst - 1].ms <= TEMP_AVERAGE_WINDOW_MS)) {
        recentFirst--;
    }

    float sum = 0.0f;
    for (size_t i = recentFirst; i < _sampleCount; i++) {
        sum += _samples[i].skinC;
    }
    _skinAverageC = sum / static_cast<float>(_sampleCount - recentFirst);

    uint32_t span = newest.ms - _samples[0].ms;

    // Dưới 1 phút: chưa xuất ước tính thân nhiệt cơ thể
    if (span < TEMP_FIRST_ESTIMATE_MS) {
        _current.state = BodyTempState::Measuring;
        _skinEstimateC = 0.0f;
        _current.bodyC = 0.0f;
        _hasEstimate = false;
        return;
    }

    // Đủ cửa sổ 3 phút (trừ 1 chu kỳ lấy mẫu cho jitter) và độ dốc hồi quy <= 0.05 °C/phút -> Stable
    bool fullWindow = (span + TEMP_SAMPLE_INTERVAL_MS >= TEMP_STABLE_WINDOW_MS);
    if (fullWindow && fabsf(slopeFrom(0)) <= TEMP_MAX_STABLE_RATE) {
        _current.state = BodyTempState::Stable;
        _skinEstimateC = _skinAverageC;
        _current.bodyC = _skinEstimateC + _current.offsetC;
        _hasEstimate = true;
        return;
    }

    // Đang ấm lên: dự đoán nhiệt độ da cân bằng bằng mô hình làm ấm hàm mũ (tau = 6 phút)
    float correction = TEMP_WARMUP_TAU_MIN * slopeFrom(recentFirst);
    if (correction < 0.0f) {
        correction = 0.0f;
    } else if (correction > TEMP_MAX_WARMUP_CORR_C) {
        correction = TEMP_MAX_WARMUP_CORR_C;
    }

    _current.state = BodyTempState::Stabilizing;
    _skinEstimateC = _skinAverageC + correction;
    _current.bodyC = _skinEstimateC + _current.offsetC;
    _hasEstimate = true;
}

float BodyTempEstimator::slopeFrom(size_t first) const {
    size_t count = _sampleCount - first;
    if (count < 2) return 0.0f;

    float meanX = 0.0f;
    float meanY = 0.0f;
    for (size_t i = first; i < _sampleCount; i++) {
        meanX += static_cast<float>(_samples[i].ms - _samples[first].ms) / 60000.0f;
        meanY += _samples[i].skinC;
    }
    meanX /= static_cast<float>(count);
    meanY /= static_cast<float>(count);

    float covariance = 0.0f;
    float variance = 0.0f;
    for (size_t i = first; i < _sampleCount; i++) {
        float dx = static_cast<float>(_samples[i].ms - _samples[first].ms) / 60000.0f - meanX;
        covariance += dx * (_samples[i].skinC - meanY);
        variance += dx * dx;
    }
    return (variance > 0.0f) ? (covariance / variance) : 0.0f;
}

void BodyTempEstimator::resetWindow() {
    _sampleCount = 0;
    _skinAverageC = 0.0f;
    _skinEstimateC = 0.0f;
    _current.bodyC = 0.0f;
    _hasEstimate = false;
}

bool BodyTempEstimator::calibrate(float referenceC) {
    if (!_current.stable()) {
        return false;
    }
    return setOffset(referenceC - _skinAverageC);
}

bool BodyTempEstimator::setOffset(float offsetC) {
    if (offsetC < TEMP_MIN_OFFSET_C || offsetC > TEMP_MAX_OFFSET_C) {
        return false;
    }
    _current.offsetC = offsetC;
    _current.calibrated = true;
    persistOffsetToNvs(static_cast<int16_t>(lroundf(offsetC * 100.0f)));

    if (_hasEstimate) {
        _current.bodyC = _skinEstimateC + offsetC;
    }
    return true;
}

void BodyTempEstimator::resetOffset() {
    _current.offsetC = TEMP_DEFAULT_OFFSET_C;
    _current.calibrated = false;
    clearOffsetInNvs();

    if (_hasEstimate) {
        _current.bodyC = _skinEstimateC + TEMP_DEFAULT_OFFSET_C;
    }
}

void BodyTempEstimator::persistOffsetToNvs(int16_t offsetX100) {
    Preferences prefs;
    if (prefs.begin(NVS_NS_CFG, false)) {
        prefs.putShort(NVS_KEY_TEMP_OFF, offsetX100);
        prefs.putBool(NVS_KEY_TEMP_CAL, true);
        prefs.end();
    }
}

void BodyTempEstimator::clearOffsetInNvs() {
    Preferences prefs;
    if (prefs.begin(NVS_NS_CFG, false)) {
        prefs.remove(NVS_KEY_TEMP_OFF);
        prefs.putBool(NVS_KEY_TEMP_CAL, false);
        prefs.end();
    }
}
