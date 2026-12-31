#pragma once

#if defined(BOARD_SEEED_STICKY)

#include <Arduino.h>
#include <vector>

// What the Sticky's display controller says about itself, read once at start.
// Stickys come with an SSD1677 or (from about November 2026) an SSD2677, and
// panels with the same controller can carry different factory waveforms and
// VCOM: this tells them apart in a report.
struct StickyPanelInfo {
    enum Controller : uint8_t { UNKNOWN, SSD1677, SSD2677 };
    Controller controller = UNKNOWN;
    bool busyHigh = false;         // BUSY after reset: low = SSD1677, high = SSD2677
    uint8_t revision = 0xFF;       // SSD2677 register 0x70 (0x07)
    bool optionsRead = false;      // the rest: SSD1677 only
    static constexpr size_t OPTION_BYTES = 11;
    uint8_t options[OPTION_BYTES] = {};  // 0x2D: VCOM OTP selection, VCOM, 5 mode bytes, 4 waveform version bytes
    bool userIdRead = false;
    uint8_t userId[10] = {};       // 0x2E, written by the panel's maker
    bool temperatureRead = false;
    int16_t temperature = 0;       // 0x1B, sixteenths of a degree C

    // Reads the controller over bit-banged pins. Call with the panel powered
    // and before the SPI peripheral owns the bus. Leaves the panel's picture
    // alone; the controller needs its normal init afterwards.
    void read();
    // Reads register 0x2D (VCOM is byte 1) and leaves the pins as GPIO.
    static bool readOptions(uint8_t* out);
    const char* name() const;
    // For the Display page and the serial log, at most 36 characters each.
    std::vector<String> lines() const;
};

#endif
