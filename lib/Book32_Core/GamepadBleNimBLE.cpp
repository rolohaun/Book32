// GamepadMgr's Bluetooth stack layer on the ESP32-S3 boards: NimBLE-Arduino
// 1.4. The Metalio (ESP32-S31) uses GamepadBleCore.cpp instead. The board test
// comes first so PlatformIO's dependency finder never pulls NimBLE-Arduino
// into the Metalio build.
#if !defined(BOARD_METALIO_EINK4_PLUS)
#include "GamepadMgr.h"
#include "Config.h"

#if BOOK32_HAS_GAMEPAD
#include <NimBLEDevice.h>

namespace {
const NimBLEUUID HID_SERVICE(static_cast<uint16_t>(0x1812));
const NimBLEUUID REPORT_MAP(static_cast<uint16_t>(0x2A4B));
const NimBLEUUID REPORT(static_cast<uint16_t>(0x2A4D));
const NimBLEUUID REPORT_REFERENCE(static_cast<uint16_t>(0x2908));
const NimBLEUUID BATTERY_SERVICE(static_cast<uint16_t>(0x180F));
const NimBLEUUID BATTERY_LEVEL(static_cast<uint16_t>(0x2A19));

NimBLEClient* client = nullptr;

class ScanCallbacks : public NimBLEAdvertisedDeviceCallbacks {
    void onResult(NimBLEAdvertisedDevice* d) override {
        const bool hid = d->isAdvertisingService(HID_SERVICE);
        const uint16_t appearance = d->haveAppearance() ? d->getAppearance() : 0;
        // Appearance 0x03C0..0x03C4: generic HID, keyboard, mouse, joystick,
        // gamepad. Keyboards work like a pad (HidGamepad::keyButton).
        const bool pad = hid || appearance == 0x03C1 || (appearance >= 0x03C3 && appearance <= 0x03C4);
        if (!pad && !d->haveName()) return;
        GamepadMgr::Found found;
        found.name = d->haveName() ? String(d->getName().c_str()) : String("");
        found.address = String(d->getAddress().toString().c_str());
        found.addressType = d->getAddress().getType();
        found.rssi = d->getRSSI();
        found.gamepad = pad;
        GamepadMgr::getInstance().onFound(found);
    }
} scanCallbacks;

class ClientCallbacks : public NimBLEClientCallbacks {
    void onDisconnect(NimBLEClient*) override { GamepadMgr::getInstance().onDisconnected(); }
} clientCallbacks;

// Encrypts the link, waiting at most `ms`. NimBLE's secureConnection() waits
// forever, and pads that start pairing themselves (8BitDo) can leave it hung.
bool encryptLink(uint32_t ms) {
    const int rc = NimBLEDevice::startSecurity(client->getConnId());
    if (rc != 0 && rc != BLE_HS_EALREADY) return false;
    for (const unsigned long start = millis(); millis() - start < ms; delay(50)) {
        if (!client->isConnected()) return false;
        if (client->getConnInfo().isEncrypted()) return true;
    }
    return false;
}

void notifyCallback(NimBLERemoteCharacteristic* characteristic, uint8_t* data, size_t length, bool) {
    GamepadMgr::getInstance().onNotify(characteristic->getHandle(), data, length);
}
}

bool GamepadMgr::radioBegin() {
    NimBLEDevice::init("InkDeck");
    NimBLEDevice::setPower(ESP_PWR_LVL_P6);
    // Bond without a passkey: gamepads have no display or keypad.
    NimBLEDevice::setSecurityAuth(true, false, true);
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
    return true;
}

void GamepadMgr::radioEnd() {
    NimBLEDevice::deinit(true);
    client = nullptr;
}

void GamepadMgr::radioScan(uint32_t seconds) {
    NimBLEScan* scanner = NimBLEDevice::getScan();
    scanner->setAdvertisedDeviceCallbacks(&scanCallbacks, false);
    scanner->setActiveScan(true);
    scanner->setInterval(97);
    scanner->setWindow(67);
    scanner->start(seconds, false);  // blocking
    scanner->clearResults();
}

bool GamepadMgr::radioPadNearby(const String&, uint32_t) { return true; }  // connect without looking, as before

bool GamepadMgr::radioConnected() { return client && client->isConnected(); }

void GamepadMgr::radioDisconnect() {
    if (client) client->disconnect();
}

void GamepadMgr::radioDeleteBond(const String& address) {
    NimBLEDevice::deleteBond(NimBLEAddress(std::string(address.c_str())));
    NimBLEDevice::deleteBond(NimBLEAddress(std::string(address.c_str()), 1));
}

bool GamepadMgr::connectSaved() {
    String address;
    uint8_t type = 0;
    if (!loadSaved(address, type)) return false;

    _state = CONNECTING;
    if (!client) {
        client = NimBLEDevice::createClient();
        client->setClientCallbacks(&clientCallbacks, false);
        client->setConnectTimeout(4);
        // 7.5-15 ms intervals keep input latency low.
        client->setConnectionParams(6, 12, 0, 300);
    }
    const NimBLEAddress target(std::string(address.c_str()), type);
    if (!client->connect(target)) {
        _state = IDLE;
        return false;
    }
    Serial.printf("Gamepad: connected to %s\n", address.c_str());
    // Most pads require an encrypted link before they send input.
    if (!encryptLink(10000)) Serial.println("Gamepad: pairing/encryption failed (continuing)");
    if (!client->isConnected()) {
        _state = IDLE;
        return false;
    }

    NimBLERemoteService* hid = client->getService(HID_SERVICE);
    if (!hid) {
        Serial.println("Gamepad: no HID service; not a gamepad? Its services:");
        // Diagnostics: list what the device does offer.
        if (std::vector<NimBLERemoteService*>* services = client->getServices(true)) {
            for (NimBLERemoteService* s : *services) {
                Serial.printf("  service %s\n", s->getUUID().toString().c_str());
                if (std::vector<NimBLERemoteCharacteristic*>* cs = s->getCharacteristics(true))
                    for (NimBLERemoteCharacteristic* c : *cs)
                        Serial.printf("    char %s%s%s%s%s\n", c->getUUID().toString().c_str(),
                                      c->canRead() ? " read" : "", c->canWrite() ? " write" : "",
                                      c->canWriteNoResponse() ? " writeNR" : "", c->canNotify() ? " notify" : "");
            }
        }
        // Pads in a vendor/app mode (e.g. EasySMX D05 in Switch mode) offer only
        // these. Their gamepad mode (D05: X + Home, "Xbox Wireless Controller")
        // has HID.
        client->disconnect();
        _state = IDLE;
        return false;
    }
    NimBLERemoteCharacteristic* map = hid->getCharacteristic(REPORT_MAP);
    NimBLEAttValue descriptor;
    if (map) descriptor = map->readValue();
    parseReportMap(descriptor.data(), descriptor.size());
    clearSlots();
    std::vector<NimBLERemoteCharacteristic*>* characteristics = hid->getCharacteristics(true);
    int subscribed = 0;
    for (NimBLERemoteCharacteristic* c : *characteristics) {
        if (c->getUUID() != REPORT || !c->canNotify()) continue;
        uint8_t id = 0, kind = 1;
        NimBLERemoteDescriptor* reference = c->getDescriptor(REPORT_REFERENCE);
        if (reference) {
            const NimBLEAttValue value = reference->readValue();
            if (value.size() >= 2) { id = value.data()[0]; kind = value.data()[1]; }
        }
        if (kind != 1) continue;  // 1 = input report
        addSlot(c->getHandle(), id);
        if (c->subscribe(true, notifyCallback, true)) ++subscribed;
    }
    if (NimBLERemoteService* battery = client->getService(BATTERY_SERVICE)) {
        if (NimBLERemoteCharacteristic* level = battery->getCharacteristic(BATTERY_LEVEL)) {
            const NimBLEAttValue value = level->readValue();
            if (value.size()) _battery = value.data()[0];
        }
    }
    return finishConnect(subscribed);
}
#endif  // BOOK32_HAS_GAMEPAD
#endif  // !BOARD_METALIO_EINK4_PLUS
