#pragma once
#include "types.h"
#include "config.h"

/**
 * @brief Bộ công cụ tính điểm cảnh báo sớm y tế NEWS2 (Royal College of Physicians)
 * Dựa trên 3 chỉ số sinh tồn đo liên tục: Nhịp tim (HR), SpO2 (Scale 1), Thân nhiệt lõi (Core Temp).
 */
class EWSEngine {
public:
    /**
     * @brief Đánh giá toàn diện các chỉ số sinh tồn và trả về kết quả EWS
     * @param hr Nhịp tim (bpm)
     * @param spo2 Nồng độ bão hòa oxy máu (%)
     * @param coreTemp Thân nhiệt lõi (°C)
     * @param fingerDetected Cảm biến phát hiện tiếp xúc ngón tay / bề mặt da
     * @return EWSResult Chứa điểm số, phân cấp cảnh báo và chuỗi giao diện hiển thị
     */
    static EWSResult evaluate(int hr, int spo2, float coreTemp, bool fingerDetected = true);

    /**
     * @brief Tính điểm thành phần theo nhịp tim (HR)
     */
    static int calculateHRScore(int hr);

    /**
     * @brief Tính điểm thành phần theo độ bão hòa oxy (SpO2)
     */
    static int calculateSpO2Score(int spo2);

    /**
     * @brief Tính điểm thành phần theo thân nhiệt lõi
     */
    static int calculateTempScore(float coreTemp);
};
