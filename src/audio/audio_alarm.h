#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <driver/i2s.h>
#include "config.h"

// Cấu hình chân phần cứng Audio trên module ES3C28P
constexpr uint8_t  ES8311_I2C_ADDR      = 0x18;
constexpr int8_t   AUDIO_AMP_PIN        = 1; // GPIO 1: Kéo LOW để bật FM8002E, HIGH để tắt/Mute
constexpr int8_t   I2S_PIN_MCLK         = 4; // GPIO 4: I2S Master Clock
constexpr int8_t   I2S_PIN_BCLK         = 5; // GPIO 5: I2S Bit Clock
constexpr int8_t   I2S_PIN_DOUT         = 6; // GPIO 6: I2S Data Out (đến Codec)
constexpr int8_t   I2S_PIN_LRCK         = 7; // GPIO 7: I2S Left/Right Clock (WS)

class AudioAlarm {
public:
    AudioAlarm();
    bool begin();
    void update(bool isCritical, bool isSilenced);
    void stop();

private:
    bool     _codecFound;
    bool     _i2sInstalled;
    bool     _isPlaying;
    bool     _inStandby;
    uint32_t _lastCycleTime;
    uint8_t  _beepPhase;

    void writeCodecReg(uint8_t reg, uint8_t val);
    uint8_t readCodecReg(uint8_t reg);
    void initES8311();
    void initI2S();
    void enterStandby();
    void wakeFromStandby();
    void outputTone(uint16_t freq, uint16_t durationMs);
    void mute();
};
