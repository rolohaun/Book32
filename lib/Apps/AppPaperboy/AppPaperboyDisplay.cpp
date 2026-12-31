// Inkade on the Sticky: InkBoy's display loop, display settings and presets.
#include "TouchFeedback.h"
#include "AppPaperboy.h"
#include "AppHeader.h"
#if INKADE_INKBOY_VIDEO
#include "DisplayMgr.h"
#include "GameViewport.h"
#include "InkBoyDrive.h"
#include <esp_timer.h>

namespace {
using namespace InkBoyDrive;

// 480x800 portrait. Rows are steppers ("-  value  +") or actions.
constexpr int LEFT = 20, WIDTH = 440, ROW_Y = 124, ROW_H = 46, ROW_STEP = 50, MAX_ROWS = 13;
constexpr int MINUS_X = 280, PLUS_X = 416, BUTTON_W = 44;
constexpr int MESSAGE_Y = 784;
constexpr int INFO_Y = 532, INFO_STEP = 25;  // below the Display page's eight rows at most
static_assert(ROW_Y + MAX_ROWS * ROW_STEP <= MESSAGE_Y, "rows fit above the message line");

// Row ids. Preset files add an index to their base. The grayscale drive's own
// tuning (doses, holds, history...) comes from presets or USB serial only.
enum : int {
    R_MODE, R_SHOW_FPS, R_PRESET, R_BLACK, R_WHITE, R_VCOM, R_RESET, R_SCREEN,
    R_PRESET_DEFAULT = 400, R_PRESET_SAVE_NEW, R_PRESET_SAVE,
    R_PRESET_FILE = 500,   // + file index
};
constexpr char SHADE[4] = {'K', 'D', 'L', 'W'};  // InkBoy order
constexpr const char* ROUTE_LABELS[ROUTES] = {"L>K>L", "D>K>D", "D>W>D", "L>W>L", "D>L>D", "L>D>L"};
constexpr unsigned MAX_PRESET_ROWS = 9;
// The Screen row (how games are shown; the menus stay portrait).
constexpr const char* SCREEN_NAMES[3] = {"Portrait", "Landscape", "Landscape, flipped"};

void text(Book32Display& d, const String& s, int x, int y, int size = 2) {
    d.setFont(nullptr); d.setTextSize(size); d.setTextWrap(false); d.setTextColor(GxEPD_BLACK);
    d.setCursor(x, y); d.print(s); d.setTextSize(1);
}
void centered(Book32Display& d, const String& s, int x, int w, int y, int size = 2) {
    text(d, s, x + (w - int(s.length()) * 6 * size) / 2, y, size);
}
template <typename T> T step(T value, int delta, T lo, T hi, T by = 1) {
    const int v = int(value) + delta * int(by);
    return T(v < lo ? lo : v > hi ? hi : v);
}
}

// --- InkBoy's display loop ---------------------------------------------------

// The newest complete emulator frame becomes the displayed snapshot.
bool AppPaperboy::latestImage() {
    bool changed = false;
    if (_frameReady.load()) {
        xSemaphoreTake(_frameMutex, portMAX_DELAY);
        if (_frameReady.exchange(false)) {
            changed = memcmp(_snapshot, _latest, packedBytes()) != 0;
            std::swap(_snapshot, _latest);
            _snapshotSequence = _latestSequence;
            _snapshotValid = true;
        }
        xSemaphoreGive(_frameMutex);
    }
    return changed;
}

// game_session_play: sample the newest image on a 33.3 ms clock; drive only
// for a new image or remaining drive; switch the analog supply off after
// 750 ms without either.
void AppPaperboy::drawStickyGame() {
    auto& d = DisplayMgr::getInstance().getDisplay();
    if (_redraw) {
        d.setGameMode(false);
        paintGame(); d.refresh(false);
        d.setGameMode(true);
        _redraw = false; _forceClean = true;
    }
    d.gameWaitSlot(_nextImage);
    const int64_t now = esp_timer_get_time();
    bool changed = false;
    if (now >= _nextImage) {
        changed = latestImage() || _forceClean;  // the first image after a full refresh
        _forceClean = false;
        _nextImage = InkBoyDrive::nextImage(_nextImage, now);
        _showDeadline = _nextImage;
        requestNextFrame(false);
    }
    d.setGameFrame(_snapshot);
    if (changed) _lastChange = now;
    if (changed || d.gamePending()) {
        const uint32_t started = micros();
        if (!d.refreshGame()) Serial.println("Inkade: display update was not delivered");
        _refreshUs += micros() - started; ++_regularUpdates; ++_updates;
        _analogOn = true;
        _presentations.observe(_snapshotSequence, _snapshotValid, false);
        countFps(changed);
    }
    if (!changed && !d.gamePending() && _analogOn && now - _lastChange >= InkBoyDrive::IDLE_POWER_OFF_US) {
        d.gamePowerOff();
        _analogOn = false;
    }
}

// --- Rows ----------------------------------------------------------------------

std::vector<int> AppPaperboy::settingsRows() const {
    std::vector<int> rows;
    switch (_settingsPage) {
    case PAGE_MAIN:
        rows = {R_SCREEN, R_MODE, R_SHOW_FPS, R_PRESET};
        if (_display.video.mode == MODE_DITHERED) rows.insert(rows.end(), {R_BLACK, R_WHITE});
        if (DisplayMgr::getInstance().getDisplay().panelInfo().optionsRead) rows.push_back(R_VCOM);
        rows.push_back(R_RESET);
        break;
    case PAGE_PRESETS:
        rows.push_back(R_PRESET_DEFAULT);
        for (unsigned i = 0; i < _presets.size() && i < MAX_PRESET_ROWS; ++i) rows.push_back(R_PRESET_FILE + i);
        rows.push_back(R_PRESET_SAVE_NEW);
        if (_display.modified[_display.video.mode] && _display.preset[_display.video.mode] != "Default")
            rows.push_back(R_PRESET_SAVE);
        break;
    }
    return rows;
}

bool AppPaperboy::rowIsAction(int id) const {
    return id == R_SCREEN || id == R_PRESET || id == R_RESET || id >= R_PRESET_DEFAULT;
}

String AppPaperboy::rowLabel(int id) const {
    const uint8_t mode = _display.video.mode;
    switch (id) {
    case R_SCREEN: return String("Screen: ") + SCREEN_NAMES[_orientation % 3];
    case R_MODE: return "Mode";
    case R_SHOW_FPS: return "Show FPS";
    case R_PRESET: return "Preset: " + _display.preset[mode] + (_display.modified[mode] ? "*" : "");
    case R_BLACK: return "Black pulses";
    case R_WHITE: return "White pulses";
    case R_VCOM: return "Game VCOM";
    case R_RESET: return "Restore default";
    case R_PRESET_DEFAULT: return "Load Default";
    case R_PRESET_SAVE_NEW: return "Save as new";
    case R_PRESET_SAVE: return "Save over " + _display.preset[mode];
    }
    if (id >= R_PRESET_FILE) return "Load " + _presets[id - R_PRESET_FILE].name;
    return "";
}

String AppPaperboy::rowValue(int id) const {
    const Settings& v = _display.video;
    switch (id) {
    case R_MODE: return v.mode == MODE_GRAYSCALE ? "Gray" : "Dither";
    case R_SHOW_FPS: return v.showFps ? "On" : "Off";
    case R_BLACK: return String(v.blackPulses);
    case R_WHITE: return String(v.whitePulses);
    case R_VCOM: {
        if (!_display.vcomSteps) return "Panel";
        const uint8_t panel = DisplayMgr::getInstance().getDisplay().panelInfo().options[1];
        return String(vcomVolts(vcomCode(panel, _display.vcomSteps)), 1) + "V";
    }
    }
    return "";
}

void AppPaperboy::changeRow(int id, int delta) {
    Settings& v = _display.video;
    const uint8_t mode = v.mode;
    switch (id) {
    case R_SCREEN:
        // From the next game; landscape is for playing with a gamepad.
        _orientation = (_orientation + 1) % 3;
        saveOrientation();
        _settingsMessage = _orientation ? "Landscape: play with a gamepad" : "";
        _redraw = true;
        return;
    case R_MODE:
        v.mode = v.mode == MODE_GRAYSCALE ? MODE_DITHERED : MODE_GRAYSCALE;
        settingsChanged(false);
        return;
    case R_SHOW_FPS: v.showFps = !v.showFps; settingsChanged(false); return;
    case R_PRESET:
        _presets = InkadeSettings::list(mode);
        _settingsPage = PAGE_PRESETS; _redraw = true;
        return;
    case R_BLACK: v.blackPulses = step<uint8_t>(v.blackPulses, delta, 1, DITHER_PULSES_MAX); break;
    case R_WHITE: v.whitePulses = step<uint8_t>(v.whitePulses, delta, 1, DITHER_PULSES_MAX); break;
    case R_VCOM:
        // + goes toward zero. The panel's own value stays the middle.
        _display.vcomSteps = step<int>(_display.vcomSteps, delta, -VCOM_STEPS_MAX, VCOM_STEPS_MAX);
        settingsChanged(false);
        return;
    case R_RESET:
        _display.vcomSteps = 0;  // fall through
    case R_PRESET_DEFAULT: {
        const bool fps = v.showFps;
        if (mode == MODE_GRAYSCALE) {
            v.gray = DEFAULT_SETTINGS.gray; v.holds = DEFAULT_SETTINGS.holds;
            v.immediate = DEFAULT_SETTINGS.immediate; v.adaptive = DEFAULT_SETTINGS.adaptive;
        } else {
            v.blackPulses = DEFAULT_SETTINGS.blackPulses; v.whitePulses = DEFAULT_SETTINGS.whitePulses;
        }
        v.showFps = fps;
        _display.preset[mode] = "Default"; _display.modified[mode] = false;
        _settingsMessage = id == R_RESET ? "Restored the default settings" : "Loaded Default";
        _settingsPage = PAGE_MAIN;
        settingsChanged(false);
        return;
    }
    case R_PRESET_SAVE_NEW: {
        String name, path;
        if (InkadeSettings::saveNewPreset(v, name, path)) {
            _display.preset[mode] = name; _display.modified[mode] = false;
            _settingsMessage = "Saved " + name;
        } else _settingsMessage = "Could not save; check the MicroSD card";
        _presets = InkadeSettings::list(mode);
        settingsChanged(false);
        return;
    }
    case R_PRESET_SAVE: {
        const String path = InkadeSettings::findPreset(mode, _display.preset[mode]);
        if (!path.isEmpty() && InkadeSettings::overwritePreset(path, v, _display.preset[mode])) {
            _display.modified[mode] = false;
            _settingsMessage = "Saved " + _display.preset[mode] + " (old copy kept as .bak)";
        } else _settingsMessage = "Could not save; check the MicroSD card";
        settingsChanged(false);
        return;
    }
    default: break;
    }
    if (id >= R_PRESET_FILE) {
        const InkadeSettings::PresetFile& file = _presets[id - R_PRESET_FILE];
        String name;
        if (InkadeSettings::loadPreset(file.path, mode, v, name)) {
            _display.preset[mode] = name; _display.modified[mode] = false;
            _settingsMessage = "Loaded " + name;
            _settingsPage = PAGE_MAIN;
        } else _settingsMessage = "That preset could not be read";
        settingsChanged(false);
        return;
    }
    settingsChanged(true);
}

void AppPaperboy::settingsChanged(bool modeSetting) {
    InkBoyDrive::sanitize(_display.video);
    if (modeSetting) {
        _display.modified[_display.video.mode] = true;
        _settingsMessage = "";
    }
    if (!InkadeSettings::save(_display)) _settingsMessage = "Settings not saved; check the MicroSD card";
    DisplayMgr::getInstance().getDisplay().setGameSettings(_display.video);
    DisplayMgr::getInstance().getDisplay().setGameVcom(_display.vcomSteps);
    _redraw = true;
}

// --- Settings screen -------------------------------------------------------------

void AppPaperboy::openSettings() {
    _screen = SCREEN_SETTINGS;
    _settingsPage = PAGE_MAIN;
    _settingsMessage = "";
    _redraw = true;
}

void AppPaperboy::paintSettings() {
    auto& d = DisplayMgr::getInstance().getDisplay();
    d.setGameMode(false);
    d.setFullWindow(); d.fillScreen(GxEPD_WHITE);
    const char* titles[] = {"Display", "Presets"};
    AppHeader::drawButton(d, AppHeader::BACK);  // to Inkade's library, or the Display page
    text(d, titles[_settingsPage], LEFT, 70, 3);
    const char* notes[] = {
        _display.video.mode == MODE_GRAYSCALE ? "Fast grayscale: shades by partial drive doses." :
                                                "Fast dithered: four shades as a 4x4 Bayer pattern.",
        "InkBoy presets in /inkboy/presets on the card"};
    text(d, notes[_settingsPage], LEFT, 104, 1);
    const std::vector<int> rows = settingsRows();
    for (unsigned i = 0; i < rows.size() && i < MAX_ROWS; ++i) {
        const int id = rows[i], y = ROW_Y + i * ROW_STEP;
        if (rowIsAction(id)) {
            d.drawRoundRect(LEFT, y, WIDTH, ROW_H, 8, GxEPD_BLACK);
            TouchFeedback::add(LEFT, y, WIDTH, ROW_H, 8);
            text(d, rowLabel(id), LEFT + 14, y + (ROW_H - 16) / 2);
            text(d, ">", LEFT + WIDTH - 26, y + (ROW_H - 16) / 2);
        } else {
            text(d, rowLabel(id), LEFT, y + (ROW_H - 16) / 2);
            d.drawRoundRect(MINUS_X, y + 2, BUTTON_W, ROW_H - 4, 8, GxEPD_BLACK);
            d.drawRoundRect(PLUS_X, y + 2, BUTTON_W, ROW_H - 4, 8, GxEPD_BLACK);
            TouchFeedback::add(MINUS_X, y + 2, BUTTON_W, ROW_H - 4, 8);
            TouchFeedback::add(PLUS_X, y + 2, BUTTON_W, ROW_H - 4, 8);
            centered(d, "-", MINUS_X, BUTTON_W, y + (ROW_H - 24) / 2, 3);
            centered(d, "+", PLUS_X, BUTTON_W, y + (ROW_H - 24) / 2, 3);
            centered(d, rowValue(id), MINUS_X + BUTTON_W, PLUS_X - MINUS_X - BUTTON_W, y + (ROW_H - 16) / 2);
        }
    }
    if (_settingsPage == PAGE_MAIN) {
        // The hardware, for reports: a photo of this page tells panels apart.
        int y = INFO_Y;
        d.drawFastHLine(LEFT, y, WIDTH, GxEPD_BLACK);
        text(d, "Panel information", LEFT, y + 14);
        y += 42;
        for (const String& line : d.panelInfo().lines()) { text(d, line, LEFT, y); y += INFO_STEP; }
        text(d, "InkDeck " SYSTEM_VERSION, LEFT, y);
    }
    if (!_settingsMessage.isEmpty()) centered(d, _settingsMessage, LEFT, WIDTH, MESSAGE_Y, 1);
    else if (_settingsPage == PAGE_MAIN)
        centered(d, "Experimental drive: may cause image retention.", LEFT, WIDTH, MESSAGE_Y, 1);
    d.refresh(true);
}

void AppPaperboy::settingsTap(uint16_t x, uint16_t y) {
    if (y < 60) { back(); return; }
    if (y < ROW_Y) return;
    const int index = (y - ROW_Y) / ROW_STEP;
    if ((y - ROW_Y) % ROW_STEP >= ROW_H) return;
    const std::vector<int> rows = settingsRows();
    if (index >= int(rows.size()) || index >= MAX_ROWS) return;
    const int id = rows[index];
    if (rowIsAction(id)) { changeRow(id, 1); return; }
    // The - button steps down; + and the rest of the row step up.
    changeRow(id, x >= MINUS_X - 8 && x < MINUS_X + BUTTON_W + 8 ? -1 : 1);
}

// USB serial tuning, one setting per line (ranges as in InkBoy):
//   set mode gray|dither   set show_fps 0|1   set black N   set white N
//   set dose KL N (from, to: K D L W)   set hold KL 0|1   set retarget 50..150
//   set pair 0|1   set policy auto|one   set history 0..3
//   set vcom -10..10 (0.1 V steps from the panel's)   vcom (reads the register)
//   set return LKL N   set reverse LKL N (0 = base)   show
void AppPaperboy::serialSetting(const char* line) {
    Settings& v = _display.video;
    char a[12] = {}, b[12] = {};
    int n = 0;
    if (!strcmp(line, "vcom")) {  // also during a game
        const int code = DisplayMgr::getInstance().getDisplay().readVcomCode();
        if (code < 0) Serial.println("Inkade: VCOM not readable");
        else Serial.printf("Inkade: VCOM register %.2f V (%02X)\n", vcomVolts(code), code);
        return;
    }
    auto shade = [](char c) { for (int i = 0; i < 4; ++i) if (SHADE[i] == c) return i; return -1; };
    auto route = [](const char* s) {
        for (int r = 0; r < ROUTES; ++r) {
            const char* l = ROUTE_LABELS[r];
            if (s[0] == l[0] && s[1] == l[2] && s[2] == l[4] && !s[3]) return r;
        }
        return -1;
    };
    bool ok = true, modeSetting = true;
    if (strncmp(line, "set ", 4) == 0 && (_playing || _paused)) {
        Serial.println("Inkade: close the game before changing display settings");
        return;
    }
    if (!strcmp(line, "show")) {
    } else if (sscanf(line, "set mode %11s", a) == 1) {
        v.mode = !strcmp(a, "dither") ? MODE_DITHERED : MODE_GRAYSCALE; modeSetting = false;
    } else if (sscanf(line, "set show_fps %d", &n) == 1) { v.showFps = n != 0; modeSetting = false;
    } else if (sscanf(line, "set black %d", &n) == 1) { v.blackPulses = n;
    } else if (sscanf(line, "set white %d", &n) == 1) { v.whitePulses = n;
    } else if (sscanf(line, "set retarget %d", &n) == 1) { v.gray.retargetGain = n >= 50 ? (n - 50) / 25 : 0;
    } else if (sscanf(line, "set pair %d", &n) == 1) { v.immediate = n != 0;
    } else if (sscanf(line, "set policy %11s", a) == 1) { v.gray.scanPolicy = !strcmp(a, "one");
    } else if (sscanf(line, "set history %d", &n) == 1) { v.adaptive.historyMode = n;
    } else if (sscanf(line, "set dose %2s %d", a, &n) == 2 && shade(a[0]) >= 0 && shade(a[1]) >= 0) {
        v.gray.dose[shade(a[0])][shade(a[1])] = n;
    } else if (sscanf(line, "set hold %2s %d", a, &n) == 2 && shade(a[0]) >= 0 && shade(a[1]) >= 0) {
        const unsigned bit = 1u << (shade(a[0]) * 4 + shade(a[1]));
        v.holds = n ? (v.holds | bit) : (v.holds & ~bit);
    } else if (sscanf(line, "set return %11s %d", b, &n) == 2 && route(b) >= 0) {
        v.adaptive.returnDelta[route(b)] = n;
    } else if (sscanf(line, "set vcom %d", &n) == 1) {
        _display.vcomSteps = std::max(-VCOM_STEPS_MAX, std::min(VCOM_STEPS_MAX, n));
        modeSetting = false;
    } else if (sscanf(line, "set reverse %11s %d", b, &n) == 2 && route(b) >= 0) {
        v.adaptive.reversePercent[route(b)] = n;
    } else {
        ok = false;
    }
    if (!ok) { Serial.printf("Inkade: unknown command '%s'\n", line); return; }
    if (strcmp(line, "show")) settingsChanged(modeSetting);
    else for (const String& info : DisplayMgr::getInstance().getDisplay().panelInfo().lines())
        Serial.println("Display: " + info);
    Serial.printf("Inkade settings: %s, black %u white %u, retarget %u%%, pair %u, policy %s, holds 0x%04X, "
                  "history %u, fps %s\n", v.mode == MODE_GRAYSCALE ? "gray" : "dither", v.blackPulses,
                  v.whitePulses, retargetPercent(v.gray), v.immediate, v.gray.scanPolicy ? "one" : "auto",
                  v.holds, v.adaptive.historyMode, v.showFps ? "shown" : "hidden");
    for (int from = 0; from < 4; ++from)
        Serial.printf("  from %c: K %u  D %u  L %u  W %u\n", SHADE[from], v.gray.dose[from][0],
                      v.gray.dose[from][1], v.gray.dose[from][2], v.gray.dose[from][3]);
    for (int r = 0; r < ROUTES; ++r)
        Serial.printf("  %s return %+d reverse %u%%\n", ROUTE_LABELS[r], v.adaptive.returnDelta[r],
                      v.adaptive.reversePercent[r]);
}
#endif
