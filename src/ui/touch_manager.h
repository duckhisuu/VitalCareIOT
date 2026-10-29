#pragma once
#include <Arduino.h>
#include <Wire.h>
#include "config.h"
#include "types.h"

// Các loại chip cảm ứng I2C phổ biến trên màn hình ESP32-S3
enum class TouchChipType : uint8_t {
    NONE = 0,
    FT6X36,   // FT6236, FT6336G (Địa chỉ 0x38)
    CST816,   // CST816S, CST816D, CST820 (Địa chỉ 0x15)
    GT911     // GT911, GT9271 (Địa chỉ 0x5D hoặc 0x14)
};

/**
 * @brief Lớp quản lý cảm ứng điện dung độc lập thông qua bus Wire I2C
 * Hoàn toàn không can thiệp sâu vào driver ESP-IDF để tránh xung đột I2C với cảm biến y tế.
 * Tự động phát hiện chip cảm ứng trên bus và giải mã cử chỉ vuốt (Swipe Left / Swipe Right / Tap).
 */
class TouchManager {
public:
    TouchManager();

    /**
     * @brief Quét an toàn bus I2C để tìm chip cảm ứng
     * @param wire Con trỏ tới đối tượng TwoWire đang dùng chung
     * @return true nếu phát hiện và khởi tạo thành công chip cảm ứng
     */
    bool begin(TwoWire* wire = &Wire);

    /**
     * @brief Quét trạng thái cảm ứng và nhận dạng cử chỉ vuốt
     * @return TouchGesture Cử chỉ vuốt phát hiện được (NONE nếu không có)
     */
    TouchGesture detectGesture();

    /**
     * @brief Kiểm tra nhanh chạm đánh thức màn hình ở chế độ ngủ tiết kiệm điện (Wake-on-Touch)
     * Tiêu thụ băng thông I2C cực thấp và tự nuốt sự kiện nhấc ngón tay để chống nhảy trang nhầm
     */
    bool checkWakeTouch();

    /**
     * @brief Kiểm tra hiện tại ngón tay có đang đặt trên mặt kính không
     */
    bool isTouching() const { return _isTouchDown; }

    /**
     * @brief Kiểm tra xem module có phần cứng cảm ứng khả dụng không
     */
    bool isAvailable() const { return _isAvailable; }

    /**
     * @brief Lấy loại chip cảm ứng phát hiện được
     */
    TouchChipType getChipType() const { return _chipType; }

    /**
     * @brief Đọc tọa độ điểm chạm hiện tại (nếu đang chạm)
     * @param x Con trỏ nhận giá trị X (0 - 319 theo màn hình ngang)
     * @param y Con trỏ nhận giá trị Y (0 - 239 theo màn hình ngang)
     * @return true nếu đang có ngón tay chạm trên mặt kính
     */
    bool getTouchPoint(int16_t* x, int16_t* y);

    /**
     * @brief Lấy tọa độ điểm chạm Tap gần nhất
     */
    bool getLastTapPoint(int16_t* x, int16_t* y) const {
        if (!x || !y) return false;
        *x = _startX;
        *y = _startY;
        return true;
    }

private:
    TwoWire*      _wire;
    bool          _isAvailable;
    uint8_t       _touchAddr;
    TouchChipType _chipType;

    // Máy trạng thái nhận diện cử chỉ (Gesture State Machine)
    bool          _isTouchDown;
    bool          _wakeTouchConsumed;
    int16_t       _startX, _startY;
    int16_t       _currentX, _currentY;
    unsigned long _startTime;
    unsigned long _lastPollTime;

    bool pingAddress(uint8_t addr);
    bool readFT6x36(bool* touched, int16_t* x, int16_t* y, TouchGesture* hwGesture);
    bool readCST816(bool* touched, int16_t* x, int16_t* y, TouchGesture* hwGesture);
    bool readGT911(bool* touched, int16_t* x, int16_t* y);
};
