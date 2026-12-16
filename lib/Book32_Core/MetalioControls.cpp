#include "MetalioControls.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include <Arduino.h>
#include <Preferences.h>
#include "DisplayMgr.h"
#include "MetalioAudio.h"
#include "MetalioBoard.h"
#include "SoundMgr.h"

namespace {
constexpr const char* NVS_NAMESPACE = "metalio-ctl";
constexpr uint32_t AMP_HOLD_MS = 15000;  // keeps the amplifier on between taps
// An amplifier that was off makes no sound at first (the NS4150's start-up
// time: 160 ms in its datasheet). A click sent as it was switched on was lost
// whole: the first tap after a pause was silent, the next ones were not. The
// click waits for the rest of this time since the amplifier came on.
constexpr uint32_t AMP_WAKE_MS = 180;
// Pulse per vibration level (off, light, medium, strong). Medium is the old fixed pulse.
constexpr uint32_t MOTOR_PULSE_MS[MetalioControls::VIBRATE_COUNT] = {0, 18, 35, 70};
constexpr int LIGHT_STEP = 10;
}

MetalioControls& MetalioControls::instance() { static MetalioControls c; return c; }

const char* MetalioControls::vibrationName(int level) {
    static const char* names[] = {"Off", "Light", "Medium", "Strong"};
    return level >= 0 && level < VIBRATE_COUNT ? names[level] : names[0];
}

const char* MetalioControls::keyName(int key) {
    static const char* names[] = {"Round key (below screen)", "Left bar key (below screen)",
                                  "Right bar key (below screen)", "Volume up", "Volume down", "Power key", "BOOT key"};
    return key >= 0 && key < KEY_COUNT ? names[key] : "";
}

const char* MetalioControls::actionName(int action) {
    static const char* names[] = {"Next page", "Previous page", "Select / open", "Back", "Home",
                                  "Light on/off", "Brighter", "Dimmer", "Warmer light", "Cooler light",
                                  "Sleep", "Nothing", "Volume up", "Volume down"};
    return action >= 0 && action < ACTION_COUNT ? names[action] : names[NO_ACTION];
}

bool MetalioControls::valid(const Settings& s) const {
    if (s.brightness < 10 || s.brightness > 100 || s.warmth > 100 || s.volume > 100 || s.touchVolume > 100 ||
        s.vibrate >= VIBRATE_COUNT)
        return false;
    for (uint8_t a : s.keys) if (a >= ACTION_COUNT) return false;
    return true;
}

void MetalioControls::init() {
    if (_mutex) return;  // SoundMgr and InputMgr both start it
    _mutex = xSemaphoreCreateMutex();
    Settings loaded;
    Preferences prefs;
    bool older = false;
    if (prefs.begin(NVS_NAMESPACE, true)) {
        Settings stored;
        const size_t size = prefs.getBytesLength("settings");
        // Before the touch sound had its own volume: the same without the last byte.
        constexpr size_t OLDER_SIZE = offsetof(Settings, touchVolume);
        if (size == sizeof(Settings) && prefs.getBytes("settings", &stored, size) == size && valid(stored)) {
            loaded = stored;
        } else if (size == OLDER_SIZE && prefs.getBytes("settings", &stored, size) == size) {
            stored.touchVolume = stored.volume;
            if (valid(stored)) { loaded = stored; older = true; }
        }
        prefs.end();
    }
    // Once: the volume keys used to turn pages by default; they are volume
    // keys now (unless they were set to something else by hand).
    if (prefs.begin(NVS_NAMESPACE, false)) {
        if (older) prefs.putBytes("settings", &loaded, sizeof(Settings));
        if (!prefs.getBool("volkeys", false)) {
            if (loaded.keys[KEY_VOLUME_UP] == PREV_PAGE && loaded.keys[KEY_VOLUME_DOWN] == NEXT_PAGE) {
                loaded.keys[KEY_VOLUME_UP] = LOUDER;
                loaded.keys[KEY_VOLUME_DOWN] = QUIETER;
                prefs.putBytes("settings", &loaded, sizeof(Settings));
            }
            prefs.putBool("volkeys", true);
        }
        // Once: vibration was on/off (1 = on, the 35 ms pulse); that is medium now.
        if (!prefs.getBool("vibelvl", false)) {
            if (loaded.vibrate == VIBRATE_LIGHT) {
                loaded.vibrate = VIBRATE_MEDIUM;
                prefs.putBytes("settings", &loaded, sizeof(Settings));
            }
            prefs.putBool("vibelvl", true);
        }
        prefs.end();
    }
    _settings = loaded;
    ++_version;
    MetalioAudio::begin();
    apply();
}

MetalioControls::Settings MetalioControls::settings() const {
    if (_mutex) xSemaphoreTake(_mutex, portMAX_DELAY);
    Settings s = _settings;
    if (_mutex) xSemaphoreGive(_mutex);
    return s;
}

bool MetalioControls::save(const Settings& s) {
    if (!_mutex || !valid(s)) return false;
    xSemaphoreTake(_mutex, portMAX_DELAY);
    bool ok = true;
    if (memcmp(&_settings, &s, sizeof(Settings)) != 0) {
        Preferences prefs;
        ok = prefs.begin(NVS_NAMESPACE, false);
        if (ok) { ok = prefs.putBytes("settings", &s, sizeof(Settings)) == sizeof(Settings); prefs.end(); }
        if (ok) { _settings = s; ++_version; }
    }
    xSemaphoreGive(_mutex);
    if (ok) SoundMgr::getInstance().setEnabled(s.touchVolume > 0, false);
    return ok;
}

void MetalioControls::endVibration() {
    // Still "on" if the write fails: tried again on the next call (every 10 ms).
    if (_motorOn && int32_t(millis() - _motorUntil) >= 0 &&
        MetalioBoard::setOutput(MetalioBoard::PIN_MOTOR, false)) {
        _motorOn = false;
    }
}

void MetalioControls::apply() {
    const uint32_t now = millis();
    endVibration();
    if (_ampOn && int32_t(now - _ampUntil) >= 0 && MetalioBoard::setOutput(MetalioBoard::PIN_AMP, false)) {
        _ampOn = false;
    }
    if (_version == _applied) return;
    _applied = _version;
    const Settings s = settings();
    auto& display = DisplayMgr::getInstance().getDisplay();
    display.setWarmth(s.warmth);
    display.setBrightness(s.brightness);
}

void MetalioControls::holdAmplifier() {
    if (MetalioAudio::earbudsConnected()) return;  // sound goes to the earbuds
    const uint32_t now = millis();
    _ampUntil = now + AMP_HOLD_MS;
    if (!_ampOn) {
        _ampOn = MetalioBoard::setOutput(MetalioBoard::PIN_AMP, true);
        _ampOnAt = now;
    }
}

void MetalioControls::fingerDown() {
    if (!_ampOn && settings().touchVolume && MetalioAudio::ready()) holdAmplifier();
}

void MetalioControls::click(uint8_t volume) {
    if (!volume || !MetalioAudio::ready()) return;
    uint32_t wait = 0;
    if (!MetalioAudio::earbudsConnected()) {  // else the earbuds play it
        holdAmplifier();
        const uint32_t awake = millis() - _ampOnAt;
        if (awake < AMP_WAKE_MS) wait = AMP_WAKE_MS - awake;
    }
    MetalioAudio::click(volume, uint16_t(wait));
}

void MetalioControls::buzz(const Settings& s) {
    if (s.vibrate > VIBRATE_OFF && s.vibrate < VIBRATE_COUNT) {
        // The deadline first: the touch task ends the pulse by it.
        _motorUntil = millis() + MOTOR_PULSE_MS[s.vibrate];
        if (!_motorOn) _motorOn = MetalioBoard::setOutput(MetalioBoard::PIN_MOTOR, true);
    }
}

void MetalioControls::feedback() {
    const Settings s = settings();
    click(s.touchVolume);
    buzz(s);
}

void MetalioControls::lightStep(int brightnessDelta, int warmthDelta) {
    Settings s = settings();
    s.brightness = constrain(int(s.brightness) + brightnessDelta, 10, 100);
    s.warmth = constrain(int(s.warmth) + warmthDelta, 0, 100);
    save(s);
    auto& display = DisplayMgr::getInstance().getDisplay();
    if (!display.frontlightOn()) display.setFrontlight(true);
    apply();
}

void MetalioControls::volumeStep(int delta) {
    Settings s = settings();
    // Finer steps at the quiet end: 0, 5, 10, 15, 20, then 30, 40 ...
    const bool fine = delta > 0 ? s.volume < 20 : s.volume <= 20;
    if (fine) delta = delta > 0 ? 5 : -5;
    s.volume = constrain(int(s.volume) + delta, 0, 100);
    save(s);
    Serial.printf("Volume %u%%\n", unsigned(s.volume));
    click(s.volume);  // how loud games and music now are (silent at 0)
    buzz(s);
}

MetalioControls::Action MetalioControls::keyPressed(Key key) {
    if (key < 0 || key >= KEY_COUNT) return NO_ACTION;
    const Action action = Action(settings().keys[key]);
    auto& display = DisplayMgr::getInstance().getDisplay();
    switch (action) {
    case LIGHT:
        display.setFrontlight(!display.frontlightOn());
        Serial.printf("Frontlight: %s (%s)\n", display.frontlightOn() ? "on" : "off", keyName(key));
        return NO_ACTION;
    case BRIGHTER: lightStep(LIGHT_STEP, 0); return NO_ACTION;
    case DIMMER: lightStep(-LIGHT_STEP, 0); return NO_ACTION;
    case WARMER: lightStep(0, LIGHT_STEP); return NO_ACTION;
    case COOLER: lightStep(0, -LIGHT_STEP); return NO_ACTION;
    case LOUDER: volumeStep(10); return NO_ACTION;
    case QUIETER: volumeStep(-10); return NO_ACTION;
    default: return action;
    }
}
#endif
