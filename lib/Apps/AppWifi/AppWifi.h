#pragma once
#include "../../Book32_Core/SleepDefaults.h"
#include "Config.h"

#if BOOK32_HAS_TOUCH

#include "../../Book32_Core/BaseApp.h"
#include "../../Book32_Core/InputMgr.h"
#include <Arduino.h>
#include <vector>

struct WifiNetworkEntry {
    String ssid;
    int32_t rssi;
    uint8_t auth;
};

class AppWifi : public App {
public:
    const char* getName() override { return "Settings"; }
    const uint8_t* getIconImage() override;

    void start() override;
    void stop() override;
    void update() override;
    void draw() override;
    void forceRedraw() override;

    void handleInput(InputAction action);
    void handleTouch(uint16_t x, uint16_t y);

private:
    enum View {
        SETTINGS_HOME,
        READER_DISPLAY,
        SLEEP_SCREEN,
        LIGHT_BUTTONS,
        METALIO_KEYS,      // Metalio: the keys' layout beside the screen
        METALIO_KEY_PICK,  // Metalio: the actions for one key
        METALIO_AUDIO,     // Metalio: Bluetooth earbuds or speaker
        BLUETOOTH,         // Metalio: the gamepad and the earbuds, in one place
        GAMEPAD,
        NETWORK_LIST,
        PASSWORD_KEYBOARD,
        MESSAGE_KEYBOARD,
        CONNECTION_RESULT
    };

    View _view = SETTINGS_HOME;
    std::vector<WifiNetworkEntry> _networks;
    int _page = 0;
    String _selectedSsid;
    uint8_t _selectedAuth = 0;
    String _password;
    String _sleepMessage;
    String _messageDraft;
    String _status;
    int _sleepTimeoutMinutes = SLEEP_TIMEOUT_DEFAULT_MINUTES;
    SleepScreen _sleepScreen = SleepScreen::COVER_AND_MESSAGE;
    int _fontSizePt = 18;  // Reading text size in pixels (ReaderFontSize)
    int _rotation = 3;
    bool _showChapter = true;
    bool _showPageNumber = true;
    bool _showReadingPercentage = true;
    bool _mangaRightToLeft = false;  // PDFs and comics: right-to-left page order
    bool _grayPages = true;          // LILYGO: whole pages in 16 grays
    bool _grayZoom = false;          // LILYGO: zoomed views in 16 grays
    bool _soundEnabled = true;
    bool _scanning = false;
    bool _connecting = false;
    bool _uppercase = false;
    bool _symbols = false;
    bool _showPassword = false;
    bool _needsRedraw = false;
    bool _fullRefresh = true;
    bool _passwordOnlyRedraw = false;
    unsigned long _lastPoll = 0;
    unsigned long _connectStarted = 0;

    void startScan();
    void finishScan(int count);
    void selectNetwork(int index);
    void beginConnect();
    void returnToMenu();
    void appendKey(char key);
    void keyboardRedraw(bool textOnly);
#if defined(BOARD_METALIO_EINK4_PLUS)
    void metalioTouch(uint16_t x, uint16_t y);
    void drawMetalioKeys();
    void drawMetalioKeyPick();
    int _pickKey = 0;
    void drawMetalioAudio();
    void metalioAudioTouch(int row);
    String metalioAudioSignature();
    void openBluetooth();
    void drawBluetooth();
    String _bluetoothSignature;           // Bluetooth page state last drawn
    String _audioSignature;               // earbuds page state last drawn
    std::vector<String> _audioAddresses;  // found devices, in drawn row order
    std::vector<String> _audioNames;
#endif
    // A pop-up list over the page: one tap chooses a setting's value, instead
    // of stepping through the values tap by tap.
    enum Picker {
        PICK_NONE, PICK_SLEEP_TIMEOUT, PICK_SLEEP_SCREEN, PICK_READING_SIZE,
        PICK_BRIGHTNESS, PICK_FRONT_BUTTON, PICK_SIDE_BUTTON  // LILYGO: Light & buttons
    };
    Picker _picker = PICK_NONE;
    String _pickerTitle;
    std::vector<String> _pickerOptions;
    int _pickerCurrent = -1;  // the option that is set now, or -1
    void openPicker(Picker picker);
    void closePicker();
    void pickerTouch(uint16_t x, uint16_t y);
    void applyPick(int index);
    void drawPicker();  // inside a page's drawing, last
    void loadDeviceSettings();
    void saveSleepSettings();
    void saveReaderSettings();
    void saveDisplayRotation();
    void showSettingsHome(const String& status = "");
    void showReaderDisplay(const String& status = "");
    void showSleepScreen(const String& status = "");
    void drawSettingsHome();
    void drawReaderDisplay();
    void drawSleepScreen();
    void drawLightButtons();
    void drawGamepad();
    void gamepadTouch(int row);
    void openGamepad();
    // Back from the gamepad page: Settings, or the Metalio's Bluetooth page.
    void closeGamepad();
    std::vector<String> _padAddresses;   // found pads, in drawn row order
    String _padSignature;                // last drawn gamepad page state
    void drawNetworkList();
    void drawKeyboard();
    void drawConnectionResult();
};

#endif
