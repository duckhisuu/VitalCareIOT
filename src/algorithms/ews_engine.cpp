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
    if (coreTemp < SKIN_DETECT_THRESHOLD_C) return 0;
    // Thân nhiệt lõi (Core Body Temperature)
    if (coreTemp >= 39.1f || coreTemp <= 35.0f) return 3;
    if (coreTemp >= 38.1f) return 1;
    return 0;
}

EWSResult EWSEngine::evaluate(int hr, int spo2, float coreTemp) {
    EWSResult result;

    // Trường hợp chưa phát hiện bệnh nhân (chưa đặt tay hoặc rời tay khỏi cảm biến)
    if (hr == 0 && coreTemp < SKIN_DETECT_THRESHOLD_C) {
        result.score = 0;
        result.level = AlertLevel::NO_PATIENT;
        result.statusTitle = "CHO TIEP XUC BENH NHAN";
        result.statusDesc = "Dat nhe dau ngon tay vao mat cam bien";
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
        result.statusTitle = "CANH BAO NGUY HIEM!";
        result.statusDesc = "Chi so bat thuong  |  Diem EWS: 3+";
        result.statusColor = MedicalColors::ALERT;
        result.textColor = MedicalColors::TEXT_WHITE;
    } else if (result.score >= 1) {
        result.level = AlertLevel::WARNING;
        result.statusTitle = "CAN THEO DOI";
        result.statusDesc = "Giao dong sinh ton  |  Diem EWS: 1-2";
        result.statusColor = MedicalColors::WARN;
        result.textColor = MedicalColors::TEXT_BLACK;
    } else {
        result.level = AlertLevel::NORMAL;
        result.statusTitle = "TINH TRANG ON DINH";
        result.statusDesc = "Diem EWS: 0  |  Chi so hoan toan binh thuong";
        result.statusColor = MedicalColors::SAFE;
        result.textColor = MedicalColors::TEXT_WHITE;
    }

    return result;
}
