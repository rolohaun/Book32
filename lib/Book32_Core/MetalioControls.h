#pragma once
#include "Config.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include <stdint.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// Metalio settings for the light, touch feedback and all seven keys: the
// round key and two bars below the screen (touch keys), volume up, volume
// down and power on the side, and BOOT. Saved in NVS ("metalio-ctl").
// save() may run in the web task; apply() and the feedback/light calls run on
// the main loop, which owns the I2C bus and the LEDC outputs.
class MetalioControls {
public:
    enum Key { KEY_ROUND, KEY_LEFT_BAR, KEY_RIGHT_BAR, KEY_VOLUME_UP, KEY_VOLUME_DOWN, KEY_POWER, KEY_BOOT, KEY_COUNT };
    // Vibration strength. The motor is on an expander pin (on or off only), so the
    // strength is the pulse length: a short pulse doesn't let it spin up fully.
    enum Vibration : uint8_t { VIBRATE_OFF, VIBRATE_LIGHT, VIBRATE_MEDIUM, VIBRATE_STRONG, VIBRATE_COUNT };
    static const char* vibrationName(int level);
    enum Action {
        NEXT_PAGE, PREV_PAGE, SELECT, BACK, HOME, LIGHT, BRIGHTER, DIMMER, WARMER, COOLER, SLEEP, NO_ACTION,
        LOUDER, QUIETER,  // after NO_ACTION: saved key settings keep their numbers
        ACTION_COUNT
    };
    struct Settings {
        uint8_t brightness = 60;  // 10..100 %
        uint8_t warmth = 50;      // 0 = cool .. 100 = warm
        uint8_t volume = 60;      // games and music, 0..100 (0 = off); the volume keys
        // Buzz on touch: VIBRATE_OFF .. VIBRATE_STRONG. Was a bool (1 = on), so the
        // stored byte keeps its place; init() moves an old "on" to medium once.
        // New devices start strong (the user's choice, 2026-12-16).
        uint8_t vibrate = VIBRATE_STRONG;
        uint8_t keys[KEY_COUNT] = {HOME, PREV_PAGE, NEXT_PAGE, LOUDER, QUIETER, SLEEP, SELECT};
        // The click on a touch, 0..100 (0 = off): its own volume since
        // 2026-12-16 (it was `volume`). Last, so older saved settings are
        // this struct without it (init() reads those and copies `volume`).
        uint8_t touchVolume = 60;
    };

    static MetalioControls& instance();
    static const char* keyName(int key);
    static const char* actionName(int action);

    void init();
    Settings settings() const;
    bool save(const Settings& settings);
    // Main loop: brings the light up to date with the saved settings, and
    // ends feedback pulses (amplifier, motor).
    void apply();
    // Ends a vibration pulse once due; safe from the touch task.
    void endVibration();
    // Keeps the speaker's amplifier on for a while (game tones).
    void holdAmplifier();
    // Main loop: a finger is on the screen. Wakes the amplifier (when touch
    // sounds are on), so it is ready by the time the tap's click plays.
    void fingerDown();
    // Main loop: a key press. Returns the action, after handling the light
    // actions itself (they return NO_ACTION).
    Action keyPressed(Key key);
    // Main loop: a click on the speaker and/or a buzz, per the settings.
    void feedback();
    // Main loop: a click at `volume` (0..100), to hear a volume just set.
    void click(uint8_t volume);

private:
    bool valid(const Settings& s) const;
    void lightStep(int brightnessDelta, int warmthDelta);
    void volumeStep(int delta);
    void buzz(const Settings& s);
    Settings _settings;
    uint32_t _version = 0, _applied = UINT32_MAX;
    SemaphoreHandle_t _mutex = nullptr;
    bool _ampOn = false;
    volatile bool _motorOn = false;
    uint32_t _ampUntil = 0;
    uint32_t _ampOnAt = 0;  // when the amplifier was last switched on
    volatile uint32_t _motorUntil = 0;
};
#endif
