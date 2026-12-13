#pragma once
#include "Config.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include <stdint.h>

// Pockeink / Metalio E-INK4 Plus board control. A TCA9555 at 0x20 on the shared
// I2C bus (SDA0/SCL1) switches the rails, resets the touch controller, reads the
// side keys and pulses the power-switch chip. Expander pins 8..15 are P1.0..P1.7.
// FastEPD's BB_PANEL_METALIO_PLUS drives the TPS65185 lines on P0.0..P0.2 through
// metalio_expander_set() below, so every change to the output latch goes through
// one cached copy here and never depends on reading the latch back.
//
// The bus is used from the loop and from the touch task. Wire keeps one receive
// buffer: a read from the other task between requestFrom() and read() replaces
// the bytes (read() then returns another chip's data, or 0xFF). Every read on
// this bus therefore holds MetalioBusLock for the whole transaction. A stray
// 0xFF written back to the latch is what once left the motor and amplifier on.
namespace MetalioBoard {
constexpr uint8_t EXPANDER = 0x20;
constexpr uint8_t PIN_MOTOR = 3;          // P0.3, vibration motor
constexpr uint8_t PIN_AMP = 4;            // P0.4, speaker amplifier
constexpr uint8_t PIN_SCREEN_POWER = 5;   // P0.5, panel (and camera) rail
constexpr uint8_t PIN_VOLUME_UP = 8;      // P1.0, active low
constexpr uint8_t PIN_VOLUME_DOWN = 9;    // P1.1, active low
constexpr uint8_t PIN_TOUCH_RESET = 10;   // P1.2, high = running (shared with 4G)
constexpr uint8_t PIN_POWER_PULSE = 11;   // P1.3, power-switch chip, idle low
constexpr uint8_t PIN_RADIO_POWER = 12;   // P1.4, 4G/BT audio rail; also feeds the TPS65185
constexpr uint8_t PIN_POWER_KEY = 15;     // P1.7, active low
constexpr int EXPANDER_INT_GPIO = 2;      // open drain, low on any input change

// Powers the screen/SD and radio rails and resets the touch controller. Retries
// the bus for up to waitMs (it can take ~2 s after power-up). Idempotent.
bool begin(uint32_t waitMs = 2000);
bool ready();
bool setOutput(uint8_t pin, bool high);
// Both input ports, bit n = expander pin n (keys read 0 when pressed).
bool readInputs(uint16_t& value);
// Keys as a bitmask of PIN_VOLUME_UP / PIN_VOLUME_DOWN / PIN_POWER_KEY bits,
// set while held. Failed reads report nothing held.
uint16_t heldKeys();
// Cuts the board's power: toggles the power-switch line until the switch chip
// turns the board off (the power key then cold-boots it). Returns only when
// power stayed on for maxMs, e.g. if the switch did not respond.
bool powerOff(uint32_t maxMs = 5000);
}

extern "C" void metalio_expander_lock(void);
extern "C" void metalio_expander_unlock(void);
// Sets the output latch bits in mask to value. 1 = written, 0 = the write failed
// (the cached latch keeps the new value, so the next write repairs it), -1 = the
// board is not set up yet.
extern "C" int metalio_expander_set(uint16_t mask, uint16_t value);

struct MetalioBusLock {
    MetalioBusLock() { metalio_expander_lock(); }
    ~MetalioBusLock() { metalio_expander_unlock(); }
    MetalioBusLock(const MetalioBusLock&) = delete;
    MetalioBusLock& operator=(const MetalioBusLock&) = delete;
};
#else
// Other boards: nothing to hold.
struct MetalioBusLock {
    MetalioBusLock() {}
};
#endif
