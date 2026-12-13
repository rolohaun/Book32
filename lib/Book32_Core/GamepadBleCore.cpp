// GamepadMgr's Bluetooth stack layer on the Metalio E-INK4 Plus (ESP32-S31):
// the Arduino core's BLE library on its NimBLE backend (Arduino 4.0 /
// ESP-IDF 6.1, CONFIG_BT_NIMBLE_ENABLED). NimBLE-Arduino 1.4, used on the
// ESP32-S3 boards (GamepadBleNimBLE.cpp), has no S31 support, and a second
// NimBLE host would clash with the one compiled into the core.
//
// Bonds persist in NVS (CONFIG_BT_NIMBLE_NVS_PERSIST), so a pad paired once
// reconnects after every cold boot (deep sleep cuts the Metalio's power).
#if defined(BOARD_METALIO_EINK4_PLUS)
#include "GamepadMgr.h"
#include "Config.h"

#if BOOK32_HAS_GAMEPAD
#include <algorithm>
#include <atomic>
#include <BLE.h>
#include <host/ble_hs.h>
#include <host/ble_gap.h>

namespace {
const BLEUUID HID_SERVICE(static_cast<uint16_t>(0x1812));
const BLEUUID REPORT_MAP(static_cast<uint16_t>(0x2A4B));
const BLEUUID REPORT(static_cast<uint16_t>(0x2A4D));
const BLEUUID REPORT_REFERENCE(static_cast<uint16_t>(0x2908));
const BLEUUID CCCD(static_cast<uint16_t>(0x2902));
const BLEUUID BATTERY_SERVICE(static_cast<uint16_t>(0x180F));
const BLEUUID BATTERY_LEVEL(static_cast<uint16_t>(0x2A19));

// A fresh client per connection attempt: the library caches discovered
// services per client and would otherwise reuse them after a reconnect.
BLEClient client;
// Counts clients, so a late disconnect from an old one is ignored.
uint32_t generation = 0;
// The pad's identity address, as bonded (for "forget").
BTAddress peerId;

// Input reports whose CCCD does not directly follow the value. The library's
// subscribe() writes the CCCD at value handle + 1, so for these the CCCD is
// written directly and notifications arrive through a GAP event listener.
ble_gap_event_listener listener;
volatile uint16_t listenConn = 0xFFFF;
uint16_t listenHandles[8];
volatile int listenCount = 0;

int onGapEvent(struct ble_gap_event* event, void*) {
    if (event->type != BLE_GAP_EVENT_NOTIFY_RX || event->notify_rx.conn_handle != listenConn) return 0;
    for (int i = 0; i < listenCount; ++i) {
        if (listenHandles[i] != event->notify_rx.attr_handle) continue;
        static uint8_t data[128];  // NimBLE host task only
        const uint16_t length = std::min<uint16_t>(OS_MBUF_PKTLEN(event->notify_rx.om), sizeof(data));
        os_mbuf_copydata(event->notify_rx.om, 0, length, data);
        GamepadMgr::getInstance().onNotify(event->notify_rx.attr_handle, data, length);
        break;
    }
    return 0;
}


// Encrypts the link (pairing the first time, the stored bond afterwards),
// waiting at most `ms`. Pads that start pairing themselves (8BitDo) make
// startSecurity() fail with "already in progress": then just wait.
bool encryptLink(uint32_t ms) {
    if (client.getConnInfo().isEncrypted()) return true;
    BLE.getSecurity().startSecurity(client.getHandle());
    for (const unsigned long start = millis(); millis() - start < ms; delay(50)) {
        if (!client.isConnected()) return false;
        if (client.getConnInfo().isEncrypted()) return true;
    }
    return false;
}

void notifyCallback(const BLERemoteCharacteristic& characteristic, const uint8_t* data, size_t length, bool) {
    GamepadMgr::getInstance().onNotify(characteristic.getHandle(), data, length);
}
}

bool GamepadMgr::radioBegin() {
    if (!BLE.begin("InkDeck")) return false;
    BLE.setPower(6);
    // Bond without a passkey: gamepads have no display or keypad. begin()
    // leaves bonding off; these also distribute encryption and identity keys.
    BLESecurity security = BLE.getSecurity();
    security.setIOCapability(BLEIOCapability::NoInputNoOutput);
    security.setAuthenticationMode(true, false, true);
    // Already registered after an end()/begin() cycle: BLE_HS_EALREADY.
    ble_gap_event_listener_register(&listener, onGapEvent, nullptr);
    Serial.printf("Gamepad: %s host, %u bonded device(s)\n", BLE.getStackName(),
                  unsigned(security.getBondedDevices().size()));
    return true;
}

void GamepadMgr::radioEnd() {
    listenCount = 0;
    client = BLEClient();
    BLE.end();
}

void GamepadMgr::radioScan(uint32_t seconds) {
    BLEScan scanner = BLE.getScan();
    scanner.onResult([](const BLEAdvertisedDevice& d) {
        const bool hid = d.isAdvertisingService(HID_SERVICE);
        const uint16_t appearance = d.haveAppearance() ? d.getAppearance() : 0;
        // Appearance 0x03C0..0x03C4: generic HID, keyboard, mouse, joystick,
        // gamepad. Keyboards work like a pad (HidGamepad::keyButton).
        const bool pad = hid || appearance == 0x03C1 || (appearance >= 0x03C3 && appearance <= 0x03C4);
        if (!pad && !d.haveName()) return;
        GamepadMgr::Found found;
        found.name = d.haveName() ? d.getName() : String("");
        found.address = d.getAddress().toString();
        found.addressType = static_cast<uint8_t>(d.getAddressType());
        found.rssi = d.getRSSI();
        found.gamepad = pad;
        GamepadMgr::getInstance().onFound(found);
    });
    scanner.setActiveScan(true);
    scanner.setInterval(97);
    scanner.setWindow(67);
    scanner.startBlocking(seconds * 1000);
    scanner.resetCallbacks();
    scanner.clearResults();
}

bool GamepadMgr::radioPadNearby(const String& address, uint32_t ms) {
    static std::atomic<bool> seen;
    static BTAddress saved;
    seen = false;
    saved = BTAddress(address);
    BLEScan scanner = BLE.getScan();
    scanner.onResult([](const BLEAdvertisedDevice& d) {
        const uint16_t appearance = d.haveAppearance() ? d.getAppearance() : 0;
        // The saved address, or anything that looks like a pad (a pad may advertise
        // from a private address that changes).
        if (memcmp(d.getAddress().data(), saved.data(), 6) == 0 || d.isAdvertisingService(HID_SERVICE) ||
            appearance == 0x03C1 || appearance == 0x03C3 || appearance == 0x03C4)
            seen = true;
    });
    scanner.clearDuplicateCache();
    scanner.setActiveScan(false);
    // 10 ms of listening every 60 ms, for 0.6 s: a pad advertising every 20-50 ms
    // is almost always heard, and Wi-Fi loses 0.1 s of air in all. (20 ms every
    // 100 ms for 1.2 s still cost a live Wi-Fi stream visible stalls.)
    scanner.setInterval(60);
    scanner.setWindow(10);
    scanner.start(ms);
    for (uint32_t waited = 0; waited < ms && !seen; waited += 20) delay(20);
    scanner.stop();
    scanner.resetCallbacks();
    scanner.clearResults();
    return seen;
}

bool GamepadMgr::radioConnected() { return client && client.isConnected(); }

void GamepadMgr::radioDisconnect() {
    if (client && client.isConnected()) client.disconnect();
}

void GamepadMgr::radioDeleteBond(const String& address) {
    BLESecurity security = BLE.getSecurity();
    const BTAddress saved(address);
    // Bonds are stored under the identity address: delete the one this pad
    // connected with, and any bond whose address matches the saved one.
    for (const BTAddress& bonded : security.getBondedDevices())
        if ((peerId && bonded == peerId) || memcmp(bonded.data(), saved.data(), 6) == 0) security.deleteBond(bonded);
    peerId = BTAddress();
}

bool GamepadMgr::connectSaved() {
    String address;
    uint8_t type = 0;
    if (!loadSaved(address, type)) return false;
    const BTAddress parsed(address);
    if (parsed.isZero()) {
        Serial.printf("Gamepad: saved address \"%s\" unreadable\n", address.c_str());
        return false;
    }

    _state = CONNECTING;
    if (client && client.isConnected()) {
        client.disconnect();
        for (int i = 0; i < 20 && client.isConnected(); ++i) delay(50);
    }
    listenCount = 0;
    listenConn = 0xFFFF;
    client = BLE.createClient();
    const uint32_t id = ++generation;
    client.onDisconnect([id](const BLEClient&, const BLEConnInfo&, uint8_t reason) {
        if (id != generation) return;
        listenConn = 0xFFFF;
        Serial.printf("Gamepad: link closed, reason 0x%02X\n", reason);
        GamepadMgr::getInstance().onDisconnected();
    });
    const BTAddress target(parsed.data(), static_cast<BTAddress::Type>(type));
    if (!client.connect(target, 4000)) {
        _state = IDLE;
        return false;
    }
    Serial.printf("Gamepad: connected to %s\n", address.c_str());
    // 7.5-15 ms intervals keep input latency low (4 s supervision timeout).
    BLEConnParams params;
    params.minInterval = 6;
    params.maxInterval = 12;
    params.latency = 0;
    params.timeout = 400;
    client.updateConnParams(params);
    // Most pads require an encrypted link before they send input.
    if (!encryptLink(10000)) Serial.println("Gamepad: pairing/encryption failed (continuing)");
    if (!client.isConnected()) {
        _state = IDLE;
        return false;
    }
    {
        const BLEConnInfo info = client.getConnInfo();
        if (info.isBonded()) peerId = info.getIdAddress();
        Serial.printf("Gamepad: link %s%s\n", info.isEncrypted() ? "encrypted" : "not encrypted",
                      info.isBonded() ? ", bonded" : "");
    }

    BLERemoteService hid = client.getService(HID_SERVICE);
    if (!hid) {
        Serial.println("Gamepad: no HID service; not a gamepad? Its services:");
        // Diagnostics: list what the device does offer.
        for (BLERemoteService& s : client.getServices()) {
            Serial.printf("  service %s\n", s.getUUID().toString().c_str());
            for (BLERemoteCharacteristic& c : s.getCharacteristics())
                Serial.printf("    char %s%s%s%s%s\n", c.getUUID().toString().c_str(), c.canRead() ? " read" : "",
                              c.canWrite() ? " write" : "", c.canWriteNoResponse() ? " writeNR" : "",
                              c.canNotify() ? " notify" : "");
        }
        // Pads in a vendor/app mode (e.g. EasySMX D05 in Switch mode) offer only
        // these. Their gamepad mode (D05: X + Home, "Xbox Wireless Controller")
        // has HID.
        client.disconnect();
        _state = IDLE;
        return false;
    }
    static uint8_t descriptor[512];  // HID report maps are at most 512 bytes; this task only
    size_t descriptorLength = 0;
    if (BLERemoteCharacteristic map = hid.getCharacteristic(REPORT_MAP))
        descriptorLength = map.readValue(descriptor, sizeof(descriptor));
    parseReportMap(descriptor, descriptorLength);
    clearSlots();
    listenConn = client.getHandle();
    std::vector<BLERemoteCharacteristic> characteristics = hid.getCharacteristics();
    int subscribed = 0;
    for (BLERemoteCharacteristic& c : characteristics) {
        if (c.getUUID() != REPORT || !c.canNotify()) continue;
        // Descriptor discovery runs to the end of the service: only those
        // before the next characteristic's declaration belong to this one.
        uint16_t end = 0xFFFF;
        for (const BLERemoteCharacteristic& next : characteristics)
            if (next.getHandle() > c.getHandle() && next.getHandle() - 1 < end) end = next.getHandle() - 1;
        BLERemoteDescriptor reference, cccd;
        for (BLERemoteDescriptor& d : c.getDescriptors()) {
            if (d.getHandle() <= c.getHandle() || d.getHandle() >= end) continue;
            if (!reference && d.getUUID() == REPORT_REFERENCE) reference = d;
            if (!cccd && d.getUUID() == CCCD) cccd = d;
        }
        uint8_t id = 0, kind = 1;
        if (reference) {
            // Report Reference: report ID, then type. 0 means the read failed
            // (type 0 does not exist): keep ID 0 / input, as NimBLE 1.4 did.
            const uint16_t value = reference.readUInt16();
            if (value) { id = value & 0xFF; kind = value >> 8; }
        }
        if (kind != 1) continue;  // 1 = input report
        addSlot(c.getHandle(), id);
        if (!cccd || cccd.getHandle() == c.getHandle() + 1) {
            if (c.subscribe(true, notifyCallback)) ++subscribed;
        } else {
            const uint8_t enable[2] = {0x01, 0x00};
            if (cccd.writeValue(enable, sizeof(enable), true) && listenCount < 8) {
                listenHandles[listenCount] = c.getHandle();
                listenCount = listenCount + 1;
                ++subscribed;
            }
        }
    }
    if (BLERemoteService battery = client.getService(BATTERY_SERVICE)) {
        if (BLERemoteCharacteristic level = battery.getCharacteristic(BATTERY_LEVEL)) {
            uint8_t value = 0;
            if (level.readValue(&value, 1)) _battery = value;
        }
    }
    return finishConnect(subscribed);
}
#endif  // BOOK32_HAS_GAMEPAD
#endif  // BOARD_METALIO_EINK4_PLUS
