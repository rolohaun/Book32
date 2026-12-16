#pragma once
#include "Config.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include <stdint.h>
#include <Arduino.h>

// The Metalio's speaker: an NS4150 amplifier (expander P0.4) fed by the
// Bluetooth audio chip, which takes the ESP32's I2S as its input. As in the
// vendor firmware, the chip is put in I2S mode over UART1 (AT+RX=2, then
// AT+MODE=1, answered "SET MODE 1") and then clocks I2S itself: the ESP32 is
// the slave, 16 kHz stereo, 32-bit slots. The chip's rail (P1.4) is already
// on: MetalioBoard::begin() powers it for the panel PMIC.
namespace MetalioAudio {
// Starts the background setup (UART commands, then I2S). Returns at once.
void begin();
bool ready();
// A short soft click for a touch; volume 0..100. Needs the amplifier on
// (MetalioControls does that from the main loop). Returns at once: the sound
// task plays it, after delayMs (the time an amplifier just switched on needs
// before it makes a sound; 0 when it was already on). Skipped while a tone or
// a stream plays.
void click(uint8_t volume, uint16_t delayMs = 0);
// A continuous square-wave tone for games (0 stops it); volume 0..100.
void tone(unsigned hz, uint8_t volume);

// Streamed sound for emulators: mono 16-bit samples at `rate` Hz, resampled
// to the 16 kHz output and played after about 50 ms of buffering, at
// `volume` (same curve as tone()), mixed with any tone. Never
// blocks: samples that do not fit are dropped, and a gap plays as silence.
// Call from one task only (the emulator's). The stream stops by itself when
// no samples arrive for 250 ms. The caller keeps the amplifier on
// (MetalioControls::holdAmplifier, from the main loop) while streaming().
// exactRate: play at `rate` as given, without following the buffer fill (for
// a producer that paces itself by streamStats(), such as the music player).
void stream(const int16_t* mono, size_t frames, unsigned rate, uint8_t volume, bool exactRate = false);
void streamStop();            // silence at once; buffered samples are dropped
bool streaming();
// The output rate: 16000, the chip's clock, on the speaker and to earbuds.
uint32_t outputRate();
// Since the last call: chunks that ran dry, samples dropped (buffer full),
// and the samples buffered now.
void streamStats(uint32_t& underruns, uint32_t& dropped, uint32_t& buffered);

// Bluetooth earbuds or speaker, through the same chip's transmit mode (mode 2).
// While they are connected all sound goes to them; otherwise to the speaker
// (mode 1). Remembered earbuds are tried at start-up. All of these return at
// once; the chip's task does the work.
bool earbudsConnected();
bool hasEarbuds();            // remembered earbuds
String earbudsName();         // remembered earbuds' name (or address)
void scanEarbuds();           // lists devices for about 10 s
bool scanning();
uint32_t devicesRevision();   // changes when the list does
size_t deviceCount();
bool device(size_t index, String& address, String& name);
void connectEarbuds(const String& address, const String& name);
void reconnectEarbuds();      // the remembered ones
void forgetEarbuds();         // and back to the speaker
String bluetoothStatus();     // a short line for the settings page

// The chip did not answer at start-up (it can hang, and an ESP32 restart does
// not reset it): the main loop then calls powerCycleChip(), which cuts the
// chip's power for 3 s (the motor buzzes) and restarts. Once per failure.
bool powerCycleWanted();
void powerCycleChip();  // also serial "chip reset"

// Testing, from the serial console.
void releasePins();  // before the chip's power is cut
void rawCommand(const String& text);  // one AT line to the chip (serial "chip ...")
void testSpeaker();  // the speaker, earbuds still remembered (serial "earbuds off")
void printDiagnostics();  // serial "audio"
}
#endif
