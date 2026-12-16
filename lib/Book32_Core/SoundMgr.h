#pragma once

#include <Arduino.h>

class SoundMgr {
public:
    static SoundMgr& getInstance();

    void init();
    void beep();
    // A tap on a button has made its sound already (InputMgr makes it at
    // once, before the button's flash): until released, beep() does nothing,
    // so the app's own beep for the same tap is not a second one.
    void holdBeeps(bool hold) { _held = hold; }
    // A held note for game sound (0 stops it); repeats of the same note are free.
    void tone(unsigned hz);
    void setEnabled(bool enabled, bool persist = true);
    bool isEnabled() const { return _enabled; }
    bool isSupported() const;

private:
    SoundMgr() = default;
    void save();

    bool _enabled = true;
    bool _initialized = false;
    bool _held = false;
    unsigned _tone = 0;
};
