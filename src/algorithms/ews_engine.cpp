#include "ews_engine.h"

int EWSEngine::calculateHRScore(int hr) {
    if (hr <= 0) return 0;
    // Dải nghỉ ngơi sinh lý bình thường: 60 - 100 bpm
    if (hr < 40 || hr > 130) return 3;
    if (hr >= 115) return 2;
    if (hr <= 50 || hr >= 101) return 1;
    return 0;
}

int EWSEngine::calculateSpO2Score(int spo2) {
    if (spo2 <= 0) return 0;
    // Độ bão hòa oxy máu
    if (spo2 <= 91) return 3;
    if (spo2 <= 93) return 2;
    if (spo2 <= 95) return 1;
    return 0;
}

int EWSEngine::calculateTempScore(float coreTemp) {
    if (coreTemp < 32.0f) return 0; // Dưới 32°C là chưa tiếp xúc da hoàn toàn hoặc cảm biến đang ổn định nhiệt
    // Đánh giá thân nhiệt lõi (Core Body Temperature) chuẩn lâm sàng
    if (coreTemp >= 39.5f) return 3; // Sốt cao nguy kịch
    if (coreTemp >= 38.5f) return 2; // Sốt vừa
    if (coreTemp >= 37.8f) return 1; // Sốt nhẹ
    if (coreTemp >= 35.5f) return 0; // Thân nhiệt bình thường (35.5°C - 37.7°C)
    if (coreTemp >= 34.0f) return 1; // Hạ thân nhiệt nhẹ (theo dõi)
    if (coreTemp >= 32.0f) return 2; // Hạ thân nhiệt trung bình
    return 3;                        // Hạ thân nhiệt nặng
}

EWSResult EWSEngine::evaluate(int hr, int spo2, float coreTemp, bool fingerDetected) {
    EWSResult result;

    // Trường hợp chưa phát hiện bệnh nhân (chưa đặt tay hoặc rời tay khỏi cảm biến)
    if (!fingerDetected || (hr == 0 && spo2 == 0)) {
        result.score = 0;
        result.level = AlertLevel::NO_PATIENT;
        result.statusTitle = "CHỜ ĐEO THIẾT BỊ";
        result.statusDesc = "Đeo sát vào mặt trong cổ tay";
        result.statusColor = MedicalColors::STANDBY;
        result.textColor = MedicalColors::TEXT_DIM;
        return result;
    }

    // Đã có dữ liệu tiếp xúc, tính điểm từng phần
    int hrScore = calculateHRScore(hr);
    int spo2Score = calculateSpO2Score(spo2);
    int tempScore = calculateTempScore(coreTemp);

    result.score = hrScore + spo2Score + tempScore;

    // Phân cấp mức độ nguy cơ lâm sàng
    if (result.score >= 3) {
        result.level = AlertLevel::CRITICAL;
        result.statusTitle = "CẢNH BÁO NGUY HIỂM!";
        result.statusDesc = "EWS: 3+ • Cần cấp cứu y tế";
        result.statusColor = MedicalColors::ALERT;
        result.textColor = MedicalColors::TEXT_WHITE;
    } else if (result.score >= 1) {
        result.level = AlertLevel::WARNING;
        result.statusTitle = "CẦN THEO DÕI";
        result.statusDesc = "EWS: 1-2 • Dao động sinh tồn";
        result.statusColor = MedicalColors::WARN;
        result.textColor = MedicalColors::TEXT_BLACK;
    } else {
        result.level = AlertLevel::NORMAL;
        result.statusTitle = "TÌNH TRẠNG ỔN ĐỊNH";
        result.statusDesc = "EWS: 0 • Chỉ số bình thường";
        result.statusColor = MedicalColors::SAFE;
        result.textColor = MedicalColors::TEXT_WHITE;
    }

    return result;
}
