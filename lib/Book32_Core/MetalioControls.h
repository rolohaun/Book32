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
    enum Action {
        NEXT_PAGE, PREV_PAGE, SELECT, BACK, HOME, LIGHT, BRIGHTER, DIMMER, WARMER, COOLER, SLEEP, NO_ACTION,
        LOUDER, QUIETER,  // after NO_ACTION: saved key settings keep their numbers
        ACTION_COUNT
    };
    struct Settings {
        uint8_t brightness = 60;  // 10..100 %
        uint8_t warmth = 50;      // 0 = cool .. 100 = warm
        uint8_t volume = 60;      // all sound (touch, games), 0..100 (0 = off)
        bool vibrate = false;     // short buzz on touch
        uint8_t keys[KEY_COUNT] = {HOME, PREV_PAGE, NEXT_PAGE, LOUDER, QUIETER, SLEEP, SELECT};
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
    // Main loop: a key press. Returns the action, after handling the light
    // actions itself (they return NO_ACTION).
    Action keyPressed(Key key);
    // Main loop: a click on the speaker and/or a buzz, per the settings.
    void feedback();

private:
    bool valid(const Settings& s) const;
    void lightStep(int brightnessDelta, int warmthDelta);
    void volumeStep(int delta);
    Settings _settings;
    uint32_t _version = 0, _applied = UINT32_MAX;
    SemaphoreHandle_t _mutex = nullptr;
    bool _ampOn = false;
    volatile bool _motorOn = false;
    uint32_t _ampUntil = 0;
    volatile uint32_t _motorUntil = 0;
};
#endif
