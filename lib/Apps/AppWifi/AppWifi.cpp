#include "AppWifi.h"
#include "TouchFeedback.h"
#include "AppHeader.h"
#include "ReaderFontSize.h"

#if BOOK32_HAS_TOUCH

#include "../../Book32_Core/AppMgr.h"
#include "../../Book32_Core/BatteryMgr.h"
#include "../../Book32_Core/DisplayMgr.h"
#include "../../Book32_Core/FontMgr.h"
#include "../../Book32_Core/Book32FS.h"
#include "../../Book32_Core/SoundMgr.h"
#include "../../Book32_Core/SleepDefaults.h"
#include "../../Book32_Core/AppSelection.h"
#include "../../Book32_Apps/icon_settings.h"
#include "../../Book32_Web/WebMgr.h"
#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <algorithm>
#include "LilygoControls.h"
#include "../../Book32_Core/GamepadMgr.h"
#include "../../Book32_Core/UiScale.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include "../../Book32_Core/MetalioControls.h"
#include "../../Book32_Core/MetalioAudio.h"
#endif

namespace {

// Laid out for 480 x 800; UX / UY place it on this screen and US scales
// fonts (Config.h BOOK32_UI_*: identity except on the Metalio).
constexpr int UX(int v) { return Ui::x(v); }
constexpr int UY(int v) { return Ui::y(v); }
constexpr int US(int v) { return Ui::s(v); }
constexpr int F_SMALL = US(FONT_SIZE_SMALL);
constexpr int F_BODY = US(FONT_SIZE_BODY);
constexpr int F_SUBTITLE = US(FONT_SIZE_SUBTITLE);
constexpr int F_TITLE = US(FONT_SIZE_TITLE);

constexpr int LIST_TOP = UY(165);
constexpr int LIST_ROW_HEIGHT = UY(72);
constexpr int NETWORKS_PER_PAGE = 7;
// Keyboard: four key rows, then Shift / Space / Delete, then Cancel / Connect.
constexpr int KEYBOARD_TOP = UY(165);
constexpr int KEY_HEIGHT = UY(68);
constexpr int KEY_GAP = UY(6);
constexpr int KEY_FUNCTION_TOP = UY(465), KEY_FUNCTION_H = UY(70);
constexpr int KEY_ACTION_TOP = UY(550), KEY_ACTION_H = UY(70);
constexpr int INPUT_TOP = UY(88), INPUT_H = UY(57);
constexpr int SETTINGS_TOP = UY(150);
constexpr int SETTINGS_ROW_HEIGHT = UY(82);
constexpr int SETTINGS_CARD_HEIGHT = UY(74);
// The Wi-Fi list's Rescan button, under the header on the right.
constexpr int RESCAN_TOP = AppHeader::height() + UY(8), RESCAN_H = UY(52);
#if defined(BOARD_METALIO_EINK4_PLUS)
constexpr int SETTINGS_HOME_ROWS = 8;  // row 6: Buttons, row 7: Bluetooth (gamepad and earbuds)
// Eight rows need the home list to start higher (its status line moves up too).
constexpr int HOME_TOP = UY(130), HOME_STATUS_Y = UY(112);
#elif BOOK32_HAS_GAMEPAD
constexpr int SETTINGS_HOME_ROWS = 7;  // row 6: gamepad
#else
constexpr int SETTINGS_HOME_ROWS = 6;  // no Bluetooth gamepad row
#endif
#if !defined(BOARD_METALIO_EINK4_PLUS)
constexpr int HOME_TOP = SETTINGS_TOP, HOME_STATUS_Y = UY(132);
#endif
#if defined(BOARD_METALIO_EINK4_PLUS)
constexpr int LIGHT_ROWS = 6;          // light, brightness, warmth, touch sound, game and music volume, vibration
constexpr int BLUETOOTH_ROWS = 2;      // gamepad, earbuds
constexpr int AUDIO_FIXED_ROWS = 3;    // find, remembered earbuds, forget; then found devices
// The - and + buttons at the right end of a stepper card.
constexpr int STEP_W = UX(64), STEP_GAP = UX(12);
constexpr int stepPlusX() { return BOOK32_UI_WIDTH - UX(20) - STEP_W; }
constexpr int stepMinusX() { return stepPlusX() - STEP_GAP - STEP_W; }
#endif
constexpr unsigned long CONNECT_TIMEOUT_MS = 20000;
// Reading Display rows: text size and footer, then PDF and comic options.
#if BOOK32_PARALLEL_EPD
constexpr int READER_DISPLAY_ROWS = 7;  // + page order, grayscale pages, zoomed view
#elif BOOK32_HAS_PAGE_BOOKS
constexpr int READER_DISPLAY_ROWS = 5;  // + page order
#else
constexpr int READER_DISPLAY_ROWS = 4;
#endif

String fittedText(FontMgr& fontMgr, const String& value, int width, int fontSize) {
    if (fontMgr.getTextWidth(value.c_str(), fontSize) <= width) return value;
    String clipped = value;
    while (clipped.length() > 1 &&
           fontMgr.getTextWidth((clipped + "...").c_str(), fontSize) > width) {
        clipped.remove(clipped.length() - 1);
    }
    return clipped + "...";
}

void drawCenteredButton(Book32Display& display, FontMgr& fontMgr, int x, int y,
                        int width, int height, const char* label, bool filled = false,
                        int fontSize = F_SMALL) {
    TouchFeedback::add(x, y, width, height);
    if (filled) display.fillRect(x, y, width, height, GxEPD_BLACK);
    else display.drawRect(x, y, width, height, GxEPD_BLACK);
    uint16_t color = filled ? GxEPD_WHITE : GxEPD_BLACK;
    int textWidth = fontMgr.getTextWidth(label, fontSize);
    int baseline = y + (height / 2) + (fontMgr.getTextHeight(fontSize) / 3);
    fontMgr.drawText(display, label, x + (width - textWidth) / 2, baseline, fontSize, color);
}

void drawSignalBars(Book32Display& display, int x, int y, int32_t rssi) {
    int bars = rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -75 ? 2 : 1;
    for (int i = 0; i < 4; ++i) {
        int height = 6 + (i * 6);
        if (i < bars) display.fillRect(x + (i * 8), y + 24 - height, 5, height, GxEPD_BLACK);
        else display.drawRect(x + (i * 8), y + 24 - height, 5, height, GxEPD_BLACK);
    }
}

void drawSettingCard(Book32Display& display, FontMgr& fontMgr, int y,
                     const char* label, const String& value, bool arrow = true) {
    display.drawRoundRect(UX(10), y, display.width() - UX(20), SETTINGS_CARD_HEIGHT, US(8), GxEPD_BLACK);
    TouchFeedback::add(UX(10), y, display.width() - UX(20), SETTINGS_CARD_HEIGHT, US(8));
    fontMgr.drawText(display, label, UX(25), y + UY(33), F_BODY, GxEPD_BLACK);
    String clipped = fittedText(fontMgr, value, display.width() - UX(50), F_SMALL);
    fontMgr.drawText(display, clipped.c_str(), UX(25), y + UY(65), F_SMALL, GxEPD_BLACK);
    if (arrow) fontMgr.drawTextRight(display, ">", display.width() - UX(25), y + UY(51), F_BODY, GxEPD_BLACK);
}

// The shared header (AppHeader.h): Home on Settings' own page, Back on the
// pages inside it.
void drawPageHeader(Book32Display& display, FontMgr&, const char* title, AppHeader::Kind kind) {
    AppHeader::draw(display, title, kind);
}

void drawPageStatus(Book32Display& display, FontMgr& fontMgr, const String& text, int y = UY(132)) {
    if (!text.length()) return;
    String status = fittedText(fontMgr, text, display.width() - UX(30), F_SMALL);
    fontMgr.drawTextCentered(display, status.c_str(), y, F_SMALL, GxEPD_BLACK);
}

// Row of a settings list at y, or -1 (the gaps between cards are not rows).
int settingsRowAt(uint16_t y) {
    if (y < SETTINGS_TOP) return -1;
    if ((y - SETTINGS_TOP) % SETTINGS_ROW_HEIGHT >= SETTINGS_CARD_HEIGHT) return -1;
    return (y - SETTINGS_TOP) / SETTINGS_ROW_HEIGHT;
}

// Settings home rows keep their numbers (0 Wi-Fi ... 7 Bluetooth); on the
// Metalio, Bluetooth is shown second, right under Wi-Fi.
int homeSlot(int row) {
#if defined(BOARD_METALIO_EINK4_PLUS)
    return row == 7 ? 1 : row >= 1 ? row + 1 : row;
#else
    return row;
#endif
}
int homeRowY(int row) { return HOME_TOP + SETTINGS_ROW_HEIGHT * homeSlot(row); }

// The home row at y (its number, not its place), or -1.
int homeRowAt(uint16_t y) {
    if (y < HOME_TOP) return -1;
    if ((y - HOME_TOP) % SETTINGS_ROW_HEIGHT >= SETTINGS_CARD_HEIGHT) return -1;
    const int slot = (y - HOME_TOP) / SETTINGS_ROW_HEIGHT;
    for (int row = 0; row < SETTINGS_HOME_ROWS; ++row)
        if (homeSlot(row) == slot) return row;
    return -1;
}

#if defined(BOARD_METALIO_EINK4_PLUS)
// A card with - and + buttons instead of the arrow.
void drawStepperCard(Book32Display& display, FontMgr& fontMgr, int y, const char* label, const String& value) {
    drawSettingCard(display, fontMgr, y, label, value, false);
    const int top = y + UY(10), h = SETTINGS_CARD_HEIGHT - UY(20);
    drawCenteredButton(display, fontMgr, stepMinusX(), top, STEP_W, h, "-", false, F_SUBTITLE);
    drawCenteredButton(display, fontMgr, stepPlusX(), top, STEP_W, h, "+", false, F_SUBTITLE);
}
// -1 for the - button, +1 for +, 0 elsewhere on the card.
int stepperAt(uint16_t x) {
    if (x >= stepMinusX() - STEP_GAP / 2 && x < stepMinusX() + STEP_W + STEP_GAP / 2) return -1;
    if (x >= stepPlusX() - STEP_GAP / 2) return 1;
    return 0;
}
#endif

// --- Pop-up lists (AppWifi::openPicker) ---------------------------------------
constexpr int SLEEP_TIMEOUT_CHOICES[] = {0, 1, 5, 10, 15, 30, 60};  // minutes; 0 = never
// A few reading sizes; the menu inside a book sets any size.
constexpr int READING_SIZE_CHOICES[] = {18, 24, 28, 32, 35, 40, 48, 56, 64, 72, 80};
constexpr SleepScreen SLEEP_SCREEN_CHOICES[] = {SleepScreen::COVER_AND_MESSAGE, SleepScreen::COVER_ONLY,
                                                SleepScreen::MESSAGE_ONLY};
#if BOOK32_PARALLEL_EPD && !defined(BOARD_METALIO_EINK4_PLUS)
constexpr int BRIGHTNESS_CHOICES[] = {10, 25, 50, 75, 100};
#endif

String sleepTimeoutLabel(int minutes) {
    return minutes == 0 ? String("Off") : String(minutes) + (minutes == 1 ? " minute" : " minutes");
}

struct PickerRect {
    int x, y, w, h;
    bool contains(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};
// The list's box, centred on the page: a title, the options (two columns
// when there are many), then Cancel.
struct PickerLayout {
    int cols, rows, pad, gap, optionW, optionH, top;
    PickerRect box;
    PickerLayout(int screenW, int screenH, int count) {
        cols = count > 7 ? 2 : 1;
        rows = (count + cols - 1) / cols;
        pad = UX(16);
        gap = UY(8);
        optionH = UY(58);
        const int titleH = UY(62);
        box.x = UX(20);
        box.w = screenW - UX(40);
        box.h = titleH + rows * (optionH + gap) + UY(8) + optionH + pad;
        box.y = std::max(AppHeader::height() + UY(8), (screenH - box.h) / 2);
        top = box.y + titleH;
        optionW = (box.w - 2 * pad - (cols - 1) * gap) / cols;
    }
    PickerRect option(int i) const {
        return {box.x + pad + (i % cols) * (optionW + gap), top + (i / cols) * (optionH + gap), optionW, optionH};
    }
    PickerRect cancel() const { return {box.x + pad, top + rows * (optionH + gap) + UY(8), box.w - 2 * pad, optionH}; }
};

void drawKeyRow(Book32Display& display, FontMgr& fontMgr, const char* keys,
                int y, bool uppercase) {
    int count = strlen(keys);
    if (count <= 0) return;
    int keyWidth = display.width() / count;
    char label[2] = {'\0', '\0'};
    for (int i = 0; i < count; ++i) {
        label[0] = uppercase && keys[i] >= 'a' && keys[i] <= 'z'
                       ? static_cast<char>(keys[i] - 'a' + 'A')
                       : keys[i];
        drawCenteredButton(display, fontMgr, i * keyWidth + 2, y,
                           keyWidth - 4, KEY_HEIGHT, label, false, F_BODY);
    }
}

char keyAt(const char* keys, uint16_t x, bool uppercase) {
    int count = strlen(keys);
    if (count <= 0) return 0;
    int index = min(count - 1, static_cast<int>(x) * count / SCREEN_WIDTH);
    char key = keys[index];
    if (uppercase && key >= 'a' && key <= 'z') key = static_cast<char>(key - 'a' + 'A');
    return key;
}

}  // namespace

void AppWifi::start() {
    _view = SETTINGS_HOME;
    _page = 0;
    _status = "";
    _connecting = false;
    _uppercase = false;
    _symbols = false;
    _showPassword = false;
    _picker = PICK_NONE;
    _needsRedraw = true;
    _fullRefresh = true;
    _passwordOnlyRedraw = false;
    InputMgr::getInstance().setCallback(std::bind(&AppWifi::handleInput, this, std::placeholders::_1));
    InputMgr::getInstance().setTouchCallback(std::bind(&AppWifi::handleTouch, this,
                                                       std::placeholders::_1, std::placeholders::_2));
    loadDeviceSettings();
}

void AppWifi::stop() {
    esp_wifi_scan_stop();
    WiFi.scanDelete();
    _scanning = false;
    if (_connecting) {
        WiFi.setAutoReconnect(false);
        WiFi.disconnect(false, true);
        _connecting = false;
    }
    InputMgr::getInstance().clearCallback();
    InputMgr::getInstance().clearTouchCallback();
}

void AppWifi::forceRedraw() {
    _fullRefresh = true;
    _passwordOnlyRedraw = false;
    _needsRedraw = true;
}

void AppWifi::returnToMenu() {
    AppMgr::getInstance().switchTo(0);
}

void AppWifi::handleInput(InputAction action) {
    if (_picker != PICK_NONE) {  // a key closes the list, nothing chosen
        if (action == INPUT_BACK || action == INPUT_SELECT) closePicker();
        return;
    }
    if (action == INPUT_BACK && _view == GAMEPAD) { closeGamepad(); return; }
#if defined(BOARD_METALIO_EINK4_PLUS)
    if (action == INPUT_BACK && _view == METALIO_AUDIO) { openBluetooth(); return; }
#endif
    if (action == INPUT_BACK && _view != SETTINGS_HOME) { showSettingsHome(); return; }
    if (action == INPUT_SELECT || action == INPUT_BACK) returnToMenu();
}

void AppWifi::loadDeviceSettings() {
    _sleepTimeoutMinutes = SLEEP_TIMEOUT_DEFAULT_MINUTES;
    _sleepMessage = SLEEP_MESSAGE_DEFAULT;
    _sleepScreen = SleepScreen::COVER_AND_MESSAGE;
    _fontSizePt = ReaderFontSize::defaultPx();
    _rotation = DisplayMgr::getInstance().getRotation();
    _showChapter = true;
    _showPageNumber = true;
    _showReadingPercentage = true;
    _mangaRightToLeft = false;
    _grayPages = true;
    _grayZoom = false;
    _soundEnabled = SoundMgr::getInstance().isEnabled();

    if (EbookFS.exists("/sleep_config.json")) {
        File file = EbookFS.open("/sleep_config.json", "r");
        if (file) {
            DynamicJsonDocument doc(512);
            if (!deserializeJson(doc, file)) {
                _sleepTimeoutMinutes = doc["sleepTimeout"] | SLEEP_TIMEOUT_DEFAULT_MINUTES;
                _sleepMessage = doc["sleepMessage"] | SLEEP_MESSAGE_DEFAULT;
                if (sleepMessageNeedsMigration(doc["configVersion"] | 1, _sleepMessage.c_str())) {
                    _sleepMessage = SLEEP_MESSAGE_DEFAULT;
                }
                _sleepScreen = sleepScreenFromName(doc["sleepScreen"] | "cover");
            }
            file.close();
        }
    }

    File readerFile;
    if (EbookFS.exists("/reader_config.json")) readerFile = EbookFS.open("/reader_config.json", "r");
    else if (SystemFS.exists("/reader_config.json")) readerFile = SystemFS.open("/reader_config.json", "r");
    if (readerFile) {
        DynamicJsonDocument doc(768);
        if (!deserializeJson(doc, readerFile)) {
            _fontSizePt = ReaderFontSize::fromConfig(doc);
            _showChapter = doc["showChapter"] | true;
            _showPageNumber = doc["showPageNumber"] | true;
            _showReadingPercentage = doc["showReadingPercentage"] | true;
            _mangaRightToLeft = doc["mangaRightToLeft"] | false;
            _grayPages = doc["grayPages"] | true;
            _grayZoom = doc["grayZoom"] | false;
        }
        readerFile.close();
    }
}

void AppWifi::showReaderDisplay(const String& status) {
    _view = READER_DISPLAY;
    _status = status;
    _fullRefresh = true;
    _passwordOnlyRedraw = false;
    _needsRedraw = true;
}

void AppWifi::showSleepScreen(const String& status) {
    _view = SLEEP_SCREEN;
    _status = status;
    _fullRefresh = true;
    _passwordOnlyRedraw = false;
    _needsRedraw = true;
}

void AppWifi::showSettingsHome(const String& status) {
    loadDeviceSettings();
    _view = SETTINGS_HOME;
    _status = status;
    _fullRefresh = true;
    _passwordOnlyRedraw = false;
    _needsRedraw = true;
}

void AppWifi::saveSleepSettings() {
    DynamicJsonDocument doc(512);
    doc["configVersion"] = SLEEP_CONFIG_VERSION;
    doc["sleepTimeout"] = _sleepTimeoutMinutes;
    doc["sleepMessage"] = _sleepMessage;
    doc["sleepScreen"] = sleepScreenName(_sleepScreen);
    File file = EbookFS.open("/sleep_config.json", FILE_WRITE);
    if (!file) {
        _status = "Could not save sleep settings";
        return;
    }
    serializeJson(doc, file);
    file.close();
    BatteryMgr::getInstance().loadSleepSettings();
    _status = "Sleep settings saved";
}

void AppWifi::saveReaderSettings() {
    // Start from the saved file so settings made in the web interface are kept.
    DynamicJsonDocument doc(768);
    File existing;
    if (EbookFS.exists("/reader_config.json")) existing = EbookFS.open("/reader_config.json", "r");
    else if (SystemFS.exists("/reader_config.json")) existing = SystemFS.open("/reader_config.json", "r");
    if (existing) {
        if (deserializeJson(doc, existing) || !doc.is<JsonObject>()) doc.clear();
        existing.close();
    }
    if (!doc.containsKey("refreshFrequency")) doc["refreshFrequency"] = READER_FULL_REFRESH_INTERVAL_DEFAULT;
    if (!doc.containsKey("fontFamily")) doc["fontFamily"] = READER_FONT_FAMILY_DEFAULT;
#if BOOK32_HAS_PAGE_BOOKS
    doc["mangaRightToLeft"] = _mangaRightToLeft;
#endif
#if BOOK32_PARALLEL_EPD
    doc["grayPages"] = _grayPages;
    doc["grayZoom"] = _grayZoom;
#endif
    doc["fontPx"] = _fontSizePt;
    doc["showChapter"] = _showChapter;
    doc["showPageNumber"] = _showPageNumber;
    doc["showReadingPercentage"] = _showReadingPercentage;
    File file = EbookFS.open("/reader_config.json", FILE_WRITE);
    if (!file) {
        _status = "Could not save reading display";
        return;
    }
    serializeJson(doc, file);
    file.close();
    for (auto* app : AppMgr::getInstance().getApps()) {
        if (strcmp(app->getName(), "eReader") == 0) {
            app->applyFontSize(_fontSizePt);
            break;
        }
    }
    _status = "Reading display saved";
}

void AppWifi::saveDisplayRotation() {
    DynamicJsonDocument doc(128);
    doc["rotation"] = _rotation;
    File file = EbookFS.open("/display_config.json", FILE_WRITE);
    if (!file) {
        _status = "Could not save orientation";
        return;
    }
    serializeJson(doc, file);
    file.close();
    DisplayMgr::getInstance().setRotation(_rotation);
    _status = "Orientation saved";
}

void AppWifi::startScan() {
    if (_connecting) return;
    _view = NETWORK_LIST;
    esp_wifi_scan_stop();
    WiFi.scanDelete();
    if (WiFi.status() != WL_CONNECTED) {
        // Stop a failed saved-credential loop before asking the radio to scan.
        WiFi.setAutoReconnect(false);
        WiFi.disconnect(false, true);
        delay(200);
    }
    GamepadMgr::wifiMode(WIFI_STA);
    _networks.clear();
    _page = 0;
    _status = "Scanning for Wi-Fi...";
    _scanning = WiFi.scanNetworks(true, false) == WIFI_SCAN_RUNNING;
    if (!_scanning) _status = "Could not start scan. Tap Rescan.";
    Serial.printf("Wi-Fi app scan %s\n", _scanning ? "started" : "failed to start");
    _fullRefresh = true;
    _passwordOnlyRedraw = false;
    _needsRedraw = true;
}

void AppWifi::finishScan(int count) {
    _networks.clear();
    for (int i = 0; i < count; ++i) {
        String ssid = WiFi.SSID(i);
        if (ssid.length() == 0) continue;
        int existing = -1;
        for (size_t j = 0; j < _networks.size(); ++j) {
            if (_networks[j].ssid == ssid) {
                existing = static_cast<int>(j);
                break;
            }
        }
        WifiNetworkEntry entry{ssid, WiFi.RSSI(i), static_cast<uint8_t>(WiFi.encryptionType(i))};
        if (existing < 0) _networks.push_back(entry);
        else if (entry.rssi > _networks[existing].rssi) _networks[existing] = entry;
    }
    std::sort(_networks.begin(), _networks.end(), [](const WifiNetworkEntry& a, const WifiNetworkEntry& b) {
        return a.rssi > b.rssi;
    });
    WiFi.scanDelete();
    _scanning = false;
    _status = _networks.empty() ? "No networks found" : "Tap a network to connect";
    Serial.printf("Wi-Fi app found %d unique networks\n", static_cast<int>(_networks.size()));
    _fullRefresh = true;
    _passwordOnlyRedraw = false;
    _needsRedraw = true;
}

void AppWifi::selectNetwork(int index) {
    if (index < 0 || index >= static_cast<int>(_networks.size())) return;
    SoundMgr::getInstance().beep();
    _selectedSsid = _networks[index].ssid;
    _selectedAuth = _networks[index].auth;
    _password = "";
    _status = "Enter the Wi-Fi password";
    _uppercase = false;
    _symbols = false;
    _showPassword = false;
    if (_selectedAuth == WIFI_AUTH_OPEN) {
        beginConnect();
        return;
    }
    _view = PASSWORD_KEYBOARD;
    _fullRefresh = true;
    _passwordOnlyRedraw = false;
    _needsRedraw = true;
}

void AppWifi::beginConnect() {
    _scanning = false;
    WiFi.scanDelete();
    GamepadMgr::wifiMode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, false);
    delay(100);
    if (_selectedAuth == WIFI_AUTH_OPEN) WiFi.begin(_selectedSsid.c_str());
    else WiFi.begin(_selectedSsid.c_str(), _password.c_str());
    _connecting = true;
    _connectStarted = millis();
    _status = String("Connecting to ") + _selectedSsid + "...";
    Serial.printf("Wi-Fi app connecting to %s\n", _selectedSsid.c_str());
    _fullRefresh = true;
    _passwordOnlyRedraw = false;
    _needsRedraw = true;
}

void AppWifi::appendKey(char key) {
    String& value = _view == MESSAGE_KEYBOARD ? _messageDraft : _password;
    size_t maxLength = _view == MESSAGE_KEYBOARD ? 80 : 63;
    if (!key || value.length() >= maxLength || _connecting) return;
    SoundMgr::getInstance().beep();
    value += key;
    if (_uppercase && key >= 'A' && key <= 'Z') {
        // Shift is one-shot, like a phone keyboard: the keys change back to
        // lower case, so redraw them too (a partial refresh, no flash).
        _uppercase = false;
        keyboardRedraw(false);
    } else {
        keyboardRedraw(true);
    }
}

// Every change while typing is a partial refresh: only the text box when
// just the text changed, else the whole keyboard without the full flash.
void AppWifi::keyboardRedraw(bool textOnly) {
    if (_needsRedraw) {  // a redraw is already due: keep it at least as large
        _passwordOnlyRedraw = _passwordOnlyRedraw && textOnly;
        return;
    }
    _fullRefresh = false;
    _passwordOnlyRedraw = textOnly;
    _needsRedraw = true;
}

void AppWifi::openPicker(Picker picker) {
    _pickerOptions.clear();
    _pickerCurrent = -1;
    if (picker == PICK_SLEEP_TIMEOUT) {
        _pickerTitle = "Sleep timeout";
        for (int minutes : SLEEP_TIMEOUT_CHOICES) {
            if (minutes == _sleepTimeoutMinutes) _pickerCurrent = _pickerOptions.size();
            _pickerOptions.push_back(sleepTimeoutLabel(minutes));
        }
    } else if (picker == PICK_SLEEP_SCREEN) {
        _pickerTitle = "While asleep, show";
        for (SleepScreen screen : SLEEP_SCREEN_CHOICES) {
            if (screen == _sleepScreen) _pickerCurrent = _pickerOptions.size();
            _pickerOptions.push_back(sleepScreenLabel(screen));
        }
    } else if (picker == PICK_READING_SIZE) {
        _pickerTitle = "Reading size";
        for (int px : READING_SIZE_CHOICES) {
            if (px == _fontSizePt) _pickerCurrent = _pickerOptions.size();
            _pickerOptions.push_back(String(px) + " px");
        }
    }
#if BOOK32_PARALLEL_EPD && !defined(BOARD_METALIO_EINK4_PLUS)
    else if (picker == PICK_BRIGHTNESS) {
        _pickerTitle = "Brightness";
        for (int percent : BRIGHTNESS_CHOICES) {
            if (percent == LilygoControls::instance().brightness()) _pickerCurrent = _pickerOptions.size();
            _pickerOptions.push_back(String(percent) + "%");
        }
    } else if (picker == PICK_FRONT_BUTTON || picker == PICK_SIDE_BUTTON) {
        const bool front = picker == PICK_FRONT_BUTTON;
        _pickerTitle = front ? "Front touch button" : "Side function button";
        _pickerCurrent = front ? LilygoControls::instance().frontAction() : LilygoControls::instance().sideAction();
        for (int action = 0; action < LilygoControls::ACTION_COUNT; ++action)
            _pickerOptions.push_back(LilygoControls::actionName(LilygoControls::Action(action)));
    }
#endif
    if (_pickerOptions.empty()) return;
    _picker = picker;
    _fullRefresh = false;
    _needsRedraw = true;
}

void AppWifi::closePicker() {
    _picker = PICK_NONE;
    _pickerOptions.clear();
    _fullRefresh = false;
    _needsRedraw = true;
}

void AppWifi::applyPick(int index) {
    if (_picker == PICK_SLEEP_TIMEOUT) {
        _sleepTimeoutMinutes = SLEEP_TIMEOUT_CHOICES[index];
        saveSleepSettings();
    } else if (_picker == PICK_SLEEP_SCREEN) {
        _sleepScreen = SLEEP_SCREEN_CHOICES[index];
        saveSleepSettings();
    } else if (_picker == PICK_READING_SIZE) {
        _fontSizePt = READING_SIZE_CHOICES[index];
        saveReaderSettings();
    }
#if BOOK32_PARALLEL_EPD && !defined(BOARD_METALIO_EINK4_PLUS)
    else {
        auto& controls = LilygoControls::instance();
        int brightness = controls.brightness(), front = controls.frontAction(), side = controls.sideAction();
        if (_picker == PICK_BRIGHTNESS) brightness = BRIGHTNESS_CHOICES[index];
        else if (_picker == PICK_FRONT_BUTTON) front = index;
        else side = index;
        _status = controls.save(brightness, front, side) ? "Saved" : "Could not save settings";
        controls.apply();
    }
#endif
}

void AppWifi::pickerTouch(uint16_t x, uint16_t y) {
    Book32Display& display = DisplayMgr::getInstance().getDisplay();
    const int count = _pickerOptions.size();
    const PickerLayout layout(display.width(), display.height(), count);
    for (int i = 0; i < count; ++i) {
        if (!layout.option(i).contains(x, y)) continue;
        SoundMgr::getInstance().beep();
        applyPick(i);
        closePicker();
        return;
    }
    // Cancel, or a tap beside the list, closes it; the list's own margins do nothing.
    if (!layout.cancel().contains(x, y) && layout.box.contains(x, y)) return;
    SoundMgr::getInstance().beep();
    closePicker();
}

void AppWifi::drawPicker() {
    if (_picker == PICK_NONE) return;
    Book32Display& display = DisplayMgr::getInstance().getDisplay();
    FontMgr& fontMgr = FontMgr::getInstance();
    const int count = _pickerOptions.size();
    const PickerLayout layout(display.width(), display.height(), count);
    const PickerRect& box = layout.box;
    // Only the list can be tapped while it is up: the page's buttons are under it.
    TouchFeedback::clear();
    const int halo = US(8), shadow = US(6), radius = US(10);
    display.fillRect(box.x - halo, box.y - halo, box.w + 2 * halo + shadow, box.h + 2 * halo + shadow, GxEPD_WHITE);
    display.fillRoundRect(box.x + shadow, box.y + shadow, box.w, box.h, radius, GxEPD_BLACK);
    display.fillRoundRect(box.x, box.y, box.w, box.h, radius, GxEPD_WHITE);
    for (int i = 0; i < 3; ++i)
        display.drawRoundRect(box.x + i, box.y + i, box.w - 2 * i, box.h - 2 * i, radius, GxEPD_BLACK);
    fontMgr.drawText(display, _pickerTitle.c_str(), box.x + layout.pad, box.y + UY(42), F_BODY, GxEPD_BLACK);
    for (int i = 0; i < count; ++i) {
        const PickerRect o = layout.option(i);
        // The value set now is the black one.
        drawCenteredButton(display, fontMgr, o.x, o.y, o.w, o.h, _pickerOptions[i].c_str(), i == _pickerCurrent, F_BODY);
    }
    const PickerRect c = layout.cancel();
    drawCenteredButton(display, fontMgr, c.x, c.y, c.w, c.h, "Cancel", false, F_BODY);
}

void AppWifi::handleTouch(uint16_t x, uint16_t y) {
    if (_picker != PICK_NONE) {
        pickerTouch(x, y);
        return;
    }
#if defined(BOARD_METALIO_EINK4_PLUS)
    if (_view == LIGHT_BUTTONS || _view == METALIO_KEYS || _view == METALIO_KEY_PICK || _view == METALIO_AUDIO ||
        _view == BLUETOOTH) {
        metalioTouch(x, y);
        return;
    }
#elif BOOK32_PARALLEL_EPD
    if (_view == LIGHT_BUTTONS) {
        if (AppHeader::hit(x, y)) { showSettingsHome(); return; }
        const int row = settingsRowAt(y);
        if (row < 0 || row > 3) return;
        if (row < 3) {
            openPicker(row == 0 ? PICK_BRIGHTNESS : row == 1 ? PICK_FRONT_BUTTON : PICK_SIDE_BUTTON);
            return;
        }
        auto& display = DisplayMgr::getInstance().getDisplay();
        display.setFrontlight(!display.frontlightOn());
        _status = display.frontlightOn() ? "Light on" : "Light off";
        _fullRefresh = false; _needsRedraw = true;
        return;
    }
#endif
    if (_view == SETTINGS_HOME) {
        if (AppHeader::hit(x, y)) {
            SoundMgr::getInstance().beep();
            returnToMenu();
            return;
        }
        const int row = homeRowAt(y);
        if (row < 0 || row >= SETTINGS_HOME_ROWS) return;
#if defined(BOARD_METALIO_EINK4_PLUS)
        if (row == 7) {
            SoundMgr::getInstance().beep();
            openBluetooth();
            return;
        }
#endif
        if (row == 6) {
            SoundMgr::getInstance().beep();
#if defined(BOARD_METALIO_EINK4_PLUS)
            _view = METALIO_KEYS;
            _status = "";
            _fullRefresh = true;
            _needsRedraw = true;
            return;
#endif
            openGamepad();
            return;
        }

        if (row == 0) {
            SoundMgr::getInstance().beep();
            startScan();
        } else if (row == 1) {
            SoundMgr::getInstance().beep();
            openPicker(PICK_SLEEP_TIMEOUT);
        } else if (row == 2) {
            SoundMgr::getInstance().beep();
            showSleepScreen();
        } else if (row == 3) {
            SoundMgr::getInstance().beep();
            showReaderDisplay();
        } else if (row == 4) {
#if BOOK32_PARALLEL_EPD
            SoundMgr::getInstance().beep();
            _view = LIGHT_BUTTONS;
#if defined(BOARD_METALIO_EINK4_PLUS)
            _status = "Use - and + to adjust; tap others to change";
#else
            _status = "";
#endif
#else
            if (_soundEnabled) {
                SoundMgr::getInstance().beep();
                SoundMgr::getInstance().setEnabled(false);
            } else {
                SoundMgr::getInstance().setEnabled(true);
                SoundMgr::getInstance().beep();
            }
            _soundEnabled = SoundMgr::getInstance().isEnabled();
            _status = _soundEnabled ? "Touch sounds on" : "Touch sounds off";
#endif
            _fullRefresh = true;
            _needsRedraw = true;
        } else if (row == 5) {
            SoundMgr::getInstance().beep();
            _rotation = _rotation == 3 ? 1 : 3;
            saveDisplayRotation();
            _fullRefresh = true;
            _needsRedraw = true;
        }
        return;
    }

    if (_view == GAMEPAD) {
        if (AppHeader::hit(x, y)) {
            SoundMgr::getInstance().beep();
            closeGamepad();
            return;
        }
        const int row = settingsRowAt(y);
        if (row < 0) return;
        gamepadTouch(row);
        return;
    }

    if (_view == SLEEP_SCREEN) {
        if (AppHeader::hit(x, y)) {
            SoundMgr::getInstance().beep();
            showSettingsHome();
            return;
        }
        const int row = settingsRowAt(y);
        if (row < 0 || row > 1) return;
        SoundMgr::getInstance().beep();
        if (row == 0) {
            openPicker(PICK_SLEEP_SCREEN);
        } else {
            _messageDraft = _sleepMessage;
            _uppercase = false;
            _symbols = false;
            _view = MESSAGE_KEYBOARD;
            _status = "Type the message shown during sleep";
            _fullRefresh = true;
            _passwordOnlyRedraw = false;
            _needsRedraw = true;
        }
        return;
    }

    if (_view == READER_DISPLAY) {
        if (AppHeader::hit(x, y)) {
            SoundMgr::getInstance().beep();
            showSettingsHome();
            return;
        }
        const int row = settingsRowAt(y);
        if (row < 0 || row >= READER_DISPLAY_ROWS) return;
        SoundMgr::getInstance().beep();

        if (row == 0) {
            openPicker(PICK_READING_SIZE);
            return;
        } else if (row == 1) {
            _showChapter = !_showChapter;
        } else if (row == 2) {
            _showPageNumber = !_showPageNumber;
        } else if (row == 3) {
            _showReadingPercentage = !_showReadingPercentage;
        } else if (row == 4) {
            _mangaRightToLeft = !_mangaRightToLeft;
        } else if (row == 5) {
            _grayPages = !_grayPages;
        } else {
            _grayZoom = !_grayZoom;
        }
        saveReaderSettings();
        _fullRefresh = true;
        _needsRedraw = true;
        return;
    }

    if (_view == NETWORK_LIST) {
        if (_connecting) return;
        if (AppHeader::hit(x, y)) {
            SoundMgr::getInstance().beep();
            showSettingsHome();
            return;
        }
        if (y >= RESCAN_TOP && y < RESCAN_TOP + RESCAN_H && x >= SCREEN_WIDTH / 2) {
            SoundMgr::getInstance().beep();
            startScan();
            return;
        }
        if (y >= LIST_TOP && y < LIST_TOP + NETWORKS_PER_PAGE * LIST_ROW_HEIGHT) {
            int row = (y - LIST_TOP) / LIST_ROW_HEIGHT;
            selectNetwork((_page * NETWORKS_PER_PAGE) + row);
            return;
        }
        if (y >= UY(700)) {
            int pageCount = max(1, (static_cast<int>(_networks.size()) + NETWORKS_PER_PAGE - 1) / NETWORKS_PER_PAGE);
            if (x < SCREEN_WIDTH / 2 && _page > 0) --_page;
            else if (x >= SCREEN_WIDTH / 2 && _page + 1 < pageCount) ++_page;
            else return;
            SoundMgr::getInstance().beep();
            _fullRefresh = false;
            _needsRedraw = true;
        }
        return;
    }

    if (_view == CONNECTION_RESULT) {
        if (y >= UY(640)) {
            SoundMgr::getInstance().beep();
            showSettingsHome();
        }
        return;
    }

    if (_view == PASSWORD_KEYBOARD && y >= INPUT_TOP && y < INPUT_TOP + INPUT_H && x >= UX(355)) {
        SoundMgr::getInstance().beep();
        _showPassword = !_showPassword;
        keyboardRedraw(true);  // the button sits in the text box's strip
        return;
    }
    if (_connecting) return;

    const char* letterRows[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
    const char* symbolRows[] = {"1234567890", "!@#$%^&*()", "-_=+[]{}\\|", "`~;:'\",.<>/?"};
    for (int row = 0; row < 4; ++row) {
        int rowY = KEYBOARD_TOP + row * (KEY_HEIGHT + KEY_GAP);
        if (y >= rowY && y < rowY + KEY_HEIGHT) {
            const char* keys = _symbols ? symbolRows[row] : letterRows[row];
            appendKey(keyAt(keys, x, !_symbols && _uppercase));
            return;
        }
    }

    if (y >= KEY_FUNCTION_TOP && y < KEY_FUNCTION_TOP + KEY_FUNCTION_H) {
        String& value = _view == MESSAGE_KEYBOARD ? _messageDraft : _password;
        if (x < UX(90)) {
            SoundMgr::getInstance().beep();
            _symbols = !_symbols;
            keyboardRedraw(false);
        } else if (x < UX(180)) {
            SoundMgr::getInstance().beep();
            if (!_symbols) _uppercase = !_uppercase;
            keyboardRedraw(false);
        } else if (x < UX(360)) {
            appendKey(' ');
        } else if (value.length() > 0) {
            SoundMgr::getInstance().beep();
            value.remove(value.length() - 1);
            keyboardRedraw(true);
        }
        return;
    }

    if (y >= KEY_ACTION_TOP && y < KEY_ACTION_TOP + KEY_ACTION_H) {
        if (x < UX(150)) {
            SoundMgr::getInstance().beep();
            if (_view == MESSAGE_KEYBOARD) showSettingsHome();
            else {
                _view = NETWORK_LIST;
                _status = "Tap a network to connect";
                _fullRefresh = true;
                _passwordOnlyRedraw = false;
                _needsRedraw = true;
            }
        } else if (x < UX(270)) {
            SoundMgr::getInstance().beep();
            if (_view == MESSAGE_KEYBOARD) _messageDraft = "";
            else _password = "";
            keyboardRedraw(true);
        } else if (_view == MESSAGE_KEYBOARD) {
            SoundMgr::getInstance().beep();
            _sleepMessage = _messageDraft;
            saveSleepSettings();
            showSleepScreen("Sleep message saved");
        } else {
            SoundMgr::getInstance().beep();
            beginConnect();
        }
    }
}

#if defined(BOARD_METALIO_EINK4_PLUS)
namespace {
// Where each key is, as the stock firmware's sleep screen shows them (drawn
// for the 684 x 1216 glass, here on the 668 x 1200 canvas): tabs on the right
// edge beside BOOT, volume up, volume down and power, and along the bottom
// edge above the round key and the two bars.
struct KeySpot { int key, x, y, w, h; bool bottom; };
constexpr KeySpot KEY_SPOTS[] = {
    {MetalioControls::KEY_BOOT, 515, 215, 153, 146, false},
    {MetalioControls::KEY_VOLUME_UP, 515, 412, 153, 147, false},
    {MetalioControls::KEY_VOLUME_DOWN, 515, 623, 153, 146, false},
    {MetalioControls::KEY_POWER, 515, 806, 153, 146, false},
    {MetalioControls::KEY_ROUND, 0, 1097, 117, 103, true},
    {MetalioControls::KEY_LEFT_BAR, 354, 1097, 141, 103, true},
    {MetalioControls::KEY_RIGHT_BAR, 526, 1097, 142, 103, true},
};
constexpr int PICK_TOP = 225, PICK_PITCH = 134, PICK_H = 118;  // 7 rows of 2 actions
// What the Bluetooth page shows: redrawn only when this changes (not on every
// gamepad reconnect attempt).
String bluetoothSignature() {
    String sig;
#if BOOK32_HAS_GAMEPAD
    GamepadMgr& pad = GamepadMgr::getInstance();
    sig = pad.savedAddress() + (pad.state() == GamepadMgr::CONNECTED ? "+" : "-");
#endif
    return sig + MetalioAudio::earbudsName() + MetalioAudio::earbudsConnected() + MetalioAudio::hasEarbuds();
}

// Text in a given GFX font, aligned on x: -1 left, 0 centered, 1 right.
void drawFontText(Book32Display& d, const char* text, int x, int baseline, const GFXfont* font,
                  uint16_t color, int align) {
    d.setFont(font);
    int16_t x1, y1;
    uint16_t w, h;
    d.getTextBounds(text, 0, 0, &x1, &y1, &w, &h);
    const int left = align < 0 ? x : align == 0 ? x - int(w) / 2 : x - int(w);
    d.setTextColor(color);
    d.setCursor(left - x1, baseline);
    d.print(text);
}

int fontTextWidth(Book32Display& d, const char* text, const GFXfont* font) {
    d.setFont(font);
    int16_t x1, y1;
    uint16_t w, h;
    d.getTextBounds(text, 0, 0, &x1, &y1, &w, &h);
    return w;
}

// The key at a tap on the layout, or -1.
int keySpotAt(uint16_t x, uint16_t y) {
    if (y >= 1030) return x < 230 ? MetalioControls::KEY_ROUND : x < 300 ? -1
                        : x < 511 ? MetalioControls::KEY_LEFT_BAR : MetalioControls::KEY_RIGHT_BAR;
    if (x < 230) return -1;
    for (const KeySpot& spot : KEY_SPOTS)
        if (!spot.bottom && y + 25 >= spot.y && y < spot.y + spot.h + 25) return spot.key;
    return -1;
}
}  // namespace

void AppWifi::metalioTouch(uint16_t x, uint16_t y) {
    auto& controls = MetalioControls::instance();
    if (AppHeader::hit(x, y)) {
        SoundMgr::getInstance().beep();
        if (_view == METALIO_AUDIO) {
            openBluetooth();
        } else if (_view == METALIO_KEY_PICK) {
            _view = METALIO_KEYS;
            _status = "";
            _fullRefresh = false;
            _needsRedraw = true;
        } else {
            showSettingsHome();
        }
        return;
    }
    if (_view == METALIO_AUDIO) {
        const int row = settingsRowAt(y);
        if (row >= 0) metalioAudioTouch(row);
        return;
    }
    if (_view == BLUETOOTH) {
        const int row = settingsRowAt(y);
        if (row < 0 || row >= BLUETOOTH_ROWS) return;
        SoundMgr::getInstance().beep();
#if BOOK32_HAS_GAMEPAD
        if (row == 0) { openGamepad(); return; }
#endif
        if (row == 1) {
            _view = METALIO_AUDIO;
            _status = "";
            _fullRefresh = false;
            _needsRedraw = true;
        }
        return;
    }
    MetalioControls::Settings s = controls.settings();
    auto& display = DisplayMgr::getInstance().getDisplay();
    int heard = -1;      // a volume just set, to play a click at
    bool felt = false;   // the vibration was changed
    if (_view == METALIO_KEYS) {
        // The layout: a tap beside a key opens its choices.
        const int key = keySpotAt(x, y);
        if (key < 0) return;
        SoundMgr::getInstance().beep();
        _pickKey = key;
        _view = METALIO_KEY_PICK;
        _fullRefresh = false;
        _needsRedraw = true;
        return;
    }
    if (_view == METALIO_KEY_PICK) {
        if (y < PICK_TOP || (y - PICK_TOP) % PICK_PITCH >= PICK_H) return;
        const int action = (y - PICK_TOP) / PICK_PITCH * 2 + (x >= SCREEN_WIDTH / 2 ? 1 : 0);
        if (action >= MetalioControls::ACTION_COUNT) return;
        s.keys[_pickKey] = action;
        _status = String(MetalioControls::keyName(_pickKey)) + ": " + MetalioControls::actionName(action);
        _view = METALIO_KEYS;
    } else {
        const int row = settingsRowAt(y);
        if (row < 0) return;
        if (row >= LIGHT_ROWS) return;
        const int step = stepperAt(x);
        if (row == 0) {
            display.setFrontlight(!display.frontlightOn());
            _status = display.frontlightOn() ? "Light on" : "Light off";
        } else if (row == 1) {
            if (!step) return;
            s.brightness = constrain(int(s.brightness) + step * 10, 10, 100);
            if (!display.frontlightOn()) display.setFrontlight(true);
            _status = "Brightness " + String(s.brightness) + "%";
        } else if (row == 2) {
            if (!step) return;
            s.warmth = constrain(int(s.warmth) + step * 10, 0, 100);
            if (!display.frontlightOn()) display.setFrontlight(true);
            _status = "Warmth " + String(s.warmth) + "%";
        } else if (row == 3) {
            if (!step) return;
            s.touchVolume = constrain(int(s.touchVolume) + step * 20, 0, 100);
            _status = s.touchVolume ? "Touch sound " + String(s.touchVolume) + "%" : String("Touch sound off");
            heard = s.touchVolume;
        } else if (row == 4) {
            if (!step) return;
            s.volume = constrain(int(s.volume) + step * 10, 0, 100);
            _status = s.volume ? "Games and music " + String(s.volume) + "%" : String("Games and music off");
            heard = s.volume;
        } else {
            if (!step) return;
            s.vibrate = constrain(int(s.vibrate) + step, 0, MetalioControls::VIBRATE_COUNT - 1);
            _status = s.vibrate ? "Vibration: " + String(MetalioControls::vibrationName(s.vibrate))
                                : String("No vibration");
            felt = true;
        }
    }
    if (!controls.save(s)) _status = "Could not save settings";
    controls.apply();
    // The tap made its sound already, as the setting was: now as it is set.
    if (heard >= 0) controls.click(heard);
    else if (felt) controls.feedback();
    _fullRefresh = false;
    _needsRedraw = true;
}

String AppWifi::metalioAudioSignature() {
    return MetalioAudio::bluetoothStatus() + MetalioAudio::earbudsConnected() + MetalioAudio::scanning() +
           MetalioAudio::hasEarbuds() + String(MetalioAudio::devicesRevision());
}

void AppWifi::drawMetalioAudio() {
    auto& d = DisplayMgr::getInstance().getDisplay();
    auto& font = FontMgr::getInstance();
    _audioSignature = metalioAudioSignature();
    if (_fullRefresh) d.setFullWindow(); else d.setPartialWindow(0, 0, d.width(), d.height());
    _fullRefresh = false;
    const bool connected = MetalioAudio::earbudsConnected(), remembered = MetalioAudio::hasEarbuds();
    _audioAddresses.clear();
    _audioNames.clear();
    const int fit = (d.height() - SETTINGS_TOP) / SETTINGS_ROW_HEIGHT - AUDIO_FIXED_ROWS;
    for (size_t i = 0; i < MetalioAudio::deviceCount() && int(_audioAddresses.size()) < fit; ++i) {
        String address, name;
        if (!MetalioAudio::device(i, address, name)) break;
        _audioAddresses.push_back(address);
        _audioNames.push_back(name);
    }
    d.firstPage();
    do {
        d.fillScreen(GxEPD_WHITE);
        drawPageHeader(d, font, "Earbuds or Speaker", AppHeader::BACK);
        drawPageStatus(d, font, _status.length() ? _status : MetalioAudio::bluetoothStatus());
        int row = 0;
        drawSettingCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row++, "Find earbuds or speaker",
                        MetalioAudio::scanning() ? "Searching... put them in pairing mode"
                                                 : "Tap to search (about 10 seconds)", false);
        drawSettingCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row++,
                        remembered ? MetalioAudio::earbudsName().c_str() : "No earbuds paired",
                        connected ? "Connected - sound plays here"
                        : remembered ? "Not connected - tap to connect" : "Sound plays on the speaker", false);
        if (remembered)
            drawSettingCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row, "Forget earbuds",
                            "Back to the speaker", false);
        row = AUDIO_FIXED_ROWS;
        for (size_t i = 0; i < _audioAddresses.size(); ++i)
            drawSettingCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row++,
                            (_audioNames[i].length() ? _audioNames[i] : _audioAddresses[i]).c_str(),
                            "Tap to connect", true);
    } while (d.nextPage());
}

void AppWifi::openBluetooth() {
    _view = BLUETOOTH;
    _status = "";
    _fullRefresh = true;
    _needsRedraw = true;
}

// One place for both kinds of Bluetooth device: the gamepad (the ESP32's own
// Bluetooth LE) and earbuds or a speaker (the audio chip's Bluetooth).
void AppWifi::drawBluetooth() {
    auto& d = DisplayMgr::getInstance().getDisplay();
    auto& font = FontMgr::getInstance();
    _bluetoothSignature = bluetoothSignature();
    if (_fullRefresh) d.setFullWindow(); else d.setPartialWindow(0, 0, d.width(), d.height());
    _fullRefresh = false;
#if BOOK32_HAS_GAMEPAD
    GamepadMgr& pad = GamepadMgr::getInstance();
    const String padValue = !pad.hasSaved() ? String("None paired - tap to pair")
                            : (pad.savedName().length() ? pad.savedName() : pad.savedAddress()) + " - " +
                                  (pad.state() == GamepadMgr::CONNECTED ? "connected" : "not connected");
#else
    const String padValue = "Not available";
#endif
    const String audioValue = !MetalioAudio::hasEarbuds() ? String("None paired - tap to pair")
                              : MetalioAudio::earbudsName() + " - " +
                                    (MetalioAudio::earbudsConnected() ? "connected" : "not connected");
    d.firstPage();
    do {
        d.fillScreen(GxEPD_WHITE);
        drawPageHeader(d, font, "Bluetooth", AppHeader::BACK);
        drawPageStatus(d, font, _status.length() ? _status : String("Tap a device type to pair or manage it"));
        drawSettingCard(d, font, SETTINGS_TOP, "Gamepad", padValue);
        drawSettingCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT, "Earbuds or speaker", audioValue);
        font.drawTextCentered(d, "Sound goes to the earbuds while they're connected,",
                              SETTINGS_TOP + SETTINGS_ROW_HEIGHT * BLUETOOTH_ROWS + UY(30), F_SMALL, GxEPD_BLACK);
        font.drawTextCentered(d, "otherwise to the speaker",
                              SETTINGS_TOP + SETTINGS_ROW_HEIGHT * BLUETOOTH_ROWS + UY(56), F_SMALL, GxEPD_BLACK);
    } while (d.nextPage());
}

void AppWifi::metalioAudioTouch(int row) {
    if (row == 0) {
        if (MetalioAudio::scanning()) return;
        if (MetalioAudio::earbudsConnected()) { _status = "Forget the earbuds to pair others"; }
        else { _status = ""; MetalioAudio::scanEarbuds(); }
    } else if (row == 1) {
        if (!MetalioAudio::hasEarbuds() || MetalioAudio::earbudsConnected()) return;
        _status = "";
        MetalioAudio::reconnectEarbuds();
    } else if (row == 2) {
        if (!MetalioAudio::hasEarbuds()) return;
        _status = "";
        MetalioAudio::forgetEarbuds();
    } else {
        const size_t i = row - AUDIO_FIXED_ROWS;
        if (i >= _audioAddresses.size()) return;
        _status = "";
        MetalioAudio::connectEarbuds(_audioAddresses[i], _audioNames[i]);
    }
    SoundMgr::getInstance().beep();
    _fullRefresh = false;
    _needsRedraw = true;
}
#endif

void AppWifi::update() {
    unsigned long now = millis();
    if (now - _lastPoll < 250) return;
    _lastPoll = now;

    // The gamepad page follows scanning and connecting as they happen.
    if (_view == GAMEPAD && !_needsRedraw) {
        GamepadMgr& pad = GamepadMgr::getInstance();
        String signature = String(pad.stateName()) + pad.savedAddress() + pad.battery();
        for (const GamepadMgr::Found& f : pad.found()) signature += f.address + f.name;
        if (signature != _padSignature) _needsRedraw = true;
    }
#if defined(BOARD_METALIO_EINK4_PLUS)
    if (_view == METALIO_AUDIO && !_needsRedraw && metalioAudioSignature() != _audioSignature) {
        _fullRefresh = false;
        _needsRedraw = true;
    }
#endif
#if defined(BOARD_METALIO_EINK4_PLUS)
    if (_view == BLUETOOTH && !_needsRedraw && bluetoothSignature() != _bluetoothSignature) {
        _fullRefresh = false;
        _needsRedraw = true;
    }
#endif

    if (_scanning) {
        int result = WiFi.scanComplete();
        if (result >= 0) finishScan(result);
        else if (result == WIFI_SCAN_FAILED) {
            _scanning = false;
            _status = "Scan failed. Tap Rescan.";
            _fullRefresh = true;
            _needsRedraw = true;
        }
    }

    if (_connecting) {
        if (WiFi.status() == WL_CONNECTED) {
            _connecting = false;
            _view = CONNECTION_RESULT;
            _status = String("Connected to ") + WiFi.SSID();
            WiFi.setAutoReconnect(true);
            WebMgr::getInstance().init();
            Serial.printf("Wi-Fi app connected to %s at %s\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
            _fullRefresh = true;
            _needsRedraw = true;
        } else if (now - _connectStarted >= CONNECT_TIMEOUT_MS) {
            _connecting = false;
            WiFi.setAutoReconnect(false);
            WiFi.disconnect(false, true);
            _status = "Could not connect. Check the password.";
            Serial.println("Wi-Fi app connection timed out; failed credentials cleared");
            _fullRefresh = true;
            _needsRedraw = true;
        }
    }
}

void AppWifi::draw() {
    if (!_needsRedraw) return;
    _needsRedraw = false;
    if (_view == SETTINGS_HOME) drawSettingsHome();
    else if (_view == READER_DISPLAY) drawReaderDisplay();
    else if (_view == SLEEP_SCREEN) drawSleepScreen();
    else if (_view == LIGHT_BUTTONS) drawLightButtons();
#if defined(BOARD_METALIO_EINK4_PLUS)
    else if (_view == METALIO_KEYS) drawMetalioKeys();
    else if (_view == METALIO_KEY_PICK) drawMetalioKeyPick();
    else if (_view == BLUETOOTH) drawBluetooth();
    else if (_view == METALIO_AUDIO) drawMetalioAudio();
#endif
    else if (_view == GAMEPAD) drawGamepad();
    else if (_view == NETWORK_LIST) drawNetworkList();
    else if (_view == PASSWORD_KEYBOARD || _view == MESSAGE_KEYBOARD) drawKeyboard();
    else drawConnectionResult();
}

void AppWifi::drawSettingsHome() {
    Book32Display& display = DisplayMgr::getInstance().getDisplay();
    FontMgr& fontMgr = FontMgr::getInstance();
    if (_fullRefresh) display.setFullWindow();
    else display.setPartialWindow(0, 0, display.width(), display.height());
    _fullRefresh = false;

    String wifiValue = WiFi.status() == WL_CONNECTED
                           ? String("Connected: ") + WiFi.SSID()
                           : "Choose a wireless network";
    String timeoutValue = sleepTimeoutLabel(_sleepTimeoutMinutes);
    String fontValue = String(_fontSizePt) + " px";
    int footerItems = (_showChapter ? 1 : 0) + (_showPageNumber ? 1 : 0) +
                      (_showReadingPercentage ? 1 : 0);
    String readerDisplayValue = fontValue + " text, " + String(footerItems) + "/3 footer items";
    String rotationValue = _rotation == 3 ? "Buttons on right" : "Buttons on left";

    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        // Home is the app menu, or the bookshelf when no app is installed.
        // Home: the app menu, or the bookshelf when no app is installed.
        drawPageHeader(display, fontMgr, "Settings", AppHeader::HOME);
        drawPageStatus(display, fontMgr, _status, HOME_STATUS_Y);

        drawSettingCard(display, fontMgr, homeRowY(0),
                        "Wi-Fi", wifiValue);
        drawSettingCard(display, fontMgr, homeRowY(1),
                        "Sleep timeout", timeoutValue);
        drawSettingCard(display, fontMgr, homeRowY(2),
                        "Sleep screen", _sleepScreen == SleepScreen::COVER_ONLY ? String("Book cover only") :
                                        _sleepScreen == SleepScreen::COVER_AND_MESSAGE ? String("Book cover and message") :
                                        _sleepMessage.length() ? String("Message: " + _sleepMessage) : String("Blank screen"));
        drawSettingCard(display, fontMgr, homeRowY(3),
                        "Reading display", readerDisplayValue);
        drawSettingCard(display, fontMgr, homeRowY(4),
#if defined(BOARD_METALIO_EINK4_PLUS)
                        "Light & sound", "Brightness, warmth, volumes, vibration");
#elif BOOK32_PARALLEL_EPD
                        "Light & buttons", "Brightness and button actions");
#else
                        "Touch sounds", _soundEnabled ? "On" : "Off");
#endif
        drawSettingCard(display, fontMgr, homeRowY(5),
                        "Orientation", rotationValue);
#if defined(BOARD_METALIO_EINK4_PLUS)
        drawSettingCard(display, fontMgr, homeRowY(6), "Buttons",
                        "Choose what each of the 7 keys does");
        {
#if BOOK32_HAS_GAMEPAD
            GamepadMgr& pad = GamepadMgr::getInstance();
            String value = pad.hasSaved() ? String("Gamepad ") + (pad.state() == GamepadMgr::CONNECTED ? "on" : "off")
                                          : String("No gamepad");
#else
            String value;
#endif
            value += String(value.length() ? ", " : "") +
                     (MetalioAudio::earbudsConnected() ? "earbuds on" : MetalioAudio::hasEarbuds() ? "earbuds off" : "no earbuds");
            drawSettingCard(display, fontMgr, homeRowY(7), "Bluetooth", value);
        }
#elif BOOK32_HAS_GAMEPAD
        {
            GamepadMgr& pad = GamepadMgr::getInstance();
            String padValue = !pad.hasSaved() ? String("None paired - tap to pair")
                              : (pad.savedName().length() ? pad.savedName() : pad.savedAddress()) + " - " +
                                    pad.stateName();
            drawSettingCard(display, fontMgr, homeRowY(6), "Bluetooth gamepad", padValue);
        }
#endif
#if !defined(BOARD_METALIO_EINK4_PLUS)  // no room under eight rows
        fontMgr.drawTextCentered(display, "Tap a setting to change it", UY(760), F_SMALL, GxEPD_BLACK);
#endif
        drawPicker();
    } while (display.nextPage());
}

void AppWifi::drawLightButtons() {
#if defined(BOARD_METALIO_EINK4_PLUS)
    auto& d = DisplayMgr::getInstance().getDisplay();
    auto& font = FontMgr::getInstance();
    const MetalioControls::Settings s = MetalioControls::instance().settings();
    if (_fullRefresh) d.setFullWindow(); else d.setPartialWindow(0, 0, d.width(), d.height());
    _fullRefresh = false;
    const String warmth = s.warmth <= 20 ? "Cool" : s.warmth >= 80 ? "Warm" : s.warmth == 50 ? "Neutral" :
                          s.warmth < 50 ? "Cooler" : "Warmer";
    d.firstPage();
    do {
        d.fillScreen(GxEPD_WHITE);
        drawPageHeader(d, font, "Light & Sound", AppHeader::BACK);
        drawPageStatus(d, font, _status);
        int row = 0;
        drawSettingCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row++, "Front light",
                        d.frontlightOn() ? "On - tap to turn off" : "Off - tap to turn on", false);
        drawStepperCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row++, "Brightness", String(s.brightness) + "%");
        drawStepperCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row++, "Warmth",
                        warmth + " (" + String(s.warmth) + "%)");
        drawStepperCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row++, "Touch sound",
                        s.touchVolume ? String(s.touchVolume) + "%" : String("Off"));
        drawStepperCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row++, "Game & music volume",
                        s.volume ? String(s.volume) + "% - also the volume keys" : String("Off"));
        drawStepperCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row++, "Vibrate on touch",
                        MetalioControls::vibrationName(s.vibrate));
        font.drawTextCentered(d, "Page turns stay silent", SETTINGS_TOP + SETTINGS_ROW_HEIGHT * LIGHT_ROWS + UY(30), F_SMALL, GxEPD_BLACK);
    } while (d.nextPage());
#elif BOOK32_PARALLEL_EPD
    auto& d = DisplayMgr::getInstance().getDisplay();
    auto& font = FontMgr::getInstance();
    auto& controls = LilygoControls::instance();
    if (_fullRefresh) d.setFullWindow(); else d.setPartialWindow(0, 0, d.width(), d.height());
    _fullRefresh = false;
    d.firstPage();
    do {
        d.fillScreen(GxEPD_WHITE);
        drawPageHeader(d, font, "Light & Buttons", AppHeader::BACK);
        font.drawTextCentered(d, _status.c_str(), UY(132), F_SMALL, GxEPD_BLACK);
        drawSettingCard(d, font, SETTINGS_TOP, "Brightness", String(controls.brightness()) + "%");
        drawSettingCard(d, font, SETTINGS_TOP + SETTINGS_ROW_HEIGHT, "Front touch button", controls.actionName(controls.frontAction()));
        drawSettingCard(d, font, SETTINGS_TOP + 2 * SETTINGS_ROW_HEIGHT, "Side function button", controls.actionName(controls.sideAction()));
        drawSettingCard(d, font, SETTINGS_TOP + 3 * SETTINGS_ROW_HEIGHT, "Light", d.frontlightOn() ? "On - tap to turn off" : "Off - tap to turn on");
        font.drawTextCentered(d, "BOOT / reset keep their original functions", UY(650), F_SMALL, GxEPD_BLACK);
        font.drawTextCentered(d, "Tap a setting to change it", UY(705), F_SMALL, GxEPD_BLACK);
        drawPicker();
    } while (d.nextPage());
#endif
}

#if defined(BOARD_METALIO_EINK4_PLUS)

void AppWifi::drawMetalioKeys() {
    auto& d = DisplayMgr::getInstance().getDisplay();
    auto& font = FontMgr::getInstance();
    const MetalioControls::Settings s = MetalioControls::instance().settings();
    if (_fullRefresh) d.setFullWindow(); else d.setPartialWindow(0, 0, d.width(), d.height());
    _fullRefresh = false;
    static const char* const TAB_LABELS[] = {"", "", "", "Vol +", "Vol -", "Power", "BOOT"};
    d.firstPage();
    do {
        d.fillScreen(GxEPD_WHITE);
        drawPageHeader(d, font, "Buttons", AppHeader::BACK);
        drawPageStatus(d, font, _status.length() ? _status : String("Tap beside a key to choose what it does"));
        for (const KeySpot& k : KEY_SPOTS) {
            const char* action = MetalioControls::actionName(s.keys[k.key]);
            // What a tap "beside the key" covers (keySpotAt): the tab and its labels.
            if (k.bottom) TouchFeedback::add(k.x, 1030, k.w, d.height() - 1030, 22);
            else TouchFeedback::add(240, k.y, d.width() - 240, k.h, 22);
            if (!k.bottom) {
                // A tab on the right edge, its action and key name beside it.
                d.fillRoundRect(k.x, k.y, k.w + 24, k.h, 22, GxEPD_BLACK);
                drawFontText(d, TAB_LABELS[k.key], k.x + k.w / 2, k.y + k.h / 2 + 10, &FreeSansBold18pt7b,
                             GxEPD_WHITE, 0);
                drawFontText(d, action, k.x - 22, k.y + k.h / 2 + 2, &FreeSansBold18pt7b, GxEPD_BLACK, 1);
                drawFontText(d, MetalioControls::keyName(k.key), k.x - 22, k.y + k.h / 2 + 38, &FreeSans12pt7b,
                             GxEPD_BLACK, 1);
                continue;
            }
            // A tab on the bottom edge, shaped like its key, the action above it.
            const int cx = k.x + k.w / 2, cy = k.y + k.h / 2 + 4;
            if (k.key == MetalioControls::KEY_ROUND) {
                d.fillRoundRect(k.x - 24, k.y, k.w + 24, k.h + 24, 22, GxEPD_BLACK);
                d.fillCircle(cx - 4, cy, 22, GxEPD_WHITE);
            } else {
                d.fillRoundRect(k.x, k.y, k.w, k.h + 24, 22, GxEPD_BLACK);
                d.fillRoundRect(cx - 38, cy - 12, 76, 24, 12, GxEPD_WHITE);
            }
            // Up to two lines, centered over the tab but kept on screen.
            String first = action, second;
            const int maxW = 168;
            if (fontTextWidth(d, action, &FreeSansBold12pt7b) > maxW) {
                const int space = String(action).lastIndexOf(' ');
                if (space > 0) { first = String(action).substring(0, space); second = String(action).substring(space + 1); }
            }
            const int widest = max(fontTextWidth(d, first.c_str(), &FreeSansBold12pt7b),
                                   fontTextWidth(d, second.c_str(), &FreeSansBold12pt7b));
            const int center = constrain(cx, 12 + widest / 2, d.width() - 12 - widest / 2);
            const int lastLine = k.y - 18;
            if (second.length()) {
                drawFontText(d, first.c_str(), center, lastLine - 30, &FreeSansBold12pt7b, GxEPD_BLACK, 0);
                drawFontText(d, second.c_str(), center, lastLine, &FreeSansBold12pt7b, GxEPD_BLACK, 0);
            } else {
                drawFontText(d, first.c_str(), center, lastLine, &FreeSansBold12pt7b, GxEPD_BLACK, 0);
            }
        }
        font.drawText(d, "Holding BOOT for 2 seconds", 20, 985, F_SMALL, GxEPD_BLACK);
        font.drawText(d, "always sleeps.", 20, 1015, F_SMALL, GxEPD_BLACK);
    } while (d.nextPage());
}

void AppWifi::drawMetalioKeyPick() {
    auto& d = DisplayMgr::getInstance().getDisplay();
    auto& font = FontMgr::getInstance();
    const int current = MetalioControls::instance().settings().keys[_pickKey];
    if (_fullRefresh) d.setFullWindow(); else d.setPartialWindow(0, 0, d.width(), d.height());
    _fullRefresh = false;
    const int colW = (d.width() - UX(30)) / 2;
    d.firstPage();
    do {
        d.fillScreen(GxEPD_WHITE);
        drawPageHeader(d, font, MetalioControls::keyName(_pickKey), AppHeader::BACK);
        drawPageStatus(d, font, "Choose what this key does");
        for (int a = 0; a < MetalioControls::ACTION_COUNT; ++a) {
            const int x = UX(10) + (a % 2) * (colW + UX(10)), y = PICK_TOP + (a / 2) * PICK_PITCH;
            const bool chosen = a == current;
            TouchFeedback::add(x, y, colW, PICK_H, 14);
            if (chosen) d.fillRoundRect(x, y, colW, PICK_H, 14, GxEPD_BLACK);
            else {
                d.drawRoundRect(x, y, colW, PICK_H, 14, GxEPD_BLACK);
                d.drawRoundRect(x + 1, y + 1, colW - 2, PICK_H - 2, 13, GxEPD_BLACK);
            }
            drawFontText(d, MetalioControls::actionName(a), x + colW / 2, y + PICK_H / 2 + 10,
                         &FreeSans18pt7b, chosen ? GxEPD_WHITE : GxEPD_BLACK, 0);
        }
        font.drawTextCentered(d, "Holding BOOT for 2 seconds always sleeps", UY(770), F_SMALL, GxEPD_BLACK);
    } while (d.nextPage());
}
#endif

void AppWifi::drawReaderDisplay() {
    Book32Display& display = DisplayMgr::getInstance().getDisplay();
    FontMgr& fontMgr = FontMgr::getInstance();
    if (_fullRefresh) display.setFullWindow();
    else display.setPartialWindow(0, 0, display.width(), display.height());
    _fullRefresh = false;

    String fontValue = String(_fontSizePt) + " px";
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        drawPageHeader(display, fontMgr, "Reading Display", AppHeader::BACK);
        drawPageStatus(display, fontMgr, _status);

        drawSettingCard(display, fontMgr, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * 0,
                        "Reading size", fontValue);
        drawSettingCard(display, fontMgr, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * 1,
                        "Chapter", _showChapter ? "Shown" : "Hidden");
        drawSettingCard(display, fontMgr, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * 2,
                        "Page number", _showPageNumber ? "Shown" : "Hidden");
        drawSettingCard(display, fontMgr, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * 3,
                        "Reading percentage", _showReadingPercentage ? "Shown" : "Hidden");
#if BOOK32_HAS_PAGE_BOOKS
        drawSettingCard(display, fontMgr, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * 4,
                        "Manga page order", _mangaRightToLeft ? "Right to left (manga)" : "Left to right");
#endif
#if BOOK32_PARALLEL_EPD
        drawSettingCard(display, fontMgr, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * 5,
                        "Grayscale pages", _grayPages ? "On - 16 grays, full refresh" : "Off - faster, dithered");
        drawSettingCard(display, fontMgr, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * 6,
                        "Zoomed view", _grayZoom ? "Grayscale - 16 grays, full refresh" : "Fast - black and white, no flash");
#endif
        fontMgr.drawTextCentered(display, "Tap an option to change it", UY(760), F_SMALL, GxEPD_BLACK);
        drawPicker();
    } while (display.nextPage());
}

void AppWifi::openGamepad() {
    _view = GAMEPAD;
    _status = "";
    _padSignature = "";
    _fullRefresh = true;
    _needsRedraw = true;
}

void AppWifi::closeGamepad() {
#if defined(BOARD_METALIO_EINK4_PLUS)
    openBluetooth();
#else
    showSettingsHome();
#endif
}

void AppWifi::gamepadTouch(int row) {
    GamepadMgr& pad = GamepadMgr::getInstance();
    SoundMgr::getInstance().beep();
    if (row == 0) {
        pad.scan(10);
        _status = "Scanning... put the pad in Bluetooth pairing mode";
    } else if (row - 1 < int(_padAddresses.size())) {
        const String address = _padAddresses[row - 1];
        for (const GamepadMgr::Found& f : pad.found())
            if (f.address == address) {
                pad.pair(f.address, f.addressType, f.name);
                _status = "Pairing with " + (f.name.length() ? f.name : f.address);
            }
    } else if (row - 1 == int(_padAddresses.size()) && pad.hasSaved()) {
        pad.forget();
        _status = "Gamepad forgotten";
    }
    _needsRedraw = true;
}

void AppWifi::drawGamepad() {
    Book32Display& display = DisplayMgr::getInstance().getDisplay();
    FontMgr& fontMgr = FontMgr::getInstance();
    if (_fullRefresh) display.setFullWindow();
    else display.setPartialWindow(0, 0, display.width(), display.height());
    _fullRefresh = false;

    GamepadMgr& pad = GamepadMgr::getInstance();
    const std::vector<GamepadMgr::Found> found = pad.found();
    _padSignature = String(pad.stateName()) + pad.savedAddress() + pad.battery();
    for (const GamepadMgr::Found& f : found) _padSignature += f.address + f.name;
    // Gamepads (HID) first, then other named devices; at most what fits.
    std::vector<GamepadMgr::Found> rows;
    for (int pass = 0; pass < 2; ++pass)
        for (const GamepadMgr::Found& f : found)
            if ((pass == 0) == f.gamepad && (f.gamepad || f.name.length())) rows.push_back(f);
    const int maxRows = (display.height() - UY(60) - SETTINGS_TOP) / SETTINGS_ROW_HEIGHT - 2;
    if (int(rows.size()) > maxRows) rows.resize(maxRows);
    _padAddresses.clear();
    for (const GamepadMgr::Found& f : rows) _padAddresses.push_back(f.address);

    String state;
    if (!pad.hasSaved()) state = "No gamepad paired";
    else {
        state = (pad.savedName().length() ? pad.savedName() : pad.savedAddress()) + ": " + pad.stateName();
        if (pad.state() == GamepadMgr::CONNECTED && pad.battery()) state += ", battery " + String(pad.battery()) + "%";
    }
    if (pad.state() == GamepadMgr::SCANNING) state = "Scanning for gamepads...";

    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
#if defined(BOARD_METALIO_EINK4_PLUS)
        drawPageHeader(display, fontMgr, "Bluetooth Gamepad", AppHeader::BACK);
#else
        drawPageHeader(display, fontMgr, "Bluetooth Gamepad", AppHeader::BACK);
#endif
        drawPageStatus(display, fontMgr, _status.length() ? _status : state);

        int row = 0;
        drawSettingCard(display, fontMgr, SETTINGS_TOP, "Scan for gamepads", state);
        for (const GamepadMgr::Found& f : rows) {
            ++row;
            const bool saved = f.address == pad.savedAddress();
            String value = f.address + (f.gamepad ? "" : "  (not a gamepad)") + (saved ? "  - paired" : "  - tap to pair");
            drawSettingCard(display, fontMgr, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row,
                            f.name.length() ? f.name.c_str() : "Unnamed device", value);
        }
        if (pad.hasSaved()) {
            ++row;
            drawSettingCard(display, fontMgr, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * row, "Forget gamepad",
                            pad.savedName().length() ? pad.savedName() : pad.savedAddress());
        }
        fontMgr.drawTextCentered(display, "Bluetooth LE pads only (BLE / Android mode)", display.height() - UY(40),
                                 F_SMALL, GxEPD_BLACK);
    } while (display.nextPage());
}

void AppWifi::drawSleepScreen() {
    Book32Display& display = DisplayMgr::getInstance().getDisplay();
    FontMgr& fontMgr = FontMgr::getInstance();
    if (_fullRefresh) display.setFullWindow();
    else display.setPartialWindow(0, 0, display.width(), display.height());
    _fullRefresh = false;

    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        drawPageHeader(display, fontMgr, "Sleep Screen", AppHeader::BACK);
        drawPageStatus(display, fontMgr, _status);

        drawSettingCard(display, fontMgr, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * 0,
                        "While asleep, show", sleepScreenLabel(_sleepScreen));
        drawSettingCard(display, fontMgr, SETTINGS_TOP + SETTINGS_ROW_HEIGHT * 1,
                        "Sleep message", _sleepMessage.length() ? _sleepMessage : String("None (blank)"));
        fontMgr.drawTextCentered(display, "Tap a setting to change it", UY(760), F_SMALL, GxEPD_BLACK);
        drawPicker();
    } while (display.nextPage());
}

void AppWifi::drawNetworkList() {
    Book32Display& display = DisplayMgr::getInstance().getDisplay();
    FontMgr& fontMgr = FontMgr::getInstance();
    if (_fullRefresh) display.setFullWindow();
    else display.setPartialWindow(0, 0, display.width(), display.height());
    _fullRefresh = false;

    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        drawPageHeader(display, fontMgr, "Wi-Fi Setup", AppHeader::BACK);
        drawCenteredButton(display, fontMgr, UX(250), RESCAN_TOP, UX(220), RESCAN_H, _scanning ? "Scanning..." : "Rescan");
        String status = fittedText(fontMgr, _status, display.width() - UX(30), F_SMALL);
        fontMgr.drawTextCentered(display, status.c_str(), UY(145), F_SMALL, GxEPD_BLACK);

        int start = _page * NETWORKS_PER_PAGE;
        int end = min(static_cast<int>(_networks.size()), start + NETWORKS_PER_PAGE);
        for (int i = start; i < end; ++i) {
            int row = i - start;
            int y = LIST_TOP + row * LIST_ROW_HEIGHT;
            display.drawRect(UX(10), y + UY(3), display.width() - UX(20), LIST_ROW_HEIGHT - UY(7), GxEPD_BLACK);
            TouchFeedback::add(UX(10), y + UY(3), display.width() - UX(20), LIST_ROW_HEIGHT - UY(7));
            String ssid = fittedText(fontMgr, _networks[i].ssid, display.width() - UX(125), F_BODY);
            fontMgr.drawText(display, ssid.c_str(), UX(24), y + UY(34), F_BODY, GxEPD_BLACK);
            const int iconY = y + UY(20);
            drawSignalBars(display, display.width() - UX(90), iconY, _networks[i].rssi);
            if (_networks[i].auth != WIFI_AUTH_OPEN) {
                const int lx = display.width() - UX(43);
                display.drawRect(lx, iconY + 2, 18, 17, GxEPD_BLACK);
                display.drawCircle(lx + 9, iconY + 1, 7, GxEPD_BLACK);
                display.fillRect(lx + 1, iconY + 1, 17, 8, GxEPD_WHITE);
                display.drawRect(lx, iconY + 2, 18, 17, GxEPD_BLACK);
            }
            if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == _networks[i].ssid) {
                fontMgr.drawText(display, "Connected", UX(24), y + UY(57), F_SMALL, GxEPD_BLACK);
            }
        }

        int pageCount = max(1, (static_cast<int>(_networks.size()) + NETWORKS_PER_PAGE - 1) / NETWORKS_PER_PAGE);
        if (pageCount > 1) {
            drawCenteredButton(display, fontMgr, UX(10), UY(720), UX(140), UY(55), "Previous", _page > 0);
            char pageLabel[24];
            snprintf(pageLabel, sizeof(pageLabel), "%d / %d", _page + 1, pageCount);
            fontMgr.drawTextCentered(display, pageLabel, UY(754), F_SMALL, GxEPD_BLACK);
            drawCenteredButton(display, fontMgr, UX(330), UY(720), UX(140), UY(55), "Next", _page + 1 < pageCount);
        }
    } while (display.nextPage());
}

void AppWifi::drawKeyboard() {
    Book32Display& display = DisplayMgr::getInstance().getDisplay();
    FontMgr& fontMgr = FontMgr::getInstance();
    if (_fullRefresh) display.setFullWindow();
    else if (_passwordOnlyRedraw) display.setPartialWindow(0, INPUT_TOP - UY(13), display.width(), INPUT_H + UY(18));
    else display.setPartialWindow(0, 0, display.width(), display.height());
    _fullRefresh = false;
    _passwordOnlyRedraw = false;

    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        bool messageMode = _view == MESSAGE_KEYBOARD;
        String title = messageMode ? "Sleep message" : String("Join ") + _selectedSsid;
        title = fittedText(fontMgr, title, display.width() - UX(30), F_SUBTITLE);
        fontMgr.drawText(display, title.c_str(), UX(15), UY(35), F_SUBTITLE, GxEPD_BLACK);
        display.drawLine(0, UY(50), display.width(), UY(50), GxEPD_BLACK);

        int inputWidth = messageMode ? display.width() - UX(20) : UX(335);
        display.drawRect(UX(10), INPUT_TOP, inputWidth, INPUT_H, GxEPD_BLACK);
        String shown;
        if (messageMode) shown = _messageDraft;
        else if (_showPassword) shown = _password;
        else for (size_t i = 0; i < _password.length(); ++i) shown += '*';
        shown = fittedText(fontMgr, shown, inputWidth - UX(25), F_BODY);
        fontMgr.drawText(display, shown.c_str(), UX(22), INPUT_TOP + UY(36), F_BODY, GxEPD_BLACK);
        if (!messageMode) {
            drawCenteredButton(display, fontMgr, UX(355), INPUT_TOP, UX(115), INPUT_H,
                               _showPassword ? "Hide" : "Show");
        }

        const char* letterRows[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
        const char* symbolRows[] = {"1234567890", "!@#$%^&*()", "-_=+[]{}\\|", "`~;:'\",.<>/?"};
        for (int row = 0; row < 4; ++row) {
            drawKeyRow(display, fontMgr, _symbols ? symbolRows[row] : letterRows[row],
                       KEYBOARD_TOP + row * (KEY_HEIGHT + KEY_GAP), !_symbols && _uppercase);
        }

        const int fy = KEY_FUNCTION_TOP, fh = KEY_FUNCTION_H;
        drawCenteredButton(display, fontMgr, UX(2), fy, UX(86), fh, _symbols ? "abc" : "#+=");
        drawCenteredButton(display, fontMgr, UX(92), fy, UX(86), fh,
                           _symbols ? "" : (_uppercase ? "lower" : "Shift"), !_symbols && _uppercase);
        drawCenteredButton(display, fontMgr, UX(182), fy, UX(176), fh, "Space");
        drawCenteredButton(display, fontMgr, UX(362), fy, UX(116), fh, "Delete");
        const int ay = KEY_ACTION_TOP, ah = KEY_ACTION_H;
        drawCenteredButton(display, fontMgr, UX(10), ay, UX(130), ah, "Cancel");
        drawCenteredButton(display, fontMgr, UX(150), ay, UX(110), ah, "Clear");
        drawCenteredButton(display, fontMgr, UX(270), ay, UX(200), ah,
                           messageMode ? "Save" : (_connecting ? "Connecting..." : "Connect"), true, F_BODY);
        String status = fittedText(fontMgr, _status, display.width() - UX(30), F_BODY);
        fontMgr.drawTextCentered(display, status.c_str(), UY(680), F_BODY, GxEPD_BLACK);
        fontMgr.drawTextCentered(display, "Power button: back to menu", UY(770), F_SMALL, GxEPD_BLACK);
    } while (display.nextPage());
}

void AppWifi::drawConnectionResult() {
    Book32Display& display = DisplayMgr::getInstance().getDisplay();
    FontMgr& fontMgr = FontMgr::getInstance();
    if (_fullRefresh) display.setFullWindow();
    else display.setPartialWindow(0, 0, display.width(), display.height());
    _fullRefresh = false;

    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        fontMgr.drawTextCentered(display, "Wi-Fi Connected", UY(190), F_TITLE, GxEPD_BLACK);
        String ssid = fittedText(fontMgr, WiFi.SSID(), display.width() - UX(40), F_SUBTITLE);
        fontMgr.drawTextCentered(display, ssid.c_str(), UY(270), F_SUBTITLE, GxEPD_BLACK);
        fontMgr.drawTextCentered(display, WiFi.localIP().toString().c_str(), UY(325), F_BODY, GxEPD_BLACK);
        fontMgr.drawTextCentered(display, "Password saved for future starts", UY(390), F_SMALL, GxEPD_BLACK);
        drawCenteredButton(display, fontMgr, UX(70), UY(640), UX(340), UY(75), "Back to Settings", true, F_BODY);
    } while (display.nextPage());
}

const uint8_t* AppWifi::getIconImage() { return icon_settings_160x160; }

#endif
