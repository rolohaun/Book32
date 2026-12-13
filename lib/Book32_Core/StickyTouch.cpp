#include "Config.h"
#include "StickyTouch.h"

#if BOOK32_HAS_TOUCH

#include "Config.h"
#include <Wire.h>

#if defined(BOARD_METALIO_EINK4_PLUS)
#include "MetalioBoard.h"
// Metalio E-INK4 Plus: FT6336U at 0x38 on the shared bus, polled (it sends the
// same 0x02 point frame as the CST816S). Its reset is on the expander and is
// released by MetalioBoard::begin(). The digitizer is portrait (684 x 1216 raw)
// on the landscape panel; the HOME / PREV / NEXT bezel keys report as contacts
// below the glass, around raw y = 1600.
namespace {
constexpr uint8_t FT6336_ADDRESS = 0x38;
constexpr uint16_t RAW_W = PANEL_HEIGHT, RAW_H = PANEL_WIDTH;  // 684 x 1216
constexpr uint16_t BEZEL_GUARD = 100;  // native rows above the keys
uint8_t bezelKeyAt(uint16_t rawX) { return rawX < 150 ? 1 : rawX < 250 ? 2 : 3; }  // home, prev, next
}

void StickyTouch::resetWithInterruptLevel(uint8_t) {}

bool StickyTouch::probe() {
    Wire.beginTransmission(FT6336_ADDRESS);
    if (Wire.endTransmission() != 0) return false;
    _address = FT6336_ADDRESS;
    return true;
}

bool StickyTouch::begin() {
    _address = 0;
    _homeKeyDown = false;
    _bezelKey = 0;
    _bezelPending = 0;
    pinMode(TOUCH_INT, INPUT_PULLUP);
    // The FT6336U may not answer until it has finished starting; retry briefly.
    for (int attempt = 0; attempt < 5 && !probe(); ++attempt) delay(20);
    if (_address) writeRegister(0xA4, 0);  // polling mode, as the vendor firmware
    if (_address) Serial.println("Metalio touch: FT6336U ready at 0x38");
    else Serial.println("Metalio touch: FT6336U not found");
    if (_address) {
        // Diagnostics: the configuration registers (0x80-0x8F, 0xA0-0xAF).
        uint8_t cfg[16];
        for (uint8_t base : {0x80, 0xA0}) {
            if (!readRegister(base, cfg, 16)) continue;
            Serial.printf("Metalio touch regs %02X:", base);
            for (uint8_t v : cfg) Serial.printf(" %02X", v);
            Serial.println();
        }
    }
    return _address != 0;
}

void StickyTouch::stop() {
    if (_address) writeRegister(0xA5, 0x03);  // hibernate; the board powers off next
    _address = 0;
}

bool StickyTouch::readRegister(uint16_t reg, uint8_t* data, uint8_t length) {
    if (!_address) return false;
    MetalioBusLock lock;  // the loop uses this bus too: see MetalioBoard.h
    Wire.beginTransmission(_address);
    Wire.write(static_cast<uint8_t>(reg));
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(_address, length, static_cast<uint8_t>(true)) != length) {
        while (Wire.available()) Wire.read();
        return false;
    }
    for (uint8_t i = 0; i < length; ++i) data[i] = Wire.read();
    return true;
}

bool StickyTouch::writeRegister(uint16_t reg, uint8_t value) {
    if (!_address) return false;
    MetalioBusLock lock;  // the loop uses this bus too: see MetalioBoard.h
    Wire.beginTransmission(_address);
    Wire.write(static_cast<uint8_t>(reg));
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

uint8_t StickyTouch::takeBezelPress() {
    const uint8_t key = _bezelPending;
    _bezelPending = 0;
    return key;
}

bool StickyTouch::readPoints(uint16_t* x, uint16_t* y, uint8_t& count, bool& homePressed) {
    homePressed = false;
    count = 0;
    // TD_STATUS, then two 6-byte points: XH (event in 7:6), XL, YH (id in 7:4), YL, weight, area.
    uint8_t frame[13];
    if (!readRegister(0x02, frame, sizeof(frame))) return false;
    const uint8_t reported = frame[0] & 0x0F;
    if (reported > 2) return false;  // not a valid frame
    // Diagnostics: registers 0x00-0x0E whenever the count or gesture changes.
    static uint8_t lastReported = 0xFF, lastGesture = 0xFF;
    uint8_t head[2] = {};
    readRegister(0x00, head, 2);  // device mode, gesture id
    if (reported != lastReported || head[1] != lastGesture) {
        Serial.printf("Touch chip: mode %02X gesture %02X | %02X | P1 %02X %02X %02X %02X %02X %02X | P2 %02X %02X %02X %02X %02X %02X\n",
                      head[0], head[1], frame[0], frame[1], frame[2], frame[3], frame[4], frame[5], frame[6],
                      frame[7], frame[8], frame[9], frame[10], frame[11], frame[12]);
        lastReported = reported;
        lastGesture = head[1];
    }
    uint8_t key = 0;
    for (uint8_t i = 0; i < reported; ++i) {
        const uint8_t* p = frame + 1 + i * 6;
        if ((p[0] >> 6) == 1) continue;  // lift-up event
        const uint16_t rawX = ((p[0] & 0x0F) << 8) | p[1];
        const uint16_t rawY = ((p[2] & 0x0F) << 8) | p[3];
        if (rawY >= RAW_H) {  // below the glass: a bezel key
            if (!key) key = bezelKeyAt(rawX);
            continue;
        }
        if (rawX >= RAW_W) continue;
        x[count] = rawY;
        y[count] = RAW_W - 1 - rawX;
        ++count;
    }
    // Keys act once per press, and a key press is never also a screen tap.
    if (key && key != _bezelKey) {
        if (key == 1) homePressed = true;
        else _bezelPending = key;
    }
    if (key != _bezelKey) Serial.printf("Touch: bezel key %u %s\n", key ? key : _bezelKey, key ? "held" : "released");
    _bezelKey = key;
    _homeKeyDown = key == 1;
    if (key) {
        // A thumb resting on the keys below the glass must not deaden the
        // whole screen: drop only touches near the bottom edge, which may be
        // the same finger sliding off the keys.
        uint8_t kept = 0;
        for (uint8_t i = 0; i < count; ++i)
            if (x[i] < RAW_H - BEZEL_GUARD) { x[kept] = x[i]; y[kept] = y[i]; ++kept; }
        count = kept;
    }
    return true;
}

bool StickyTouch::readFrame(bool& touching, uint16_t& nativeX, uint16_t& nativeY) {
    uint16_t xs[2], ys[2];
    uint8_t count = 0;
    bool home = false;
    if (!readPoints(xs, ys, count, home)) return false;
    touching = count > 0;
    if (touching) { nativeX = xs[0]; nativeY = ys[0]; }
    return true;
}
#else

void StickyTouch::resetWithInterruptLevel(uint8_t level) {
    pinMode(TOUCH_INT, OUTPUT);
    pinMode(TOUCH_RST, OUTPUT);
    digitalWrite(TOUCH_RST, LOW);
    digitalWrite(TOUCH_INT, level);
    delay(10);
    digitalWrite(TOUCH_RST, HIGH);
    delay(10);
    digitalWrite(TOUCH_INT, level);
    delay(50);
    pinMode(TOUCH_INT, INPUT);
    delay(50);
}

bool StickyTouch::probe() {
    const uint8_t candidates[] = {0x5D, 0x14};
    for (uint8_t address : candidates) {
        Wire.beginTransmission(address);
        if (Wire.endTransmission() == 0) {
            _address = address;
            return true;
        }
    }
    return false;
}

bool StickyTouch::begin() {
#if defined(BOARD_SEEED_STICKY)
    pinMode(TOUCH_ENABLE, OUTPUT);
    digitalWrite(TOUCH_ENABLE, HIGH);
    delay(50);

    Wire.begin(TOUCH_SDA, TOUCH_SCL, 400000);
    Wire.setTimeOut(10);
#endif

    _address = 0;
#if defined(BOARD_LILYGO_T5S3_PRO)
    _homeKeyDown = false;
#endif
    resetWithInterruptLevel(LOW);
    if (!probe()) {
        resetWithInterruptLevel(HIGH);
        probe();
    }
    if (_address) Serial.printf("Sticky touch: GT911 ready at 0x%02X\n", _address);
    else Serial.println("Sticky touch: GT911 not found");
    return _address != 0;
}

void StickyTouch::stop() {
    // Stop all I2C traffic before the touch rail is removed. Holding reset low
    // also prevents the unpowered GT911 from being back-fed through a signal.
#if defined(BOARD_LILYGO_T5S3_PRO)
    // The LILYGO cannot cut the touch rail: put the GT911 to sleep first (INT
    // low, then command 5), as LILYGO's own firmware does before deep sleep.
    pinMode(TOUCH_INT, OUTPUT);
    digitalWrite(TOUCH_INT, LOW);
    writeRegister(0x8040, 0x05);
    delay(5);
#endif
    _address = 0;
#if defined(BOARD_SEEED_STICKY)
    Wire.end();
#endif
    pinMode(TOUCH_RST, OUTPUT);
    digitalWrite(TOUCH_RST, LOW);
}

bool StickyTouch::readRegister(uint16_t reg, uint8_t* data, uint8_t length) {
    if (!_address) return false;
    Wire.beginTransmission(_address);
    Wire.write(static_cast<uint8_t>(reg >> 8));
    Wire.write(static_cast<uint8_t>(reg & 0xFF));
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(_address, length, static_cast<uint8_t>(true)) != length) {
        while (Wire.available()) Wire.read();
        return false;
    }
    for (uint8_t i = 0; i < length; ++i) data[i] = Wire.read();
    return true;
}

bool StickyTouch::writeRegister(uint16_t reg, uint8_t value) {
    if (!_address) return false;
    Wire.beginTransmission(_address);
    Wire.write(static_cast<uint8_t>(reg >> 8));
    Wire.write(static_cast<uint8_t>(reg & 0xFF));
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

bool StickyTouch::readFrame(bool& touching, uint16_t& nativeX, uint16_t& nativeY) {
    if (!_address) return false;
    uint8_t status = 0;
    if (!readRegister(0x814E, &status, 1) || !(status & 0x80)) return false;

    bool valid = true;
    uint8_t count = status & 0x0F;
    if (count > 0) {
        uint8_t point[8] = {};
        if (readRegister(0x8150, point, sizeof(point))) {
            uint16_t rawX = static_cast<uint16_t>(point[0]) |
                            (static_cast<uint16_t>(point[1]) << 8);
            uint16_t rawY = static_cast<uint16_t>(point[2]) |
                            (static_cast<uint16_t>(point[3]) << 8);
            // The Sticky digitizer is mounted portrait relative to the panel:
            // swap axes, then flip both native panel axes.
#if defined(BOARD_LILYGO_T5S3_PRO)
            // H752-01 GT911 reports portrait 540x960, not panel 960x540.
            nativeX = constrain(rawY, 0, PANEL_WIDTH - 1);
            nativeY = PANEL_HEIGHT - 1 - constrain(rawX, 0, PANEL_HEIGHT - 1);
#else
            nativeX = static_cast<uint16_t>(799 - constrain(rawY, 0, 799));
            nativeY = static_cast<uint16_t>(479 - constrain(rawX, 0, 479));
#endif
            touching = true;
        } else {
            valid = false;
        }
    } else {
        touching = false;
    }

    writeRegister(0x814E, 0);
    return valid;
}

#if BOOK32_HAS_MULTITOUCH
bool StickyTouch::readPoints(uint16_t* x, uint16_t* y, uint8_t& count, bool& homePressed) {
    homePressed = false;
    uint8_t status = 0;
    if (!readRegister(0x814E, &status, 1) || !(status & 0x80)) return false;
    count = status & 15;
    uint8_t data[40] = {};
    bool valid = count <= 5 && (!count || readRegister(0x814F, data, count * 8));
    const bool acknowledged = writeRegister(0x814E, 0);
    if (!valid || !acknowledged) return false;
#if defined(BOARD_LILYGO_T5S3_PRO)
    // The front-bottom capacitive button is GT911's HaveKey bit, not the
    // separate PCA9535 S3 switch. Consume it before discarding the status.
    // Only fresh, fully read/acknowledged packets change the latch: an idle
    // register read or I2C failure must not re-arm a held key.
    const bool homeDown = (status & 0x10) != 0;
    homePressed = homeDown && !_homeKeyDown;
    _homeKeyDown = homeDown;
    if (homeDown) {
        count = 0; // Never turn the bezel button into an on-screen app tap.
        return true;
    }
#endif
    for (uint8_t i = 0; i < count; ++i) {
        uint16_t rawX = data[i * 8 + 1] | (data[i * 8 + 2] << 8);
        uint16_t rawY = data[i * 8 + 3] | (data[i * 8 + 4] << 8);
        // Convert portrait digitizer coordinates into the native canvas;
        // DisplayMgr then applies the user's selected portrait rotation.
        if (rawX >= PANEL_HEIGHT || rawY >= PANEL_WIDTH) {
            x[i] = PANEL_WIDTH; y[i] = PANEL_HEIGHT; // rejected by DisplayMgr
        } else {
#if defined(BOARD_LILYGO_T5S3_PRO)
            x[i] = rawY; y[i] = PANEL_HEIGHT - 1 - rawX;
#else
            // Same axis swap and flip as readFrame().
            x[i] = PANEL_WIDTH - 1 - rawY; y[i] = PANEL_HEIGHT - 1 - rawX;
#endif
        }
    }
    return true;
}
#endif
#endif  // BOARD_METALIO_EINK4_PLUS

#endif
