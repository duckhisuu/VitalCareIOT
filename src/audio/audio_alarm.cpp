#include "audio_alarm.h"

AudioAlarm::AudioAlarm()
    : _codecFound(false),
      _i2sInstalled(false),
      _isPlaying(false),
      _inStandby(false),
      _lastCycleTime(0),
      _beepPhase(0) {}

void AudioAlarm::writeCodecReg(uint8_t reg, uint8_t val) {
    Wire.beginTransmission(ES8311_I2C_ADDR);
    Wire.write(reg);
    Wire.write(val);
    Wire.endTransmission();
}

uint8_t AudioAlarm::readCodecReg(uint8_t reg) {
    Wire.beginTransmission(ES8311_I2C_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return 0xFF;
    if (Wire.requestFrom(static_cast<uint8_t>(ES8311_I2C_ADDR), static_cast<uint8_t>(1)) == 1) {
        return Wire.read();
    }
    return 0xFF;
}

void AudioAlarm::initES8311() {
    Serial.println("[AUDIO] Initializing ES8311 Audio Codec via I2C (0x18)...");

    // 1. Reset chip
    writeCodecReg(0x00, 0x80);
    delay(20);
    writeCodecReg(0x00, 0x00);
    delay(10);

    // 2. Cấu hình Clock Manager & Power
    writeCodecReg(0x01, 0x30); // Clock manager bật nguồn
    writeCodecReg(0x02, 0x00); // MCLK divider
    writeCodecReg(0x03, 0x10); // BCLK divider
    writeCodecReg(0x04, 0x10); // LRCK divider
    writeCodecReg(0x05, 0x00);
    writeCodecReg(0x06, 0x00);
    writeCodecReg(0x07, 0x00);
    writeCodecReg(0x08, 0xFF); // Power up analog circuitry & DAC
    writeCodecReg(0x09, 0x0C);
    writeCodecReg(0x0A, 0x00);

    // 3. Cấu hình giao tiếp I2S (Standard Philips, 16-bit)
    writeCodecReg(0x0B, 0x00); // 16-bit I2S format
    writeCodecReg(0x0C, 0x00);

    // 4. Mở âm lượng DAC & Bỏ Mute
    writeCodecReg(0x12, 0x00); // DAC unmute
    writeCodecReg(0x13, 0x10); // DAC soft ramp
    writeCodecReg(0x14, 0x1A); // Analog gain
    writeCodecReg(0x32, 0xD0); // Digital volume (~85%)

    Serial.println("[OK] ES8311 Codec configured successfully!");
}

void AudioAlarm::initI2S() {
    if (_i2sInstalled) return;

    i2s_config_t i2s_config = {
        .mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX),
        .sample_rate = 16000,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 4,
        .dma_buf_len = 128,
        .use_apll = false,
        .tx_desc_auto_clear = true,
        .fixed_mclk = 0
    };

    i2s_pin_config_t pin_config = {
        .mck_io_num = I2S_PIN_MCLK,
        .bck_io_num = I2S_PIN_BCLK,
        .ws_io_num = I2S_PIN_LRCK,
        .data_out_num = I2S_PIN_DOUT,
        .data_in_num = I2S_PIN_NO_CHANGE
    };

    esp_err_t err = i2s_driver_install(I2S_NUM_0, &i2s_config, 0, NULL);
    if (err == ESP_OK) {
        i2s_set_pin(I2S_NUM_0, &pin_config);
        i2s_zero_dma_buffer(I2S_NUM_0);
        _i2sInstalled = true;
        Serial.println("[OK] I2S Driver installed for ES3C28P Speaker Port (MCLK:4, BCLK:5, DOUT:6, LRCK:7).");
    } else {
        Serial.printf("[ERR] I2S Driver install failed: %d\n", err);
    }
}

bool AudioAlarm::begin() {
    // 1. Thiết lập chân kích hoạt mạch khuếch đại công suất FM8002E (GPIO 1)
    // Board ES3C28P: LOW = Bật khuếch đại ra loa, HIGH = Mute/Shutdown tiết kiệm pin
    pinMode(AUDIO_AMP_PIN, OUTPUT);
    digitalWrite(AUDIO_AMP_PIN, HIGH); // Mặc định tắt còi để êm dịu lúc khởi động

    // 2. Kiểm tra xem chip giải mã ES8311 có phản hồi trên bus I2C không
    Wire.beginTransmission(ES8311_I2C_ADDR);
    if (Wire.endTransmission() == 0) {
        _codecFound = true;
        initES8311();
        initI2S();
        enterStandby(); // Đưa ngay ES8311 + I2S vào chế độ chờ tiết kiệm ~9mA khi chưa báo động
        Serial.println("[AUDIO] ES3C28P Hardware Speaker Port Ready (Low-Power Standby armed).");
    } else {
        _codecFound = false;
        Serial.println("[AUDIO] ES8311 codec not responding. Armed PWM Buzzer fallback on GPIO 4.");
        ledcSetup(0, 1000, 8);
        ledcAttachPin(I2S_PIN_MCLK, 0); // GPIO 4 PWM Buzzer
    }

    return true;
}

void AudioAlarm::enterStandby() {
    digitalWrite(AUDIO_AMP_PIN, HIGH); // Shutdown FM8002E (< 1uA)
    if (_codecFound && !_inStandby) {
        writeCodecReg(0x12, 0x02); // DAC Mute
        writeCodecReg(0x08, 0x00); // Hạ nguồn mạch Analog & DAC của ES8311
        writeCodecReg(0x01, 0x00); // Tắt xung nhịp nội ES8311
        if (_i2sInstalled) {
            i2s_zero_dma_buffer(I2S_NUM_0);
            i2s_stop(I2S_NUM_0);   // Ngắt xung MCLK/BCLK DMA tiết kiệm điện
        }
        _inStandby = true;
    }
}

void AudioAlarm::wakeFromStandby() {
    if (_codecFound && _inStandby) {
        if (_i2sInstalled) {
            i2s_start(I2S_NUM_0);
        }
        writeCodecReg(0x01, 0x30); // Bật lại Clock Manager
        writeCodecReg(0x08, 0xFF); // Cấp nguồn lại Analog & DAC
        writeCodecReg(0x12, 0x00); // Bỏ Mute DAC
        _inStandby = false;
    }
}

void AudioAlarm::outputTone(uint16_t freq, uint16_t durationMs) {
    if (freq == 0) {
        mute();
        return;
    }

    wakeFromStandby();

    // Bật mạch công suất FM8002E (Active LOW)
    digitalWrite(AUDIO_AMP_PIN, LOW);

    if (_codecFound && _i2sInstalled) {
        // Tạo sóng vuông / sin PCM 16-bit phát qua I2S đến loa cổng speaker port
        const int sampleRate = 16000;
        const int samplesPerCycle = sampleRate / freq;
        const int totalSamples = (sampleRate * durationMs) / 1000;

        int16_t buffer[256];
        int sampleIdx = 0;
        int remaining = totalSamples;

        while (remaining > 0) {
            int chunk = (remaining > 128) ? 128 : remaining;
            for (int i = 0; i < chunk; i++) {
                int phase = (sampleIdx % samplesPerCycle);
                int16_t val = (phase < samplesPerCycle / 2) ? 10000 : -10000;
                buffer[i * 2]     = val; // Kênh Trái
                buffer[i * 2 + 1] = val; // Kênh Phải
                sampleIdx++;
            }
            size_t bytesWritten = 0;
            i2s_write(I2S_NUM_0, buffer, chunk * 2 * sizeof(int16_t), &bytesWritten, portMAX_DELAY);
            remaining -= chunk;
        }
    } else {
        // Dự phòng PWM trên GPIO 4 cho còi Wokwi / Buzzer rời
        ledcWriteTone(0, freq);
        delay(durationMs);
        ledcWriteTone(0, 0);
    }
}

void AudioAlarm::mute() {
    digitalWrite(AUDIO_AMP_PIN, HIGH); // Tắt mạch công suất FM8002E

    if (_i2sInstalled) {
        i2s_zero_dma_buffer(I2S_NUM_0);
    } else {
        ledcWriteTone(0, 0);
    }
}

void AudioAlarm::stop() {
    _isPlaying = false;
    _beepPhase = 0;
    mute();
    enterStandby();
}

void AudioAlarm::update(bool isCritical, bool isSilenced) {
    // Nếu không ở trong tình trạng cấp cứu hoặc người dùng đã chạm nút tắt còi
    if (!isCritical || isSilenced) {
        if (_isPlaying) {
            stop();
        }
        return;
    }

    _isPlaying = true;
    unsigned long now = millis();

    // Chuỗi âm báo SOS chuẩn cấp cứu y tế IEC 60601-1-8 (Medical High-Priority Alarm)
    // Nhịp 3 tiếng bíp liên tiếp (960Hz) -> Nghỉ ngắn -> 2 tiếng bíp (770Hz) -> Lặp lại
    if (now - _lastCycleTime >= 120) {
        _lastCycleTime = now;
        _beepPhase = (_beepPhase + 1) % 10;

        switch (_beepPhase) {
            case 0:
            case 2:
            case 4:
                outputTone(960, 90); // 3 tiếng bíp cao tần 960Hz
                break;
            case 6:
            case 8:
                outputTone(770, 90); // 2 tiếng bíp trầm 770Hz
                break;
            default:
                mute(); // Khoảng ngắt giữa các tiếng bíp
                break;
        }
    }
}
