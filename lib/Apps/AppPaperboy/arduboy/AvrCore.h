#pragma once
// An ATmega32U4 emulator for Arduboy games uploaded as Intel HEX files: the
// AVR instruction set plus the parts of the chip Arduboy games use (timers
// 0, 1, 3 and 4, SPI to the SSD1306 screen, buttons, EEPROM, ADC, PLL and
// the speaker pins). USB and the FX flash chip are not emulated.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define INK_AVR_HZ 16000000U

// Loads a game from the text of a .hex file. NULL on success, else why not.
const char* inkAvrOpen(const uint8_t* hex, size_t bytes);
void inkAvrClose(void);
// Runs the chip for `cycles` (16 per microsecond) with these Arduboy buttons
// held: Arduboy2 bits (A 0x08, B 0x04, Up 0x80, Down 0x10, Left 0x20, Right 0x40).
void inkAvrRun(uint8_t buttons, uint32_t cycles);
// The last whole screen the game drew: 128x64, one byte per pixel, 1 lit.
void inkAvrPixels(uint8_t* out);
uint8_t* inkAvrEeprom(size_t* bytes);  // 1 KB
unsigned inkAvrToneHz(void);           // the speaker's note in the last run, 0 silent
// Share of the last run the chip was awake (not asleep waiting), 0..100.
unsigned inkAvrBusyPercent(void);

#ifdef __cplusplus
}
#endif
