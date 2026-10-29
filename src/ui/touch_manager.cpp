#include "touch_manager.h"

TouchManager::TouchManager()
    : _wire(&Wire),
      _isAvailable(false),
      _touchAddr(0),
      _chipType(TouchChipType::NONE),
      _isTouchDown(false),
      _wakeTouchConsumed(false),
      _startX(0),
      _startY(0),
      _currentX(0),
      _currentY(0),
      _startTime(0),
      _lastPollTime(0) {}

bool TouchManager::pingAddress(uint8_t addr) {
    if (!_wire) return false;
    _wire->beginTransmission(addr);
    return (_wire->endTransmission() == 0);
}

bool TouchManager::begin(TwoWire* wire) {
    _wire = wire;
    _isAvailable = false;
    _chipType = TouchChipType::NONE;

    if (!_wire) return false;

    // 1. Phần cứng Reset chip cảm ứng FT6336G trên board ES3C28P (GPIO 18 Active LOW)
    if (TOUCH_PIN_RST >= 0) {
        pinMode(TOUCH_PIN_RST, OUTPUT);
        digitalWrite(TOUCH_PIN_RST, LOW);  // Kéo LOW để kích hoạt Reset
        delay(10);
        digitalWrite(TOUCH_PIN_RST, HIGH); // Kéo HIGH để chip thức dậy
        delay(50);                         // Chờ chip sẵn sàng nhận lệnh I2C
    }

    if (TOUCH_PIN_INT >= 0) {
        pinMode(TOUCH_PIN_INT, INPUT_PULLUP);
    }

    // 2. Quét an toàn các địa chỉ I2C của chip cảm ứng điện dung
    if (pingAddress(0x38)) {
        _touchAddr = 0x38;
        _chipType = TouchChipType::FT6X36;
        _isAvailable = true;
        Serial.println("[TOUCH] Detected FT6236/FT6336 capacitive touch at I2C 0x38 (Reset OK).");
    } else if (pingAddress(0x15)) {
        _touchAddr = 0x15;
        _chipType = TouchChipType::CST816;
        _isAvailable = true;
        Serial.println("[TOUCH] Detected CST816 capacitive touch at I2C 0x15.");
    } else if (pingAddress(0x5D)) {
        _touchAddr = 0x5D;
        _chipType = TouchChipType::GT911;
        _isAvailable = true;
        Serial.println("[TOUCH] Detected GT911 capacitive touch at I2C 0x5D.");
    } else if (pingAddress(0x14)) {
        _touchAddr = 0x14;
        _chipType = TouchChipType::GT911;
        _isAvailable = true;
        Serial.println("[TOUCH] Detected GT911 capacitive touch at I2C 0x14.");
    } else {
        _isAvailable = false;
        Serial.println("[TOUCH] No capacitive touch controller detected on I2C bus.");
        Serial.println("[TOUCH] Screen navigation active via Buttons (GPIO 7/0).");
    }

    return _isAvailable;
}

bool TouchManager::readFT6x36(bool* touched, int16_t* x, int16_t* y, TouchGesture* hwGesture) {
    *touched = false;
    *hwGesture = TouchGesture::NONE;

    _wire->beginTransmission(_touchAddr);
    _wire->write(0x01); // Đọc từ thanh ghi Gesture ID
    if (_wire->endTransmission() != 0) return false;

    if (_wire->requestFrom(_touchAddr, static_cast<uint8_t>(6)) != 6) return false;

    uint8_t gesture = _wire->read();
    uint8_t td_stat = _wire->read();
    uint8_t x_msb   = _wire->read();
    uint8_t x_lsb   = _wire->read();
    uint8_t y_msb   = _wire->read();
    uint8_t y_lsb   = _wire->read();

    uint8_t count = td_stat & 0x0F;
    if (count > 0 && count <= 2) {
        *touched = true;
        int16_t rawX = ((x_msb & 0x0F) << 8) | x_lsb;
        int16_t rawY = ((y_msb & 0x0F) << 8) | y_lsb;

        // Chuyển đổi tọa độ từ tấm nền dọc 240x320 sang màn hình ngang 320x240
        *x = rawY;
        *y = rawX;
    }

    // Nhận diện cử chỉ phần cứng của FT6336: 0x14=Move Right, 0x1C=Move Left, 0x10=Move Up, 0x18=Move Down
    if (gesture == 0x14) {
        *hwGesture = TouchGesture::SWIPE_RIGHT;
    } else if (gesture == 0x1C) {
        *hwGesture = TouchGesture::SWIPE_LEFT;
    } else if (gesture == 0x10) {
        *hwGesture = TouchGesture::SWIPE_UP;
    } else if (gesture == 0x18) {
        *hwGesture = TouchGesture::SWIPE_DOWN;
    }

    return true;
}

bool TouchManager::readCST816(bool* touched, int16_t* x, int16_t* y, TouchGesture* hwGesture) {
    *touched = false;
    *hwGesture = TouchGesture::NONE;

    _wire->beginTransmission(_touchAddr);
    _wire->write(0x01);
    if (_wire->endTransmission() != 0) return false;

    if (_wire->requestFrom(_touchAddr, static_cast<uint8_t>(6)) != 6) return false;

    uint8_t gesture = _wire->read();
    uint8_t points  = _wire->read();
    uint8_t x_msb   = _wire->read();
    uint8_t x_lsb   = _wire->read();
    uint8_t y_msb   = _wire->read();
    uint8_t y_lsb   = _wire->read();

    if (points > 0) {
        *touched = true;
        int16_t rawX = ((x_msb & 0x0F) << 8) | x_lsb;
        int16_t rawY = ((y_msb & 0x0F) << 8) | y_lsb;
        *x = rawY;
        *y = rawX;
    }

    // CST816: 0x01=Swipe Up, 0x02=Swipe Down, 0x03=Swipe Left, 0x04=Swipe Right, 0x05=Click/Tap
    if (gesture == 0x01) {
        *hwGesture = TouchGesture::SWIPE_UP;
    } else if (gesture == 0x02) {
        *hwGesture = TouchGesture::SWIPE_DOWN;
    } else if (gesture == 0x03) {
        *hwGesture = TouchGesture::SWIPE_LEFT;
    } else if (gesture == 0x04) {
        *hwGesture = TouchGesture::SWIPE_RIGHT;
    } else if (gesture == 0x05) {
        *hwGesture = TouchGesture::TAP;
    }

    return true;
}

bool TouchManager::getTouchPoint(int16_t* x, int16_t* y) {
    if (!_isAvailable) return false;
    bool touched = false;
    TouchGesture hwG = TouchGesture::NONE;

    if (_chipType == TouchChipType::FT6X36) {
        readFT6x36(&touched, x, y, &hwG);
    } else if (_chipType == TouchChipType::CST816) {
        readCST816(&touched, x, y, &hwG);
    }
    return touched;
}

bool TouchManager::checkWakeTouch() {
    if (!_isAvailable) return false;

    unsigned long now = millis();
    // Nếu chân ngắt INT báo LOW -> đọc ngay lập tức; ngược lại quét thưa 60ms/lần tiết kiệm năng lượng
    bool intAsserted = (TOUCH_PIN_INT >= 0 && digitalRead(TOUCH_PIN_INT) == LOW);
    if (!intAsserted && (now - _lastPollTime < 60)) {
        return false;
    }
    _lastPollTime = now;

    bool touched = false;
    int16_t x = 0, y = 0;
    TouchGesture hwGesture = TouchGesture::NONE;

    if (_chipType == TouchChipType::FT6X36) {
        if (!readFT6x36(&touched, &x, &y, &hwGesture)) return false;
    } else if (_chipType == TouchChipType::CST816) {
        if (!readCST816(&touched, &x, &y, &hwGesture)) return false;
    } else {
        return false;
    }

    if (touched) {
        _isTouchDown = true;
        _wakeTouchConsumed = true;
        _startX = x;
        _startY = y;
        _currentX = x;
        _currentY = y;
        _startTime = now;
        return true;
    }
    return false;
}

TouchGesture TouchManager::detectGesture() {
    if (!_isAvailable) return TouchGesture::NONE;

    unsigned long now = millis();
    // Giới hạn tần số đọc I2C Touch ở mức 40Hz (25ms/lần)
    if (now - _lastPollTime < 25) return TouchGesture::NONE;
    _lastPollTime = now;

    bool touched = false;
    int16_t x = 0, y = 0;
    TouchGesture hwGesture = TouchGesture::NONE;

    if (_chipType == TouchChipType::FT6X36) {
        if (!readFT6x36(&touched, &x, &y, &hwGesture)) return TouchGesture::NONE;
    } else if (_chipType == TouchChipType::CST816) {
        if (!readCST816(&touched, &x, &y, &hwGesture)) return TouchGesture::NONE;
    } else {
        return TouchGesture::NONE;
    }

    // Nếu cú chạm này vừa dùng để đánh thức màn hình -> bỏ qua cử chỉ cho tới khi nhấc tay ra
    if (_wakeTouchConsumed) {
        if (!touched) {
            _wakeTouchConsumed = false;
            _isTouchDown = false;
        }
        return TouchGesture::NONE;
    }

    // Bộ nhận diện cử chỉ phần mềm (Software Gesture State Machine trên tọa độ xoay ngang)
    // 1. Bắt đầu chạm (Touch Down)
    if (touched && !_isTouchDown) {
        _isTouchDown = true;
        _startX = x;
        _startY = y;
        _currentX = x;
        _currentY = y;
        _startTime = now;
        return TouchGesture::NONE;
    }

    // 2. Đang rê ngón tay (Touch Move)
    if (touched && _isTouchDown) {
        _currentX = x;
        _currentY = y;
        return TouchGesture::NONE;
    }

    // 3. Nhấc ngón tay (Touch Release)
    if (!touched && _isTouchDown) {
        _isTouchDown = false;
        unsigned long duration = now - _startTime;
        int16_t deltaX = _currentX - _startX;
        int16_t deltaY = _currentY - _startY;
        int16_t absX = abs(deltaX);
        int16_t absY = abs(deltaY);

        if (duration >= 40 && duration <= SWIPE_MAX_TIME_MS) {
            // Vuốt dọc (Vertical Swipe) -> Cuộn danh sách lịch sử đo lên / xuống (>= 30px, góc dọc rõ rệt)
            if (absY >= 30 && absY > (int16_t)(absX * 1.25f)) {
                if (deltaY < 0) {
                    Serial.printf("[TOUCH] Swipe Up (dy=%d, dt=%lums) -> Cuộn xuống\n", deltaY, duration);
                    return TouchGesture::SWIPE_UP;
                } else {
                    Serial.printf("[TOUCH] Swipe Down (dy=%d, dt=%lums) -> Cuộn lên\n", deltaY, duration);
                    return TouchGesture::SWIPE_DOWN;
                }
            }
            // Vuốt ngang (Horizontal Swipe) -> Chuyển màn hình (Cần cử chỉ vuốt dứt khoát >= 40px)
            else if (absX >= 40 && absX > (int16_t)(absY * 1.25f)) {
                if (deltaX < 0) {
                    Serial.printf("[TOUCH] Swipe Left (dx=%d, dy=%d, dt=%lums)\n", deltaX, deltaY, duration);
                    return TouchGesture::SWIPE_LEFT;
                } else {
                    Serial.printf("[TOUCH] Swipe Right (dx=%d, dy=%d, dt=%lums)\n", deltaX, deltaY, duration);
                    return TouchGesture::SWIPE_RIGHT;
                }
            } 
            // Chạm nhẹ (Tap): độ dịch chuyển < 20px và thời gian < 500ms
            else if (absX < 20 && absY < 20 && duration <= 500) {
                Serial.printf("[TOUCH] Screen Tap at (%d, %d), dt=%lums\n", _startX, _startY, duration);
                return TouchGesture::TAP;
            }
        }
    }

    return TouchGesture::NONE;
}
