#include "ews_engine.h"
#include <math.h>

// =============================================================================
// ĐIỂM CẢNH BÁO SỚM DỰA TRÊN NEWS2 (3/6 CHỈ SỐ, TỐI ĐA 9 ĐIỂM — RCP 2017)
// =============================================================================

int EWSEngine::calculateHRScore(int hr) {
    if (hr <= 0) return 0;
    if (hr <= 40 || hr >= 131) return 3; // Red Score: <= 40 hoặc >= 131 bpm
    if (hr >= 111) return 2;             // 111 - 130 bpm
    if (hr <= 50 || hr >= 91) return 1;  // 41 - 50 hoặc 91 - 110 bpm
    return 0;                            // 51 - 90 bpm
}

int EWSEngine::calculateSpO2Score(int spo2) {
    if (spo2 <= 0) return 0;
    if (spo2 <= 91) return 3; // Red Score: <= 91%
    if (spo2 <= 93) return 2; // 92 - 93%
    if (spo2 <= 95) return 1; // 94 - 95%
    return 0;                 // >= 96%
}

int EWSEngine::calculateTempScore(float bodyTemp) {
    if (bodyTemp < 30.0f) return 0;
    int tempTenths = static_cast<int>(lroundf(bodyTemp * 10.0f));
    if (tempTenths <= 350) return 3; // Red Score: <= 35.0°C (hạ thân nhiệt nặng)
    if (tempTenths <= 360) return 1; // 35.1 - 36.0°C
    if (tempTenths <= 380) return 0; // 36.1 - 38.0°C
    if (tempTenths <= 390) return 1; // 38.1 - 39.0°C
    return 2;                        // >= 39.1°C
}

static void applyLabels(EWSResult& result) {
    if (result.level == AlertLevel::NO_PATIENT) {
        result.statusTitle = "CHỜ ĐEO THIẾT BỊ";
        result.statusDesc  = "Đặt tay hoặc đeo sát cảm biến";
        result.statusColor = MedicalColors::STANDBY;
        result.textColor   = MedicalColors::TEXT_DIM;
    } else if (result.level == AlertLevel::CRITICAL) {
        if (result.score >= 7) {
            result.statusTitle = "NGUY CƠ CAO • CẤP CỨU!";
            result.statusDesc  = "EWS >= 7 • Đánh giá khẩn cấp ngay";
        } else if (result.score >= 5) {
            result.statusTitle = "NGUY CƠ TRUNG BÌNH!";
            result.statusDesc  = "EWS 5-6 • Bác sĩ kiểm tra sớm";
        } else {
            result.statusTitle = "CHỈ SỐ 3 ĐIỂM (RED)!";
            result.statusDesc  = "Chỉ số cực trị • Đánh giá khẩn cấp";
        }
        result.statusColor = MedicalColors::ALERT;
        result.textColor   = MedicalColors::TEXT_WHITE;
    } else if (result.level == AlertLevel::WARNING) {
        result.statusTitle = "THEO DÕI (CẢNH BÁO)";
        result.statusDesc  = "EWS 1-4 • Tiếp tục theo dõi sát";
        result.statusColor = MedicalColors::WARN;
        result.textColor   = MedicalColors::TEXT_BLACK;
    } else {
        result.statusTitle = "TÌNH TRẠNG ỔN ĐỊNH";
        result.statusDesc  = "EWS: 0 (3 chỉ số) • Bình thường";
        result.statusColor = MedicalColors::SAFE;
        result.textColor   = MedicalColors::TEXT_WHITE;
    }
}

EWSResult EWSEngine::evaluate(int hr, int spo2, float bodyTemp, bool fingerDetected, bool tempCalibrated) {
    EWSResult result{};

    bool hasHr   = (fingerDetected && hr > 0);
    bool hasSpo2 = (fingerDetected && spo2 > 0 && spo2 <= 100);
    bool hasTemp = (bodyTemp >= 30.0f);

    if (!hasHr && !hasSpo2 && !hasTemp) {
        result.level = AlertLevel::NO_PATIENT;
        applyLabels(result);
        return result;
    }

    int totalNoTemp = 0;
    bool redNoTemp  = false;

    if (hasHr) {
        int s = calculateHRScore(hr);
        totalNoTemp += s;
        redNoTemp   |= (s >= 3);
        result.hrScored = (s > 0);
        if (hr < ALERT_EXTREME_LOW_HR || hr > ALERT_EXTREME_HIGH_HR) {
            result.extreme = true;
        }
    }

    if (hasSpo2) {
        int s = calculateSpO2Score(spo2);
        totalNoTemp += s;
        redNoTemp   |= (s >= 3);
        result.spo2Scored = (s > 0);
        if (spo2 <= ALERT_EXTREME_SPO2) {
            result.extreme = true;
        }
    }

    result.score       = totalNoTemp;
    result.hasRedScore = redNoTemp;
    result.criticalWithoutTemp = (redNoTemp || totalNoTemp >= 5);

    if (hasTemp) {
        int s = calculateTempScore(bodyTemp);
        result.score       += s;
        result.hasRedScore |= (s >= 3);
        result.tempScored   = (s > 0);
        result.tempCalibrated = tempCalibrated;
    }

    if (result.hasRedScore || result.score >= 5) {
        result.level = AlertLevel::CRITICAL;
    } else if (result.score >= 1) {
        result.level = AlertLevel::WARNING;
    } else {
        result.level = AlertLevel::NORMAL;
    }

    applyLabels(result);
    return result;
}

EWSResult EWSEngine::evaluate(const SensorData& data) {
    // Giống StickS3 (EarlyWarning.h:89): chỉ chấm điểm nhiệt độ khi đã cân bằng Stable
    // vì số tạm thời lúc đang ấm lên có thể lệch ±0.7°C.
    int   hr   = data.heartRateValid ? static_cast<int>(data.rawHeartRate) : 0;
    int   spo2 = data.spo2Valid      ? static_cast<int>(data.rawSpO2)      : 0;
    float temp = (data.bodyTemp.stable() && data.bodyTemp.hasEstimate()) ? data.bodyTemp.bodyC : 0.0f;
    return evaluate(hr, spo2, temp, data.fingerDetected, data.bodyTemp.calibrated);
}

// =============================================================================
// BỘ LỌC THỜI GIAN CẢNH BÁO (ALERT FILTER — THAM CHIẾU STICKS3 AlertService)
// =============================================================================

bool AlertFilter::alarmVitalsMissing(const SensorData& data) const {
    if (_alarmSnapshot.hrScored && !data.heartRateValid) return true;
    if (_alarmSnapshot.spo2Scored && !data.spo2Valid)    return true;
    if (_alarmSnapshot.tempScored && !(data.bodyTemp.stable() && data.bodyTemp.hasEstimate())) return true;
    return false;
}

EWSResult AlertFilter::update(uint32_t nowMs, const SensorData& data) {
    EWSResult raw = EWSEngine::evaluate(data);

    if (!_activeCritical) {
        if (raw.level != AlertLevel::CRITICAL) {
            _pending = false;
            _lastResult = raw;
            return _lastResult;
        }

        if (!_pending) {
            _pending = true;
            _pendingSinceMs = nowMs;
        }

        uint32_t requiredMs = ALERT_CONFIRM_MS;
        if (!raw.criticalWithoutTemp && !raw.tempCalibrated) {
            requiredMs = ALERT_UNCAL_TEMP_CONFIRM_MS;
        }

        if (raw.extreme || (nowMs - _pendingSinceMs >= requiredMs)) {
            _pending = false;
            _clearing = false;
            _activeCritical = true;
            _silenced = false;
            _alarmSnapshot = raw;
            if (Serial) {
                Serial.printf("[ALERT] CRITICAL confirmed (EWS=%d%s)\n",
                              raw.score, raw.extreme ? ", EXTREME" : "");
            }
        } else {
            // Đang chờ xác nhận 8 s: chỉ hiển thị mức WARNING, chưa hú còi
            raw.level = AlertLevel::WARNING;
            applyLabels(raw);
            raw.statusTitle = "ĐANG XÁC NHẬN CẢNH BÁO";
            raw.statusDesc  = "Giữ yên tay để xác nhận chỉ số...";
            _lastResult = raw;
            return _lastResult;
        }
    } else {
        // Đang trong trạng thái CRITICAL
        if (raw.level == AlertLevel::CRITICAL) {
            _clearing = false;
            if (_silenced && raw.score > _scoreAtSilence) {
                _silenced = false;
                if (Serial) {
                    Serial.printf("[ALERT] Escalated %d -> %d, alarm re-enabled!\n",
                                  _scoreAtSilence, raw.score);
                }
            }
            _alarmSnapshot = raw;
        } else {
            bool missing = alarmVitalsMissing(data);
            _alarmSnapshot.signalLost = missing;

            if (missing) {
                _clearing = false;
            } else {
                if (!_clearing) {
                    _clearing = true;
                    _clearingSinceMs = nowMs;
                }
                if (nowMs - _clearingSinceMs >= ALERT_CLEAR_MS) {
                    _activeCritical = false;
                    _clearing = false;
                    _pending = false;
                    _silenced = false;
                    _alarmSnapshot = EWSResult{};
                    if (Serial) Serial.println("[ALERT] Cleared after 15s normal readings.");
                    _lastResult = raw;
                    return _lastResult;
                }
            }
        }
    }

    // Xử lý hết hạn im còi 120 s
    uint32_t remainMs = 0;
    if (_activeCritical && _silenced) {
        uint32_t elapsed = nowMs - _silencedAtMs;
        if (elapsed < ALERT_SILENCE_MS) {
            remainMs = ALERT_SILENCE_MS - elapsed;
        } else if (raw.level == AlertLevel::CRITICAL) {
            _silenced = false;
            if (Serial) Serial.println("[ALERT] Silence (120s) expired, still CRITICAL!");
        }
    }

    EWSResult out = _alarmSnapshot;
    out.level = AlertLevel::CRITICAL;
    applyLabels(out);
    if (out.signalLost) {
        out.statusDesc = "Mất tín hiệu • Vui lòng đo lại!";
    }
    out.silenced = _silenced;
    out.silenceRemainingMs = remainMs;
    out.soundOn = _activeCritical && !_silenced;
    _lastResult = out;
    return _lastResult;
}

bool AlertFilter::acknowledge(uint32_t nowMs) {
    if (!_activeCritical) return false;
    _silenced = true;
    _silencedAtMs = nowMs;
    _scoreAtSilence = _alarmSnapshot.score;
    _lastResult.silenced = true;
    _lastResult.silenceRemainingMs = ALERT_SILENCE_MS;
    _lastResult.soundOn = false;
    if (Serial) {
        Serial.printf("[ALERT] Silenced for 120s (EWS=%d).\n", _scoreAtSilence);
    }
    return true;
}
