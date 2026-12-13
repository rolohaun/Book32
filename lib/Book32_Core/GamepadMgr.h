#pragma once

#include <Arduino.h>
#include <atomic>
#include <functional>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "HidGamepad.h"

// Bluetooth LE gamepads (HID over GATT) on every InkDeck board. A pad must
// offer a BLE mode: Classic-only pads (many in "Xbox Wireless Controller",
// "Switch" or older Android modes) cannot connect. The Metalio's ESP32-S31 has
// Bluetooth Classic hardware, but its dual-mode stack and Wi-Fi do not fit in
// internal RAM together, so InkDeck stays LE-only there too.
//
// The radio starts only when a pad is saved or a scan is requested. A saved
// pad reconnects automatically in the background. Menus get Next / Previous /
// Select / Back from the pad; Inkade reads the raw buttons for games.
class GamepadMgr {
public:
    struct Found { String name, address; uint8_t addressType; int rssi; bool gamepad; };
    enum State : uint8_t { OFF, IDLE, SCANNING, CONNECTING, CONNECTED };

    static GamepadMgr& getInstance();

    // Starts the background task (and the radio when a pad is saved).
    void begin();
    // Stops the radio before deep sleep.
    void shutdown();
    // WiFi.mode() for every Wi-Fi start after boot. On the Metalio, internal
    // RAM fits Wi-Fi and Bluetooth only when Wi-Fi starts first (as at boot):
    // when Wi-Fi is off and Bluetooth on, it stops Bluetooth, starts Wi-Fi,
    // then starts Bluetooth again (a saved pad reconnects in a few seconds).
    static bool wifiMode(uint8_t mode);
    // Turns Wi-Fi off for a book or game. On the Metalio it only disconnects
    // and keeps the driver loaded ("parked"): starting it again later can fail
    // for lack of internal RAM once Bluetooth runs, and pausing Bluetooth to
    // make room drops the gamepad. Elsewhere it powers Wi-Fi fully down.
    static void wifiOff();
    // Wi-Fi is parked: counts as off (the wake code restarts it as from off).
    static bool wifiParked();

    void scan(uint32_t seconds = 8);
    std::vector<Found> found();
    // Saves the pad and connects to it (now and after every restart).
    void pair(const String& address, uint8_t addressType, const String& name);
    void forget();
    // Try the saved pad now and quickly again (a game is about to start).
    void reconnectSoon();

    State state() const { return _state.load(); }
    const char* stateName() const;
    String savedName();
    String savedAddress();
    bool hasSaved() { return savedAddress().length() > 0; }
    uint8_t battery() const { return _battery.load(); }

    // Decoded buttons (HidGamepad::PAD_*), 0 when disconnected.
    uint16_t buttons() const { return _state == CONNECTED ? _buttons.load() : 0; }
    // Buttons from everything but keyboard keys (games map keys separately).
    uint16_t padButtons() const { return _state == CONNECTED ? _padOnly.load() : 0; }
    // Keyboard keys held now (none when disconnected or not a keyboard).
    HidGamepad::Keys keys();
    // The connected device has keyboard keys (Controls then maps keys).
    bool isKeyboard() const { return _state == CONNECTED && _keyboard.load(); }
    // Raw HID button bits of the last report (for diagnostics and mapping).
    uint32_t rawButtons() const { return _raw.load(); }
    unsigned long lastInputAt() const { return _lastInputAt.load(); }
    // Bluetooth is running: Wi-Fi must then keep modem sleep.
    bool radioOn() const { return _radioOn; }

    // Games read raw buttons; menus get key actions (with auto-repeat).
    void setRawMode(bool raw) { _rawMode = raw; }
    bool rawMode() const { return _rawMode; }
    // Called from the main loop: emits menu actions for new presses.
    // `action` receives 1 next, 2 previous, 3 select, 4 back, 5 home.
    void pollActions(const std::function<void(int)>& action);

    // Serial commands ("bt scan", "bt pair <address> <type>", "bt forget",
    // "bt status"). Returns true when the line was a bt command.
    bool serialCommand(const char* line);

    // Called by the BLE callbacks.
    void onReport(uint8_t reportId, const uint8_t* data, size_t length);
    // A notification from the input report characteristic `handle`.
    void onNotify(uint16_t handle, const uint8_t* data, size_t length);
    void onFound(const Found& device);
    void onDisconnected();

private:
    GamepadMgr() = default;
    static void taskEntry(void* self);
    void task();
    bool startRadio();
    // Shared steps of connectSaved(): the saved pad, the report map, the
    // input report slots and the final state.
    bool loadSaved(String& address, uint8_t& type);
    void parseReportMap(const uint8_t* data, size_t length);
    void clearSlots() { _slotCount = 0; }
    void addSlot(uint16_t handle, uint8_t reportId);
    bool finishConnect(int subscribed);

    // Bluetooth stack layer. GamepadBleNimBLE.cpp implements it with
    // NimBLE-Arduino 1.4 (ESP32-S3 boards), GamepadBleCore.cpp with the
    // Arduino core's BLE library (Metalio, ESP32-S31).
    bool radioBegin();
    void radioEnd();
    void radioScan(uint32_t seconds);  // blocking
    // A short, low-duty passive scan: is the saved pad (or any pad-like device)
    // advertising? Backends that can't tell answer true.
    bool radioPadNearby(const String& address, uint32_t ms);
    bool radioConnected();
    void radioDisconnect();
    void radioDeleteBond(const String& address);
    bool connectSaved();

    std::atomic<State> _state{OFF};
    std::atomic<uint16_t> _buttons{0}, _padOnly{0};
    std::atomic<bool> _keyboard{false};
    portMUX_TYPE _keysLock = portMUX_INITIALIZER_UNLOCKED;
    HidGamepad::Keys _keys;
    std::atomic<uint32_t> _raw{0};
    std::atomic<uint8_t> _battery{0};
    std::atomic<unsigned long> _lastInputAt{0};
    std::atomic<bool> _scanRequested{false}, _connectRequested{false}, _forgetRequested{false};
    std::atomic<bool> _stopping{false};
    uint32_t _scanSeconds = 8;
    bool _rawMode = false;
    volatile bool _radioOn = false;
    TaskHandle_t _task = nullptr;
    SemaphoreHandle_t _lock = nullptr;
    std::vector<Found> _found;
    HidGamepad::Descriptor _descriptor;
    // Input report characteristic handle -> report ID (from its Report Reference).
    struct ReportSlot { uint16_t handle; uint8_t id; };
    ReportSlot _slots[8] = {};
    int _slotCount = 0;
    bool _reportLogged = false;
    uint16_t _padByReport[256] = {};
    uint32_t _rawByReport[256] = {};
    uint16_t _otherByReport[256] = {};
    HidGamepad::Keys _keysByReport[4];  // keyboards use few report IDs: by id & 3
    String _saved;
    bool _savedLoaded = false;
    // Menu action state (main loop only).
    uint16_t _lastButtons = 0;
    unsigned long _repeatAt = 0;
    uint16_t _repeatButton = 0;
};
