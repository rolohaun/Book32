#include "GamepadMgr.h"
#include "Config.h"

// Stack-independent part: saved pad, scanning list, the background task, HID
// report decoding and menu actions. The Bluetooth stack layer (radio*(),
// connectSaved()) lives in GamepadBleNimBLE.cpp / GamepadBleCore.cpp.

#include <WiFi.h>

namespace { volatile bool s_wifiParked = false; }

bool GamepadMgr::wifiParked() { return s_wifiParked && WiFi.getMode() != WIFI_OFF; }

void GamepadMgr::wifiOff() {
#if BOOK32_HAS_GAMEPAD && defined(BOARD_METALIO_EINK4_PLUS)
    if (WiFi.getMode() != WIFI_OFF) {
        WiFi.setAutoReconnect(false);
        WiFi.disconnect(false);
        s_wifiParked = true;
        Serial.println("Wi-Fi: disconnected (driver kept loaded for Bluetooth)");
        return;
    }
#endif
    WiFi.disconnect(false);
    WiFi.mode(WIFI_OFF);
}

bool GamepadMgr::wifiMode(uint8_t mode) {
    s_wifiParked = false;
#if BOOK32_HAS_GAMEPAD && defined(BOARD_METALIO_EINK4_PLUS)
    GamepadMgr& pad = getInstance();
    if (mode != WIFI_OFF && WiFi.getMode() == WIFI_OFF && pad._task) {
        Serial.println("Gamepad: Bluetooth paused while Wi-Fi starts");
        pad.shutdown();
        const bool ok = WiFi.mode(static_cast<wifi_mode_t>(mode));
        pad.begin();
        return ok;
    }
#endif
    return WiFi.mode(static_cast<wifi_mode_t>(mode));
}

#if BOOK32_HAS_GAMEPAD
#include <Preferences.h>

namespace {
constexpr uint32_t RECONNECT_MS = 4000;
// A saved pad that stays away (switched off): after a minute of attempts,
// try every 15 s, so the radio is not listening all the time. Opening
// Inkade, pairing, or the pad connecting starts the quick tries again.
constexpr uint32_t RECONNECT_SLOW_AFTER_MS = 60000;
constexpr uint32_t RECONNECT_SLOW_MS = 15000;
// A connect attempt listens for the pad at full duty for up to 4 s, which
// takes the radio from Wi-Fi for as long (a pad left off stalled Wi-Fi for 4 s
// every 19 s). So unless a connection was asked
// for, first look for the pad with a short scan that leaves Wi-Fi most of the
// air, and connect only when it is there. A pad that such a scan can't see
// still gets a plain attempt now and then.
constexpr uint32_t PEEK_MS = 600;
constexpr uint32_t BLIND_ATTEMPT_MS = 5 * 60000;
constexpr unsigned long REPEAT_DELAY_MS = 400, REPEAT_MS = 150;
constexpr const char* PREFS = "gamepad";
// The S31's RISC-V core and the core BLE library's std::function / shared_ptr
// plumbing need a little more stack than NimBLE-Arduino on the S3.
#if defined(BOARD_METALIO_EINK4_PLUS)
constexpr uint32_t TASK_STACK = 8192;
#else
constexpr uint32_t TASK_STACK = 6144;
#endif
}

GamepadMgr& GamepadMgr::getInstance() {
    static GamepadMgr instance;
    return instance;
}

const char* GamepadMgr::stateName() const {
    switch (_state.load()) {
    case OFF: return "off";
    case IDLE: return "idle";
    case SCANNING: return "scanning";
    case CONNECTING: return "connecting";
    case CONNECTED: return "connected";
    }
    return "?";
}

String GamepadMgr::savedName() {
    Preferences prefs;
    prefs.begin(PREFS, true);
    String name = prefs.getString("name", "");
    prefs.end();
    return name;
}

String GamepadMgr::savedAddress() {
    if (!_savedLoaded) {
        Preferences prefs;
        prefs.begin(PREFS, true);
        _saved = prefs.getString("addr", "");
        prefs.end();
        _savedLoaded = true;
    }
    return _saved;
}

void GamepadMgr::begin() {
    if (_task) return;
    _lock = xSemaphoreCreateMutex();
    _stopping = false;
    // Core 0 alongside the BLE host; low priority, it mostly sleeps.
    xTaskCreatePinnedToCore(taskEntry, "Gamepad", TASK_STACK, this, 1, &_task, 0);
}

void GamepadMgr::shutdown() {
    if (!_task) return;
    _stopping = true;
    for (int i = 0; i < 300 && _task; ++i) delay(50);  // a connect attempt can take seconds
}

bool GamepadMgr::startRadio() {
    if (_radioOn) return true;
    // Wi-Fi and Bluetooth share the radio: with modem sleep off (Klipper
    // turns it off for faster scans) the Wi-Fi driver aborts.
    if (!WiFi.getSleep()) WiFi.setSleep(true);
    if (!radioBegin()) {
        Serial.println("Gamepad: Bluetooth LE failed to start");
        return false;
    }
    _radioOn = true;
    if (_state == OFF) _state = IDLE;
    Serial.println("Gamepad: Bluetooth LE on");
    return true;
}

void GamepadMgr::scan(uint32_t seconds) {
    _scanSeconds = seconds ? seconds : 8;
    _scanRequested = true;
}

std::vector<GamepadMgr::Found> GamepadMgr::found() {
    std::vector<Found> copy;
    if (_lock && xSemaphoreTake(_lock, pdMS_TO_TICKS(200))) {
        copy = _found;
        xSemaphoreGive(_lock);
    }
    return copy;
}

void GamepadMgr::onFound(const Found& device) {
    if (!_lock || !xSemaphoreTake(_lock, pdMS_TO_TICKS(50))) return;
    bool known = false;
    for (Found& f : _found)
        if (f.address == device.address) {
            if (device.name.length()) f.name = device.name;
            f.rssi = device.rssi;
            f.gamepad |= device.gamepad;
            known = true;
        }
    if (!known && _found.size() < 24) {
        _found.push_back(device);
        Serial.printf("Gamepad: found %s \"%s\" type %u rssi %d%s\n", device.address.c_str(), device.name.c_str(),
                      device.addressType, device.rssi, device.gamepad ? " [HID]" : "");
    }
    xSemaphoreGive(_lock);
}

void GamepadMgr::pair(const String& address, uint8_t addressType, const String& name) {
    Preferences prefs;
    prefs.begin(PREFS, false);
    prefs.putString("addr", address);
    prefs.putUChar("type", addressType);
    prefs.putString("name", name);
    prefs.end();
    _saved = address;
    _savedLoaded = true;
    Serial.printf("Gamepad: saved %s (%s)\n", address.c_str(), name.c_str());
    _connectRequested = true;
}

void GamepadMgr::forget() { _forgetRequested = true; }
void GamepadMgr::reconnectSoon() { if (_state != CONNECTED) _connectRequested = true; }

bool GamepadMgr::loadSaved(String& address, uint8_t& type) {
    Preferences prefs;
    prefs.begin(PREFS, true);
    address = prefs.getString("addr", "");
    type = prefs.getUChar("type", 0);
    prefs.end();
    return address.length() && startRadio();
}

void GamepadMgr::parseReportMap(const uint8_t* data, size_t length) {
    if (!_descriptor.parse(data, length)) {
        Serial.printf("Gamepad: report map unreadable (%u bytes)\n", unsigned(length));
        return;
    }
    bool keyboard = false;
    for (int i = 0; i < _descriptor.count; ++i) keyboard |= _descriptor.fields[i].usagePage == HidGamepad::PAGE_KEYBOARD;
    _keyboard = keyboard;
    Serial.printf("Gamepad: report map %u bytes, %d input fields%s\n", unsigned(length), _descriptor.count,
                  _descriptor.usesReportIds ? ", report IDs" : "");
    for (int i = 0; i < _descriptor.count; ++i) {
        const HidGamepad::Field& f = _descriptor.fields[i];
        Serial.printf("  id %u bit %u size %u page 0x%02X usage 0x%02X range %ld..%ld\n", f.reportId, f.bitOffset,
                      f.bitSize, f.usagePage, f.usage, long(f.logicalMin), long(f.logicalMax));
    }
}

void GamepadMgr::addSlot(uint16_t handle, uint8_t reportId) {
    if (_slotCount < 8) _slots[_slotCount++] = {handle, reportId};
}

bool GamepadMgr::finishConnect(int subscribed) {
    if (!subscribed) {
        Serial.println("Gamepad: no input reports to subscribe to");
        radioDisconnect();
        _state = IDLE;
        return false;
    }
    _reportLogged = false;
    _state = CONNECTED;
    Serial.printf("Gamepad: ready, %d input report(s), battery %u%%\n", subscribed, unsigned(_battery.load()));
    return true;
}

void GamepadMgr::onNotify(uint16_t handle, const uint8_t* data, size_t length) {
    uint8_t id = 0;
    for (int i = 0; i < _slotCount; ++i)
        if (_slots[i].handle == handle) id = _slots[i].id;
    onReport(id, data, length);
}

void GamepadMgr::onReport(uint8_t reportId, const uint8_t* data, size_t length) {
    uint32_t reportRaw = 0;
    HidGamepad::Keys reportKeys;
    _padByReport[reportId] =
        HidGamepad::decode(_descriptor, reportId, data, length, HidGamepad::ANDROID_MAP, &reportRaw, &reportKeys);
    _rawByReport[reportId] = reportRaw;
    _otherByReport[reportId] = reportKeys.otherPad;
    // A report with keys (keyboard or media keys) replaces the keys it held
    // before; other reports (a touchpad) leave them alone.
    bool keyFields = false;
    for (int i = 0; i < _descriptor.count && !keyFields; ++i)
        keyFields = (_descriptor.fields[i].usagePage == HidGamepad::PAGE_KEYBOARD ||
                     _descriptor.fields[i].usagePage == HidGamepad::PAGE_CONSUMER) &&
                    (!_descriptor.usesReportIds || _descriptor.fields[i].reportId == reportId);
    if (keyFields) {
        _keysByReport[reportId & 3] = reportKeys;
        HidGamepad::Keys all;
        for (const HidGamepad::Keys& k : _keysByReport)
            for (int i = 0; i < k.count; ++i) all.add(k.codes[i]);
        portENTER_CRITICAL(&_keysLock);
        _keys = all;
        portEXIT_CRITICAL(&_keysLock);
    }
    // A pad may split its input over several reports (buttons, consumer keys):
    // combine them, each report contributing what it last said.
    uint16_t pad = 0, other = 0;
    uint32_t raw = 0;
    for (int i = 0; i < _slotCount; ++i) {
        pad |= _padByReport[_slots[i].id]; raw |= _rawByReport[_slots[i].id]; other |= _otherByReport[_slots[i].id];
    }
    if (!_slotCount) { pad = _padByReport[reportId]; raw = reportRaw; other = reportKeys.otherPad; }
    _padOnly = other;
    const uint16_t previous = _buttons.load();
    const uint32_t previousRaw = _raw.load();
    _buttons = pad;
    _raw = raw;
    if (pad != previous || raw != previousRaw) _lastInputAt = millis();
    if (!_reportLogged || raw != previousRaw || pad != previous) {
        _reportLogged = true;
        char hex[3 * 16 + 1] = {};
        for (size_t i = 0; i < length && i < 16; ++i) snprintf(hex + 3 * i, 4, "%02X ", data[i]);
        Serial.printf("Gamepad: report %u [%s] buttons 0x%04lX -> pad 0x%04X\n", reportId, hex,
                      static_cast<unsigned long>(raw), pad);
    }
}

HidGamepad::Keys GamepadMgr::keys() {
    if (_state != CONNECTED) return HidGamepad::Keys();
    portENTER_CRITICAL(&_keysLock);
    const HidGamepad::Keys held = _keys;
    portEXIT_CRITICAL(&_keysLock);
    return held;
}

void GamepadMgr::onDisconnected() {
    _buttons = 0;
    _padOnly = 0;
    _raw = 0;
    memset(_padByReport, 0, sizeof(_padByReport));
    memset(_rawByReport, 0, sizeof(_rawByReport));
    memset(_otherByReport, 0, sizeof(_otherByReport));
    for (HidGamepad::Keys& k : _keysByReport) k = HidGamepad::Keys();
    portENTER_CRITICAL(&_keysLock);
    _keys = HidGamepad::Keys();
    portEXIT_CRITICAL(&_keysLock);
    if (_state == CONNECTED) Serial.println("Gamepad: disconnected");
    _state = _radioOn ? IDLE : OFF;
}

void GamepadMgr::taskEntry(void* self) {
    static_cast<GamepadMgr*>(self)->task();
}

void GamepadMgr::task() {
    uint32_t lastAttempt = 0;
    uint32_t lastBlind = millis() - BLIND_ATTEMPT_MS;  // the first attempt after start is a plain one
    uint32_t missingSince = millis();  // when the pad was last connected (or asked for)
    if (hasSaved()) _connectRequested = true;
    while (!_stopping) {
        if (_forgetRequested.exchange(false)) {
            const String address = savedAddress();
            Preferences prefs;
            prefs.begin(PREFS, false);
            prefs.clear();
            prefs.end();
            _saved = "";
            _savedLoaded = true;
            if (radioConnected()) radioDisconnect();
            if (_radioOn && address.length()) radioDeleteBond(address);
            _buttons = 0;
            Serial.println("Gamepad: forgotten");
        }
        if (_scanRequested.exchange(false) && startRadio()) {
            if (xSemaphoreTake(_lock, pdMS_TO_TICKS(200))) { _found.clear(); xSemaphoreGive(_lock); }
            const State before = _state;
            _state = SCANNING;
            Serial.printf("Gamepad: scanning for %lu s\n", static_cast<unsigned long>(_scanSeconds));
            radioScan(_scanSeconds);
            _state = before == CONNECTED && radioConnected() ? CONNECTED : (_radioOn ? IDLE : OFF);
            Serial.printf("Gamepad: scan done, %u device(s)\n", unsigned(found().size()));
        }
        const bool connected = radioConnected() && _state == CONNECTED;
        if (connected) missingSince = millis();
        const bool requested = !connected && _connectRequested.exchange(false);
        if (requested) missingSince = millis();
        const uint32_t retryMs = millis() - missingSince > RECONNECT_SLOW_AFTER_MS ? RECONNECT_SLOW_MS : RECONNECT_MS;
        if (!connected && hasSaved() && (requested || millis() - lastAttempt > retryMs)) {
            lastAttempt = millis();
            const bool blind = requested || millis() - lastBlind >= BLIND_ATTEMPT_MS;
            String address;
            uint8_t type = 0;
            if (blind) lastBlind = millis();
            if (blind || (loadSaved(address, type) && radioPadNearby(address, PEEK_MS))) connectSaved();
            lastAttempt = millis();
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (radioConnected()) radioDisconnect();
    if (_radioOn) {
        radioEnd();
        _radioOn = false;
    }
    _state = OFF;
    _task = nullptr;
    vTaskDelete(nullptr);
}

void GamepadMgr::pollActions(const std::function<void(int)>& action) {
    const uint16_t now = buttons();
    using namespace HidGamepad;
    if (_rawMode) {
        _lastButtons = now;
        _repeatButton = 0;
        return;
    }
    const uint16_t pressed = now & ~_lastButtons;
    _lastButtons = now;
    auto emit = [&](uint16_t button) {
        if (button & (PAD_DOWN | PAD_RIGHT)) action(1);
        else if (button & (PAD_UP | PAD_LEFT)) action(2);
        else if (button & (PAD_A | PAD_START | PAD_X)) action(3);
        else if (button & (PAD_B | PAD_SELECT | PAD_Y)) action(4);
        else if (button & PAD_HOME) action(5);
    };
    constexpr uint16_t DPAD = PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT;
    if (pressed) {
        // One action per new press, highest priority first.
        for (uint16_t bit = 1; bit; bit <<= 1)
            if (pressed & bit) { emit(bit); break; }
        _repeatButton = pressed & DPAD;
        _repeatAt = millis() + REPEAT_DELAY_MS;
    } else if (_repeatButton && (now & _repeatButton)) {
        // Held d-pad auto-repeats in lists.
        if (long(millis() - _repeatAt) >= 0) {
            emit(_repeatButton);
            _repeatAt = millis() + REPEAT_MS;
        }
    } else {
        _repeatButton = 0;
    }
}

bool GamepadMgr::serialCommand(const char* line) {
    if (strncmp(line, "bt", 2) != 0) return false;
    char address[24] = {};
    int type = 0;
    if (!strcmp(line, "bt scan")) {
        scan(10);
    } else if (sscanf(line, "bt pair %23s %d", address, &type) >= 1) {
        String name;
        for (const Found& f : found()) if (f.address == address) { name = f.name; type = f.addressType; }
        pair(address, type, name);
    } else if (!strcmp(line, "bt forget")) {
        forget();
    } else {
        Serial.printf("Gamepad: %s, saved \"%s\" %s, buttons 0x%04X raw 0x%04lX, battery %u%%\n", stateName(),
                      savedName().c_str(), savedAddress().c_str(), buttons(),
                      static_cast<unsigned long>(rawButtons()), unsigned(battery()));
    }
    return true;
}

#else
// No Bluetooth LE stack for this board yet: gamepads stay off.
GamepadMgr& GamepadMgr::getInstance() {
    static GamepadMgr instance;
    return instance;
}
const char* GamepadMgr::stateName() const { return "unavailable"; }
String GamepadMgr::savedName() { return String(); }
String GamepadMgr::savedAddress() { return String(); }
void GamepadMgr::begin() {}
void GamepadMgr::shutdown() {}
void GamepadMgr::scan(uint32_t) {}
std::vector<GamepadMgr::Found> GamepadMgr::found() { return {}; }
void GamepadMgr::onFound(const Found&) {}
void GamepadMgr::pair(const String&, uint8_t, const String&) {}
void GamepadMgr::forget() {}
void GamepadMgr::reconnectSoon() {}
void GamepadMgr::onReport(uint8_t, const uint8_t*, size_t) {}
void GamepadMgr::onNotify(uint16_t, const uint8_t*, size_t) {}
HidGamepad::Keys GamepadMgr::keys() { return HidGamepad::Keys(); }
void GamepadMgr::onDisconnected() {}
void GamepadMgr::pollActions(const std::function<void(int)>&) {}
bool GamepadMgr::serialCommand(const char*) { return false; }
#endif
