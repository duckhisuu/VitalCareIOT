#include "ews_engine.h"
#include <math.h>

// =============================================================================
// CHUẨN QUỐC TẾ NEWS2 (ROYAL COLLEGE OF PHYSICIANS - RCP)
// =============================================================================

int EWSEngine::calculateHRScore(int hr) {
    if (hr <= 0) return 0; // Chưa có giá trị nhịp tim hợp lệ
    if (hr <= 40 || hr >= 131) return 3; // Red Score: <= 40 hoặc >= 131 bpm
    if (hr >= 111) return 2;             // 111 - 130 bpm
    if (hr <= 50 || hr >= 91) return 1;  // 41 - 50 hoặc 91 - 110 bpm
    return 0;                            // 51 - 90 bpm (Bình thường chuẩn NEWS2)
}

int EWSEngine::calculateSpO2Score(int spo2) {
    if (spo2 <= 0) return 0; // Chưa đo xong SpO2
    // SpO2 Scale 1 (Bệnh nhân thông thường, không suy hô hấp tăng CO2 mạn)
    if (spo2 <= 91) return 3; // Red Score: <= 91%
    if (spo2 <= 93) return 2; // 92 - 93%
    if (spo2 <= 95) return 1; // 94 - 95%
    return 0;                 // >= 96% (Bình thường chuẩn NEWS2)
}

int EWSEngine::calculateTempScore(float coreTemp) {
    if (coreTemp < 30.0f) return 0; // Chưa tiếp xúc da hoặc không có nhiệt độ hợp lệ

    // Làm tròn về 0.1°C để tránh sai số dấu phẩy động tại các ranh giới 35.0 / 36.0 / 38.0 / 39.0
    int tempTenths = static_cast<int>(lroundf(coreTemp * 10.0f));
    if (tempTenths <= 350) return 3; // Red Score: <= 35.0°C (Hạ thân nhiệt nặng)
    if (tempTenths <= 360) return 1; // 35.1 - 36.0°C
    if (tempTenths <= 380) return 0; // 36.1 - 38.0°C (Bình thường chuẩn NEWS2)
    if (tempTenths <= 390) return 1; // 38.1 - 39.0°C
    return 2;                        // >= 39.1°C (NEWS2 không có mức 3 điểm cho sốt cao)
}

EWSResult EWSEngine::evaluate(int hr, int spo2, float coreTemp, bool fingerDetected) {
    EWSResult result;

    // Trường hợp chưa phát hiện bệnh nhân (chưa đặt tay hoặc rời tay khỏi cảm biến)
    if (!fingerDetected || (hr == 0 && spo2 == 0)) {
        result.score = 0;
        result.hasRedScore = false;
        result.level = AlertLevel::NO_PATIENT;
        result.statusTitle = "CHỜ ĐEO THIẾT BỊ";
        result.statusDesc = "Đeo sát vào mặt trong cổ tay";
        result.statusColor = MedicalColors::STANDBY;
        result.textColor = MedicalColors::TEXT_DIM;
        return result;
    }

    // Tính điểm từng thành phần theo bảng NEWS2 (RCP)
    int hrScore   = calculateHRScore(hr);
    int spo2Score = calculateSpO2Score(spo2);
    int tempScore = calculateTempScore(coreTemp);

    result.score = hrScore + spo2Score + tempScore;
    result.hasRedScore = (hrScore >= 3 || spo2Score >= 3 || tempScore >= 3);

    // Ngưỡng phản ứng lâm sàng chuẩn RCP NEWS2:
    // - Tổng >= 7            : Nguy cơ CAO (Cấp cứu khẩn cấp)
    // - Tổng 5 - 6           : Nguy cơ TRUNG BÌNH (Bác sĩ khám khẩn cấp)
    // - Tổng 1 - 4 + Red (=3): Nguy cơ THẤP-TRUNG BÌNH (Đánh giá khẩn cấp đơn chỉ số)
    // - Tổng 1 - 4 (không 3) : Nguy cơ THẤP (Theo dõi sát mỗi 4-6 giờ, KHÔNG hú còi SOS)
    // - Tổng = 0             : Nguy cơ THẤP / Ổn định (Theo dõi định kỳ)
    if (result.score >= 7) {
        result.level = AlertLevel::CRITICAL;
        result.statusTitle = "NGUY CƠ CAO • CẤP CỨU!";
        result.statusDesc = "NEWS2 >= 7 • Cấp cứu khẩn cấp ngay";
        result.statusColor = MedicalColors::ALERT;
        result.textColor = MedicalColors::TEXT_WHITE;
    } else if (result.score >= 5) {
        result.level = AlertLevel::CRITICAL;
        result.statusTitle = "NGUY CƠ TRUNG BÌNH!";
        result.statusDesc = "NEWS2 5-6 • Bác sĩ khám khẩn cấp";
        result.statusColor = MedicalColors::ALERT;
        result.textColor = MedicalColors::TEXT_WHITE;
    } else if (result.hasRedScore) {
        result.level = AlertLevel::CRITICAL;
        result.statusTitle = "RED SCORE (ĐƠN LẺ = 3)!";
        result.statusDesc = "Chỉ số cực trị • Đánh giá khẩn cấp";
        result.statusColor = MedicalColors::ALERT;
        result.textColor = MedicalColors::TEXT_WHITE;
    } else if (result.score >= 1) {
        result.level = AlertLevel::WARNING;
        result.statusTitle = "NGUY CƠ THẤP • THEO DÕI";
        result.statusDesc = "NEWS2 1-4 • Theo dõi mỗi 4-6 giờ";
        result.statusColor = MedicalColors::WARN;
        result.textColor = MedicalColors::TEXT_BLACK;
    } else {
        result.level = AlertLevel::NORMAL;
        result.statusTitle = "TÌNH TRẠNG ỔN ĐỊNH";
        result.statusDesc = "NEWS2: 0 • Chỉ số bình thường";
        result.statusColor = MedicalColors::SAFE;
        result.textColor = MedicalColors::TEXT_WHITE;
    }

    return result;
}
