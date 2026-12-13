#include "MetalioBoard.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include <Arduino.h>
#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// The shared I2C bus is used from the loop, the touch task (touch, keys, motor
// off) and FastEPD (the TPS65185): one transaction at a time (see MetalioBusLock).
static SemaphoreHandle_t s_expanderLock = nullptr;
// The output latch as last written. Changes go through this copy, never through
// a read of the chip.
static uint16_t s_latch = 0;
static bool s_latchValid = false;
extern "C" void metalio_expander_lock(void) {
    if (s_expanderLock) xSemaphoreTakeRecursive(s_expanderLock, portMAX_DELAY);
}
extern "C" void metalio_expander_unlock(void) {
    if (s_expanderLock) xSemaphoreGiveRecursive(s_expanderLock);
}

namespace MetalioBoard {
namespace {
// TCA9555 registers: input 0/1, output 2/3, polarity 4/5, configuration 6/7 (1 = input).
constexpr uint8_t REG_INPUT = 0, REG_OUTPUT = 2, REG_POLARITY = 4, REG_CONFIG = 6;
// P0.0..P0.2 are the TPS65185 VCOM_CTRL / PWRUP / WAKEUP lines (driven by FastEPD).
constexpr uint16_t OUTPUTS = 0x0007 | (1u << PIN_MOTOR) | (1u << PIN_AMP) | (1u << PIN_SCREEN_POWER) |
                             (1u << PIN_TOUCH_RESET) | (1u << PIN_POWER_PULSE) | (1u << PIN_RADIO_POWER);
constexpr uint16_t KEYS = (1u << PIN_VOLUME_UP) | (1u << PIN_VOLUME_DOWN) | (1u << PIN_POWER_KEY);
bool booted = false;

bool writeWord(uint8_t reg, uint16_t value) {
    MetalioBusLock lock;
    Wire.beginTransmission(EXPANDER);
    Wire.write(reg);
    Wire.write(uint8_t(value));
    Wire.write(uint8_t(value >> 8));
    return Wire.endTransmission() == 0;
}

bool readWord(uint8_t reg, uint16_t& value) {
    MetalioBusLock lock;
    Wire.beginTransmission(EXPANDER);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(EXPANDER, uint8_t(2)) != 2) {
        while (Wire.available()) Wire.read();
        return false;
    }
    value = Wire.read();
    value |= uint16_t(Wire.read()) << 8;
    return true;
}
}  // namespace

bool ready() { return booted; }

bool setOutput(uint8_t pin, bool high) {
    if (pin > 15) return false;
    const uint16_t mask = uint16_t(1) << pin;
    return metalio_expander_set(mask, high ? mask : 0) == 1;
}

bool readInputs(uint16_t& value) { return readWord(REG_INPUT, value); }

uint16_t heldKeys() {
    uint16_t inputs;
    if (!booted || !readInputs(inputs)) return 0;
    return ~inputs & KEYS;
}

bool begin(uint32_t waitMs) {
    if (booted) return true;
    if (!s_expanderLock) s_expanderLock = xSemaphoreCreateRecursiveMutex();
    Wire.begin(TOUCH_SDA, TOUCH_SCL, 400000);
    Wire.setTimeOut(20);
    uint16_t latch = 0, config = 0xFFFF;
    const uint32_t started = millis();
    while (!(readWord(REG_OUTPUT, latch) && readWord(REG_CONFIG, config))) {
        if (millis() - started >= waitMs) {
            Serial.println("Metalio: TCA9555 expander not answering");
            return false;
        }
        delay(50);
    }
    // Set safe levels before switching directions: TPS65185 asleep, motor and
    // amplifier off, touch held in reset, no power-off pulse; rails on.
    latch &= ~OUTPUTS;
    latch |= (1u << PIN_SCREEN_POWER) | (1u << PIN_RADIO_POWER);
    if (!writeWord(REG_OUTPUT, latch) || !writeWord(REG_POLARITY, 0) ||
        !writeWord(REG_CONFIG, (config & ~OUTPUTS) | KEYS)) {
        Serial.println("Metalio: expander setup failed");
        return false;
    }
    s_latch = latch;
    s_latchValid = true;
    delay(10);
    // The radio rail also feeds the TPS65185; give the FT6336U a clean reset.
    if (!setOutput(PIN_TOUCH_RESET, true)) return false;
    delay(300);
    booted = true;
    Serial.println("Metalio: rails on, touch out of reset");
    return true;
}

bool powerOff(uint32_t maxMs) {
    if (!booted) return false;
    setOutput(PIN_AMP, false);
    setOutput(PIN_MOTOR, false);
    // The vendor firmware keeps the rails up and toggles the switch line every
    // 100 ms until the switch chip cuts power; a single pulse is not enough.
    for (uint32_t elapsed = 0; elapsed < maxMs; elapsed += 200) {
        setOutput(PIN_POWER_PULSE, true);
        delay(100);
        setOutput(PIN_POWER_PULSE, false);
        delay(100);
    }
    return false;
}
}  // namespace MetalioBoard
extern "C" int metalio_expander_set(uint16_t mask, uint16_t value) {
    if (!s_latchValid) return -1;
    MetalioBusLock lock;
    s_latch = (s_latch & ~mask) | (value & mask);
    Wire.beginTransmission(MetalioBoard::EXPANDER);
    Wire.write(uint8_t(2));  // output port 0, then port 1
    Wire.write(uint8_t(s_latch));
    Wire.write(uint8_t(s_latch >> 8));
    return Wire.endTransmission() == 0 ? 1 : 0;
}
#endif
