#include "StickyPanelInfo.h"

#if defined(BOARD_SEEED_STICKY)

#include "Config.h"

namespace {
// The only commands this file may send. None drives the panel or programs
// one-time memory (test/sticky_command_allowlist.cjs checks the list).
constexpr bool probeCommandAllowed(uint8_t command) {
    return command == 0x12 ||                    // software reset
           command == 0x18 ||                    // temperature sensor selection
           command == 0x1B ||                    // read temperature
           command == 0x20 ||                    // master activation
           command == 0x22 ||                    // display update control 2
           command == 0x2D || command == 0x2E || // read display options / user ID
           command == 0x70;                      // SSD2677: read chip revision
}
// Clock on, load temperature and the factory waveform's settings, clock off.
constexpr uint8_t LOAD_ONLY = 0xB1;

// Reads are limited to 2.5 MHz, and the controller answers on MOSI (its one
// data pin), so everything here is bit-banged, well below that.
void writeByte(uint8_t value, bool releaseAfter = false) {
    for (int bit = 7; bit >= 0; --bit) {
        digitalWrite(EPD_MOSI, (value >> bit) & 1);
        delayMicroseconds(1);
        digitalWrite(EPD_SCK, HIGH);
        delayMicroseconds(1);
        // The answer starts at the last falling edge: let go of the line first.
        if (!bit && releaseAfter) pinMode(EPD_MOSI, INPUT_PULLUP);
        digitalWrite(EPD_SCK, LOW);
    }
}

template <uint8_t Command>
void send(const uint8_t* data = nullptr, size_t length = 0) {
    static_assert(probeCommandAllowed(Command), "command is not on the panel probe's allowlist");
    digitalWrite(EPD_DC, LOW);
    digitalWrite(EPD_CS, LOW);
    writeByte(Command);
    digitalWrite(EPD_DC, HIGH);
    for (size_t i = 0; i < length; ++i) writeByte(data[i]);
    digitalWrite(EPD_CS, HIGH);
}
template <uint8_t Command> void sendByte(uint8_t value) { send<Command>(&value, 1); }

// False when nothing answered (the line stayed high or low throughout).
template <uint8_t Command>
bool receive(uint8_t* data, size_t length) {
    static_assert(probeCommandAllowed(Command), "command is not on the panel probe's allowlist");
    digitalWrite(EPD_DC, LOW);
    digitalWrite(EPD_CS, LOW);
    writeByte(Command, true);
    digitalWrite(EPD_DC, HIGH);
    bool allLow = true, allHigh = true;
    for (size_t i = 0; i < length; ++i) {
        uint8_t value = 0;
        for (int bit = 0; bit < 8; ++bit) {
            delayMicroseconds(2);
            value = uint8_t(value << 1) | (digitalRead(EPD_MOSI) ? 1 : 0);
            digitalWrite(EPD_SCK, HIGH);
            delayMicroseconds(1);
            digitalWrite(EPD_SCK, LOW);
        }
        data[i] = value;
        allLow = allLow && value == 0x00;
        allHigh = allHigh && value == 0xFF;
    }
    digitalWrite(EPD_CS, HIGH);
    pinMode(EPD_MOSI, OUTPUT);
    return !allLow && !allHigh;
}

bool waitBusyLow(uint32_t timeoutMs) {
    const uint32_t start = millis();
    delay(1);
    while (digitalRead(EPD_BUSY) == HIGH) {
        if (millis() - start > timeoutMs) return false;
        delay(1);
    }
    return true;
}

String hex(const uint8_t* data, size_t length, const char* separator) {
    String out;
    for (size_t i = 0; i < length; ++i) {
        char byte[3];
        snprintf(byte, sizeof(byte), "%02X", data[i]);
        if (i) out += separator;
        out += byte;
    }
    return out;
}
}

bool StickyPanelInfo::readOptions(uint8_t* out) {
    pinMode(EPD_SCK, OUTPUT);
    digitalWrite(EPD_SCK, LOW);
    pinMode(EPD_MOSI, OUTPUT);
    return receive<0x2D>(out, OPTION_BYTES);
}

void StickyPanelInfo::read() {
    *this = StickyPanelInfo();
    pinMode(EPD_CS, OUTPUT);
    digitalWrite(EPD_CS, HIGH);
    pinMode(EPD_DC, OUTPUT);
    pinMode(EPD_SCK, OUTPUT);
    digitalWrite(EPD_SCK, LOW);
    pinMode(EPD_MOSI, OUTPUT);
    pinMode(EPD_BUSY, INPUT);
    pinMode(EPD_RST, OUTPUT);
    digitalWrite(EPD_RST, HIGH);
    delay(10);
    digitalWrite(EPD_RST, LOW);
    delay(10);
    digitalWrite(EPD_RST, HIGH);
    delay(20);

    // The two controllers rest at opposite BUSY levels.
    busyHigh = !waitBusyLow(200);
    if (busyHigh) {
        if (receive<0x70>(&revision, 1) && revision == 0x07) controller = SSD2677;
        return;
    }
    controller = SSD1677;
    send<0x12>();
    if (!waitBusyLow(200)) return;
    sendByte<0x18>(0x80);  // the controller's own temperature sensor
    sendByte<0x22>(LOAD_ONLY);
    send<0x20>();
    if (!waitBusyLow(500)) return;
    optionsRead = readOptions(options);
    userIdRead = receive<0x2E>(userId, sizeof(userId));
    uint8_t raw[2];
    temperatureRead = receive<0x1B>(raw, sizeof(raw));
    if (temperatureRead) temperature = int16_t(uint16_t(raw[0] << 8 | raw[1])) >> 4;  // 12 bits, signed
}

const char* StickyPanelInfo::name() const {
    return controller == SSD1677 ? "SSD1677" : controller == SSD2677 ? "SSD2677" : "Unknown";
}

std::vector<String> StickyPanelInfo::lines() const {
    std::vector<String> out;
    out.push_back("Panel: 800 x 480");
    out.push_back(String("Driver: ") + name() + (busyHigh ? " (BUSY high)" : " (BUSY low)"));
    if (busyHigh) {
        out.push_back("Chip revision: " + hex(&revision, 1, ""));
        return out;
    }
    out.push_back("Waveform: " + (optionsRead ? hex(options + 7, 4, " ") : String("not readable")));
    // 0x2C's scale: -0.1 V per 4 steps.
    out.push_back("VCOM: " + (optionsRead ? String(options[1] * -0.025f, 2) + " V (" + hex(options, 2, " ") + ")"
                                          : String("not readable")));
    out.push_back("Modes: " + (optionsRead ? hex(options + 2, 5, " ") : String("not readable")));
    out.push_back("Panel ID: " + (userIdRead ? hex(userId, sizeof(userId), "") : String("none")));
    out.push_back("Temp. at start: " + (temperatureRead ? String(temperature / 16.0f, 1) + " C" : String("not readable")));
    return out;
}

#endif
