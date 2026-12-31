#include "TouchFeedback.h"
#include "AppPaperboy.h"
#include "AppHeader.h"
#include <esp_heap_caps.h>
#include "FastRam.h"
#if defined(BOARD_LILYGO_T5S3_PRO) || defined(BOARD_SEEED_STICKY) || defined(BOARD_METALIO_EINK4_PLUS)
#include "ConsoleCore.h"
#include "RomFormat.h"
#include "RomStorage.h"
#include "Book32FS.h"
#include "DisplayMgr.h"
#include "InputMgr.h"
#include "AppMgr.h"
#include "BatteryMgr.h"
#include "WebMgr.h"
#include "GameViewport.h"
#include "NesViewport.h"
#include "NesCore.h"
#include "arduboy/ArduboyCore.h"
#include "arduboy/AvrCore.h"
#include "InkBoyUi.h"
#include "InkBoyLibraryUi.h"
#include <esp_timer.h>
#include <Preferences.h>
#include <WiFi.h>
#include <algorithm>
#include <esp_idf_version.h>
#if ESP_IDF_VERSION_MAJOR >= 5
#include <esp_memory_utils.h>
#else
#include <soc/soc_memory_types.h>
#endif
#include "NetworkWork.h"
#include "GamepadMgr.h"
#include "SoundMgr.h"
#include "InkBoyDrive.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include "MetalioBoard.h"
#include "MetalioAudio.h"
#include "MetalioControls.h"
#endif

namespace {
#if INKADE_INKBOY_VIDEO
#define INKBOY_GB_VIDEO_LOG "Inkade 2x: SSD1677 per-pixel drive, 20MHz, window 320x288"
#elif !INKADE_VIDEO_SCAN
#define INKBOY_GB_VIDEO_LOG "Inkade 3x: partial updates of the 480x432 window"
#elif defined(BOARD_METALIO_EINK4_PLUS)
#define INKBOY_GB_VIDEO_LOG "Inkade 3x: fixed Contrast, 6 pulses, 684 rows, 20MHz, window 480x432 (Metalio video scan)"
#else
#define INKBOY_GB_VIDEO_LOG "Inkade 3x: fixed Contrast, 6 pulses, 540 rows, 20MHz, window 480x432"
#endif

// Pause / saves screen geometry, shared by painting and hit testing.
struct PauseLayout {
    int left, width;            // full-width buttons
    int resumeY, resumeH;
    int slotY, slotStep, slotH; // four slots
    int saveX, loadX, slotButtonW;
    int exitY, exitH, restartY, restartH;
    int messageY, noteY;
    int confirmTextY, confirmNoteY, confirmY, confirmH, confirmW, confirmRightX;
    int systemLabelX;
};
#if INKADE_INKBOY_VIDEO
constexpr PauseLayout PAUSE = {20, 440, 110, 64, 200, 82, 64, 210, 340, 120,
                               560, 64, 640, 60, 718, 748, 250, 300, 420, 76, 210, 250, 330};
#elif defined(BOARD_METALIO_EINK4_PLUS)
// 668x1200 portrait: full-width (628) buttons, taller rows.
// Save is the right-hand column (always there), Load beside it.
constexpr PauseLayout PAUSE = {20, 628, 130, 84, 270, 110, 84, 470, 300, 158,
                               720, 90, 840, 84, 960, 1000, 300, 350, 480, 96, 300, 348, 450};
#else
constexpr PauseLayout PAUSE = {20, 480, 125, 70, 240, 90, 70, 225, 370, 130,
                               650, 75, 750, 70, 850, 900, 280, 330, 460, 80, 225, 275, 350};
#endif

// How a game is shown (AppPaperboy::_orientation): landscape is for playing
// with a gamepad. Metalio: a switch at the foot of the pause screen; LILYGO:
// beside Restart on the pause screen; Sticky: on the Display settings page.
constexpr const char* ORIENT_NAMES[3] = {"Portrait", "Landscape", "Landscape, flipped"};
#if defined(BOARD_METALIO_EINK4_PLUS)
constexpr int ORIENT_X = PAUSE.left, ORIENT_Y = 1050, ORIENT_W = PAUSE.width, ORIENT_H = 84;
constexpr int RESTART_W = PAUSE.width;
#elif !INKADE_INKBOY_VIDEO
constexpr const char* ORIENT_SHORT[3] = {"Portrait", "Landscape", "Flipped"};
constexpr int RESTART_W = (PAUSE.width - 12) / 2;
constexpr int ORIENT_X = PAUSE.left + RESTART_W + 12, ORIENT_Y = PAUSE.restartY;
constexpr int ORIENT_W = PAUSE.width - RESTART_W - 12, ORIENT_H = PAUSE.restartH;
#define INKADE_PAUSE_ORIENT 1
#else
constexpr int RESTART_W = PAUSE.width;
#endif
#if defined(BOARD_METALIO_EINK4_PLUS)
#define INKADE_PAUSE_ORIENT 1
#endif

#if INKADE_VIDEO_SCAN
// LILYGO and Metalio: the frame-rate switch shares the Resume row (Metalio:
// Resume 446 wide, the switch 170, its note below ends well above the slots).
constexpr int FPS_BUTTON_W = 170;
constexpr int RESUME_W = PAUSE.width - FPS_BUTTON_W - 12;
constexpr int FPS_BUTTON_X = PAUSE.left + PAUSE.width - FPS_BUTTON_W;
#else
constexpr int RESUME_W = PAUSE.width;
#endif

void label(Book32Display& d, const String& s, int x, int y, int size = 2) {
    d.setFont(nullptr); d.setTextSize(size); d.setTextColor(GxEPD_BLACK);
    d.setCursor(x, y); d.print(s); d.setTextSize(1);
}
bool inside(int x, int y, int l, int t, int w, int h) {
    return x >= l && y >= t && x < l+w && y < t+h;
}
uint8_t* allocateFrame(size_t bytes) {
    // Library-entry scratch buffers precede the persistent task stack and ROM
    // list allocations. Putting them in internal RAM splits its large block;
    // keep the internal heap available for the display worker and history.
    // openBook promotes these to internal RAM for GB only, after selection.
    uint8_t* frame = (uint8_t*)ps_calloc(bytes, 1);
    return frame ? frame : (uint8_t*)heap_caps_calloc(bytes, 1, BOOK32_FAST_RAM);
}
// Verify a complete temporary file before replacing the previous slot. The
// .bak also provides recovery if power is lost between the two FAT renames.
bool writeStateFile(const String& path, const uint8_t* data, size_t bytes) {
    String temp = path + ".tmp", backup = path + ".bak";
    File f = EbookFS.open(temp, "w");
    bool ok = f && f.write(data, bytes) == bytes;
    if (f) { f.flush(); f.close(); }
    if (!ok) return false;
    f = EbookFS.open(temp, "r");
    ok = f && f.size() == bytes;
    uint8_t check[512];
    for (size_t offset = 0; ok && offset < bytes; offset += sizeof(check)) {
        size_t count = std::min(sizeof(check), bytes - offset);
        ok = f.read(check, count) == count && memcmp(check, data + offset, count) == 0;
    }
    if (f) f.close();
    if (!ok) return false;
    bool previous = EbookFS.exists(path);
    if (previous) {
        if (EbookFS.exists(backup) && !EbookFS.remove(backup)) return false;
        if (!EbookFS.rename(path, backup)) return false;
    }
    if (EbookFS.rename(temp, path)) return true;
    if (previous) EbookFS.rename(backup, path);
    return false;
}
}

void AppPaperboy::start() {
    GamepadMgr::getInstance().reconnectSoon();  // the pad may have been off a while
    _storageOwned = RomStorage::acquire(RomStorage::Game);
    if (!_storageOwned) {
        _roms.clear(); _filtered.clear(); _systemMask=0; _message = "Upload busy. Go back and try again."; _redraw = true;
        InputMgr::getInstance().setCallback([this](InputAction a) { if (a == INPUT_SELECT || a == INPUT_BACK) back(); });
        InputMgr::getInstance().setTouchCallback([this](uint16_t x, uint16_t y) { if (y < 60) back(); });
        return;
    }
    NetworkWork::gate().pause();
    if (!NetworkWork::gate().idle()) {
        auto& display=DisplayMgr::getInstance().getDisplay();
        display.setFullWindow(); display.fillScreen(GxEPD_WHITE);
        label(display,"Preparing Inkade",30,180,3);
        label(display,"Finishing network activity...",30,250,2);
        display.refresh(false);
        Serial.println("Inkade: waiting for network owners before radio shutdown");
        while (!NetworkWork::gate().idle()) vTaskDelay(pdMS_TO_TICKS(10));
    }
    WebMgr::getInstance().stop();
    WiFi.setAutoReconnect(false);
    GamepadMgr::wifiOff();
    BatteryMgr::getInstance().setReaderActive(false);
    BatteryMgr::getInstance().resetIdleTimer();
    InputMgr::getInstance().setCallback([this](InputAction a) { keyAction(a); });
    InputMgr::getInstance().setTouchCallback([this](uint16_t x, uint16_t y) { tap(x, y); });
    loadPadMap();
    _controls = false; _capture = -1; _captureRelease = false;
#if INKADE_INKBOY_VIDEO
    _screen = SCREEN_LIBRARY;
    _display = InkadeSettings::Active();
    InkadeSettings::load(_display);  // defaults when the card has none
    DisplayMgr::getInstance().getDisplay().setGameSettings(_display.video);
    DisplayMgr::getInstance().getDisplay().setGameVcom(_display.vcomSteps);
#endif
    InputMgr::getInstance().setSerialHandler([this](const char* line) { serialCommand(line); });
    loadFrameRate();
    if (!_mutex) _mutex = xSemaphoreCreateMutex();
    if (!_frameMutex) _frameMutex = xSemaphoreCreateMutex();
    if (!_latest) _latest = allocateFrame(GameViewport::PACKED_BYTES);
    if (!_snapshot) _snapshot = allocateFrame(GameViewport::PACKED_BYTES);
    if (!_packedFrame) _packedFrame = allocateFrame(GameViewport::PACKED_BYTES);
    if (!_workFrame) _workFrame = allocateFrame(160 * 144);
    if (_mutex && _frameMutex && _latest && _snapshot && _packedFrame && _workFrame && !_task)
        createFastTask(run, "InkBoy", 12288, this, 1, &_task, 0);  // its stack never in the slow RTC region
    scan();
    if (!_task || !_latest || !_snapshot || !_packedFrame || !_workFrame) _message = "Not enough memory for emulator";
}

// LILYGO frame rate: 30 scans a second (default, about half the panel drive
// and drawing of 60) or 60 (smoother). The game runs at full speed either way.
void AppPaperboy::loadFrameRate() {
    Preferences prefs;
    _fpsCap30 = true; _orientation = 0;
    if (prefs.begin("inkade", true)) {
        _fpsCap30 = !prefs.getBool("fps60", false);
        _orientation = prefs.getUChar("orient", 0) % 3;
        prefs.end();
    }
}

void AppPaperboy::saveOrientation() {
    Preferences prefs;
    if (!prefs.begin("inkade", false)) return;
    prefs.putUChar("orient", _orientation);
    prefs.end();
}

// The drawing rotation while a game plays: the device's portrait one, or
// landscape (for a gamepad).
uint8_t AppPaperboy::playRotation() const {
    const uint8_t portrait = DisplayMgr::getInstance().getRotation();
    if (_orientation == 1) return 0;
    if (_orientation == 2) return 2;
    return portrait;
}

// Back to the device's own (portrait) rotation for menus.
void AppPaperboy::restoreRotation() {
    auto& d = DisplayMgr::getInstance().getDisplay();
    const int portrait = DisplayMgr::getInstance().getRotation();
    if (d.getRotation() != portrait) d.setRotation(portrait);
}

void AppPaperboy::saveFrameRate() {
    Preferences prefs;
    if (!prefs.begin("inkade", false)) return;
    prefs.putBool("fps60", !_fpsCap30);
    prefs.end();
    Serial.printf("Inkade: %s fps\n", _fpsCap30 ? "30" : "60");
}

// A game needs the full clock throughout.
bool AppPaperboy::allowsIdleCpu() {
    return !_playing;
}

// Serial test commands: "roms" lists the ROMs, "play N" starts the Nth,
// the rest are display settings (Sticky).
void AppPaperboy::serialCommand(const char* line) {
    int n = -1;
    if (!strcmp(line, "roms")) {
        for (unsigned i = 0; i < _roms.size(); ++i) Serial.printf("Inkade rom %u: %s\n", i, _roms[i].c_str());
        if (_roms.empty()) Serial.println("Inkade: no ROMs");
        return;
    }
    if (sscanf(line, "fps %d", &n) == 1) {
        _fpsCap30 = n == 30;
        saveFrameRate();
        Serial.printf("Inkade: display capped at %s fps\n", _fpsCap30 ? "30" : "60");
        return;
    }
    // Testing: the game's orientation (0 portrait, 1 landscape, 2 flipped),
    // from the next resume.
    if (sscanf(line, "orient %d", &n) == 1 && n >= 0 && n <= 2) {
        _orientation = n; saveOrientation();
        Serial.printf("Inkade: games shown %s\n", ORIENT_NAMES[_orientation]);
        if (_paused) _redraw = true;
#if INKADE_INKBOY_VIDEO
        if (_screen == SCREEN_SETTINGS) _redraw = true;
#endif
        return;
    }
    // Testing: hold buttons (Inkade bits, hex) for some milliseconds.
    unsigned bits = 0, ms = 0;
    if (sscanf(line, "pad %x %u", &bits, &ms) == 2) {
        _serialPad = bits; _serialPadUntil = millis() + ms;
        Serial.printf("Inkade: pad %02x for %u ms\n", bits, ms);
        return;
    }
    // Testing: the screen of an Arduboy game as text.
    if (!strcmp(line, "shot")) {
        uint8_t* pixels = static_cast<uint8_t*>(heap_caps_malloc_prefer(128 * 64, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT));
        if (!pixels) return;
        inkArduboyPixels(pixels);
        char row[129]; row[128] = 0;
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 128; ++x) row[x] = pixels[y * 128 + x] ? '#' : '.';
            Serial.println(row);
        }
        heap_caps_free(pixels);
        Serial.printf("Inkade AVR: awake %u%%, tone %u Hz\n", inkAvrBusyPercent(), inkAvrToneHz());
        return;
    }
    if (sscanf(line, "play %d", &n) == 1) {
        if (n < 0 || n >= int(_roms.size())) { Serial.println("Inkade: no such ROM"); return; }
        Serial.printf("Inkade: playing %s\n", _roms[n].c_str());
        _selectedSystem = inkRomSystem(_roms[n].c_str());
        filterRoms();
        openBook(_roms[n]);
        return;
    }
#if INKADE_INKBOY_VIDEO
    serialSetting(line);
#else
    Serial.printf("Inkade: unknown command '%s'\n", line);
#endif
}

void AppPaperboy::scan() {
    _roms.clear(); _page = 0; _systemMask=0;
    _message = "Add Game Boy or NES ROMs, or Arduboy .hex games, to /roms on SD.";
    if (romStorageReady()) {
        File dir = EbookFS.open("/roms");
        if (dir && dir.isDirectory()) {
            for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
                String name = f.name(); name = name.substring(name.lastIndexOf('/') + 1);
                InkSystem system=inkRomSystem(name.c_str());
#if INKADE_INKBOY_VIDEO
                // NES (256x240) does not fit the Sticky's 2x video window yet.
                if (system == INK_SYSTEM_NES) { f.close(); continue; }
#endif
                if (!f.isDirectory() && inkRomFilename(name.c_str()) && inkRomSizeValid(system,f.size()) && _roms.size() < 256) {
                    _roms.push_back("/roms/" + name); _systemMask|=1<<system;
                }
                f.close();
            }
        }
        if (dir) dir.close();
        std::sort(_roms.begin(), _roms.end(), [](const String& a,const String& b){ return strcasecmp(a.c_str(),b.c_str())<0; });
        if (!_roms.empty()) _message = "Tap a game to play or resume. Saves stay with each ROM.";
    }
    // Built-in Arduboy games head the list, with or without an SD card.
    for (unsigned i = 0; i < inkArduboyCount(); ++i) {
        _roms.insert(_roms.begin() + i, inkArduboyPath(i));
        _systemMask |= 1 << INK_SYSTEM_ARDUBOY;
    }
    if(!(_systemMask&(1<<_selectedSystem))) {
        _selectedSystem=INK_SYSTEM_NONE;
        for(int i=INK_SYSTEM_GB;i<=INK_SYSTEM_ARDUBOY;i++)if(_systemMask&(1<<i)){_selectedSystem=(InkSystem)i;break;}
    }
    filterRoms();
    _redraw = true;
}
void AppPaperboy::filterRoms() {
    _filtered.clear();_page=0;_cursor=0;
    for(unsigned i=0;i<_roms.size();i++)if(inkRomSystem(_roms[i].c_str())==_selectedSystem)_filtered.push_back(i);
}

size_t AppPaperboy::packedBytes() const {
    return _nesVideo ? NesViewport::PACKED_BYTES : GameViewport::PACKED_BYTES;
}
bool AppPaperboy::configureVideo(bool nes) {
    if (_nesVideo==nes) return true;
    const size_t bytes=nes ? NesViewport::PACKED_BYTES : GameViewport::PACKED_BYTES;
    uint8_t* latest=allocateFrame(bytes), *snapshot=allocateFrame(bytes), *packed=allocateFrame(bytes);
    if(!latest || !snapshot || !packed) { free(latest);free(snapshot);free(packed);return false; }
    // Called stopped, under the core lock, with the display's borrowed pointer
    // already released. Commit all three allocations together (or none).
    free(_latest);free(_snapshot);free(_packedFrame);
    _latest=latest;_snapshot=snapshot;_packedFrame=packed;
    _nesVideo=nes;_frameReady=false;_snapshotValid=false;
    return true;
}
void AppPaperboy::packVideo(uint8_t* destination) {
    if (_nesVideo) {
        unsigned pitch;const uint8_t* palette;
        const uint8_t* indexed=inkNesIndexedImage(&pitch,&palette);
        if(indexed) NesViewport::packIndexed(destination,indexed,pitch,palette,_gameRotation);
        else NesViewport::pack2x(destination,inkNesNativeImage(),_gameRotation);
    }
    else {
#if INKADE_INKBOY_VIDEO
        // InkBoy drive input: the 2-bit source (grayscale) or the Bayer-
        // dithered window (dithered).
        if (_display.video.showFps) InkBoyDrive::stampFps(_workFrame,_fpsShown.load());
        if (_display.video.mode == InkBoyDrive::MODE_GRAYSCALE)
            InkBoyDrive::packSource(destination,_workFrame,_gameRotation);
        else
            InkBoyDrive::packDithered(destination,_workFrame,_gameRotation);
#else
        GameViewport::pack(destination,_workFrame,_gameRotation);
#endif
    }
}

// Packed-frame byte that shows an all-white picture.
uint8_t AppPaperboy::whiteFill() const {
    if (_nesVideo) return 0;  // NES shade 0
#if INKADE_INKBOY_VIDEO
    if (_display.video.mode == InkBoyDrive::MODE_GRAYSCALE) return 0;  // 2-bit shade 0
#endif
    return 0xff;  // GB: bit 1 is white
}

// LILYGO: scans start at least 16.7 ms apart, as fast as the panel goes.
void AppPaperboy::waitForScanSlot(bool clean) {
    if (clean || !_lastScanStarted) return;
    const int32_t period = _fpsCap30 ? 33333 : 16667;
    int32_t remaining = period - int32_t(micros() - _lastScanStarted);
    // Sleep (the CPU idles) for whole milliseconds, then spin the rest.
    if (remaining > 1500) vTaskDelay(pdMS_TO_TICKS((remaining - 1000) / 1000));
    remaining = period - int32_t(micros() - _lastScanStarted);
    if (remaining > 0) delayMicroseconds(remaining);
}

void AppPaperboy::scanStarted(bool) { _lastScanStarted = micros(); }

void AppPaperboy::countFps(bool fresh) {
    if (fresh) ++_fpsCount;
    const unsigned long now = millis();
    if (now - _fpsAt >= 1000) {
        _fpsShown = uint8_t(std::min<unsigned long>(99, _fpsCount * 1000UL / (now - _fpsAt)));
        _fpsCount = 0; _fpsAt = now;
    }
}

bool AppPaperboy::save() {
    if (!_mutex || _savePath.isEmpty()) return true;
    xSemaphoreTake(_mutex, portMAX_DELAY);
    size_t size; uint8_t* ram = inkConsoleRam(&size);
    bool ok = true;
    if (ram && size && inkConsoleDirty()) {
        String temp = _savePath + ".tmp", backup = _savePath + ".bak";
        File f = EbookFS.open(temp, "w");
        ok = f && f.write(ram, size) == size;
        if (f) { f.flush(); f.close(); }
        if (ok && EbookFS.exists(_savePath)) {
            if (EbookFS.exists(backup)) EbookFS.remove(backup);
            ok = EbookFS.rename(_savePath, backup);
        }
        if (ok) ok = EbookFS.rename(temp, _savePath);
        if (ok) inkConsoleSaved();
    }
    if (ok && inkConsoleHasRtc()) {
        uint8_t state[INK_RTC_STATE_BYTES];
        if (inkConsoleRtcExport(state)) {
            String path = _savePath + ".rtc", temp = path + ".tmp", backup = path + ".bak";
            File f = EbookFS.open(temp, "w");
            ok = f && f.write(state, sizeof(state)) == sizeof(state);
            if (f) { f.flush(); f.close(); }
            if (ok && EbookFS.exists(path)) {
                if (EbookFS.exists(backup)) EbookFS.remove(backup);
                ok = EbookFS.rename(path, backup);
            }
            if (ok) ok = EbookFS.rename(temp, path);
        }
    }
    xSemaphoreGive(_mutex);
    return ok;
}

bool AppPaperboy::saveState(unsigned slot) {
    // Arduboy games have no save states, only their EEPROM (save()).
    if (inkConsoleSystem() == INK_SYSTEM_ARDUBOY) return slot == 0;
    if (!_mutex || _savePath.isEmpty() || slot > 3 || _coreFault) return false;
    xSemaphoreTake(_mutex, portMAX_DELAY);
    size_t size = inkConsoleStateSize();
    uint8_t* data = size ? (uint8_t*)ps_malloc(size) : nullptr;
    bool ok = data && inkConsoleStateExport(data, size);
    xSemaphoreGive(_mutex);
    if (ok) ok = writeStateFile(_savePath + ".state" + String(slot), data, size);
    free(data);
    if (ok) _slots[slot] = true;
    _message = ok ? (slot ? "Saved to slot " + String(slot) : "Automatic resume saved") : "Save failed; check SD card";
    Serial.printf("Inkade state %u: %s\n", slot, _message.c_str());
    return ok;
}

bool AppPaperboy::loadState(unsigned slot) {
    if (!_mutex || _savePath.isEmpty() || slot > 3) return false;
    xSemaphoreTake(_mutex, portMAX_DELAY);
    size_t size = inkConsoleStateSize();
    uint8_t* data = size ? (uint8_t*)ps_malloc(size) : nullptr;
    String path = _savePath + ".state" + String(slot);
    if (!EbookFS.exists(path)) path += ".bak";
    File f = EbookFS.open(path, "r");
    bool ok = data && f && f.size() == size && f.read(data, size) == size;
    if (f) f.close();
    _message = "Unreadable or incompatible save";
    if (ok) {
        ok = inkConsoleStateImport(data, size);
        if (!ok) _message = inkConsoleError();
    }
    free(data);
    if (ok) {
        inkConsoleImage(_workFrame);
        packVideo(_snapshot);
        _snapshotValid = true;
        _frameReady = false; // Discard a pending frame from BEFORE the load.
        _snapshotSequence = _producedSequence;
        _coreFault = false; _failed = false;
        _message = slot ? "Loaded slot " + String(slot) : "Resumed automatic save";
    }
    xSemaphoreGive(_mutex);
    Serial.printf("Inkade load %u: %s\n", slot, _message.c_str());
    return ok;
}

void AppPaperboy::inspectSlots() {
    for (unsigned i = 0; i < 4; ++i) {
        String path = _savePath + ".state" + String(i);
        _slots[i] = EbookFS.exists(path) || EbookFS.exists(path + ".bak");
    }
}
// Metalio: the frame's Game Boy / NES sound to the speaker (emulator task,
// under the core lock, after each frame). Silent at volume 0.
void AppPaperboy::streamAudio() {
#if defined(BOARD_METALIO_EINK4_PLUS)
    const uint8_t volume = _audioVolume.load();
    if (!volume) return;
    const int64_t started = esp_timer_get_time();
    size_t frames = 0; unsigned rate = 0;
    const int16_t* samples = inkConsoleAudio(&frames, &rate);
    if (samples && frames) MetalioAudio::stream(samples, frames, rate, volume);
    _audioUs.fetch_add(uint32_t(esp_timer_get_time() - started));
    _audioFrames.fetch_add(1);
#endif
}

// Silence now (pause, exit, another game, sleep); the next frame's sound
// starts the stream again.
void AppPaperboy::stopAudio() {
    SoundMgr::getInstance().tone(0);
#if defined(BOARD_METALIO_EINK4_PLUS)
    MetalioAudio::streamStop();
#endif
}

void AppPaperboy::pauseGame() {
    _playing = false; _buttons = 0;
    SoundMgr::getInstance().tone(0);
    if (_task) xTaskNotifyGive(_task);
    DisplayMgr::getInstance().getDisplay().setGameMode(false);
    restoreRotation();  // the pause screen is portrait
    xSemaphoreTake(_mutex, portMAX_DELAY); // Wait for a complete core frame.
    xSemaphoreGive(_mutex);
    stopAudio();  // after the last frame: nothing streams after this
    _paused = true; _confirmation = 0; _redraw = true;
    inspectSlots();
}
void AppPaperboy::resumeGame() {
    if (_coreFault) { _message = "Load a save or restart the game"; _redraw = true; return; }
    auto& d = DisplayMgr::getInstance().getDisplay();
    _paused = false; _confirmation = 0;
    _redraw = false; _forceClean = true; _lastScanStarted = 0;
    const uint8_t rotation = playRotation();
    if (rotation != _gameRotation) {
        // The shown picture is packed for one rotation: pack it again (the
        // emulator is stopped), and drop a frame packed the old way.
        xSemaphoreTake(_mutex, portMAX_DELAY);
        _gameRotation = rotation;
        if (_snapshotValid) packVideo(_snapshot);
        _frameReady = false;
        xSemaphoreGive(_mutex);
    }
    if (d.getRotation() != _gameRotation) d.setRotation(_gameRotation);
    paintGame(); d.refresh(false);
#if INKADE_INKBOY_VIDEO
    d.setGameSettings(_display.video);
    _nextImage = 0; _lastChange = esp_timer_get_time(); _analogOn = true;
#endif
    d.setGameMode(true);
    _fpsCount = 0; _fpsAt = millis();
    _lastStats = millis(); _frames = 0; _drawnFrames = 0; _updates = 0;
    _emulationUs = _packingUs = _overBudgetFrames = 0;
    _renderUs = _refreshUs = _regularUpdates = 0;
    _presentations.clearCounts();
    resetFrameTiming(); _playing = true;
    xTaskNotifyGive(_task);
}
void AppPaperboy::exitGame() {
    if (!_coreFault && (!saveState(0) || !save())) { _redraw = true; return; }
    xSemaphoreTake(_mutex,portMAX_DELAY);
    inkConsoleClose(); free(_rom); _rom=nullptr;
    if(_romFile)_romFile.close();
    xSemaphoreGive(_mutex);
    stopAudio();
    _savePath = ""; _paused = false; _confirmation = 0; _redraw = true;
    _message = _coreFault ? "Game stopped. Previous saves kept." : "Game saved. Tap it to resume.";
}

void AppPaperboy::stop() {
#if defined(BOARD_METALIO_EINK4_PLUS)
    InputMgr::getInstance().setGameKeys(false);
#endif
    if (!_storageOwned) {
        InputMgr::getInstance().clearCallback(); InputMgr::getInstance().clearTouchCallback(); return;
    }
    _playing = false; _buttons = 0;
    SoundMgr::getInstance().tone(0);
    if (_task) xTaskNotifyGive(_task); // Never leave a producer waiting on exit.
    // Neutralize pending video drive before SD saves or other blocking work.
    DisplayMgr::getInstance().getDisplay().setGameMode(false);
    if (!_savePath.isEmpty() && !_coreFault && (!saveState(0) || !save()))
        Serial.println("Inkade: save failed; previous saves preserved");
    if (_mutex) {
        xSemaphoreTake(_mutex, portMAX_DELAY);
        inkConsoleClose(); free(_rom); _rom = nullptr;
        if (_romFile) _romFile.close();
        // Emulation has stopped and this lock also waits for the last publish.
        // Return internal frame memory before Wi-Fi and the web UI restart.
        free(_latest); free(_snapshot); free(_workFrame); free(_packedFrame);
        _latest = _snapshot = _workFrame = _packedFrame = nullptr;
        _nesVideo = false;
        _frameReady = false;
        xSemaphoreGive(_mutex);
    }
    stopAudio();  // also on the way to sleep (stopForSleep)
    _savePath = "";
    _paused = false; _confirmation = 0;
    restoreRotation();
    GamepadMgr::getInstance().setRawMode(false);
#if INKADE_INKBOY_VIDEO
    _screen = SCREEN_LIBRARY;
    InputMgr::getInstance().clearSerialHandler();
#endif
    DisplayMgr::getInstance().getDisplay().setGameMode(false);
    InputMgr::getInstance().clearCallback();
    InputMgr::getInstance().clearTouchCallback();
    _storageOwned = false;
    RomStorage::release(RomStorage::Game);
    NetworkWork::gate().resume();
}

// Keys: the board's buttons and a Bluetooth gamepad's menu actions.
void AppPaperboy::keyAction(InputAction a) {
    if (_playing) {  // the pad itself is read raw while playing
        if (a == INPUT_SELECT || a == INPUT_BACK) back();
        return;
    }
    if (_controls) { controlsKey(a); return; }
#if INKADE_INKBOY_VIDEO
    if (_screen != SCREEN_LIBRARY) {
        if (a == INPUT_BACK) back();
        return;
    }
#endif
    if (_paused) {
        // Select resumes; Back saves and returns to the game list.
        if (a == INPUT_SELECT || (a == INPUT_BACK && _confirmation)) back();
        else if (a == INPUT_BACK) exitGame();
        return;
    }
    if (a == INPUT_NEXT || a == INPUT_PREV) {
        if (_filtered.empty()) return;
        if (_cursorShown) {
            const int n = _filtered.size();
            _cursor = (_cursor + (a == INPUT_NEXT ? 1 : n - 1)) % n;
        }
        _cursorShown = true;
        _page = _cursor / InkBoyLibraryUi::ROWS;
        _redraw = true;
    } else if (a == INPUT_SELECT) {
        if (_cursorShown && _cursor < _filtered.size()) openBook(_roms[_filtered[_cursor]]);
        else if (!_filtered.empty()) { _cursorShown = true; _redraw = true; }
    } else if (a == INPUT_BACK) {
        back();
    }
}

void AppPaperboy::back() {
    if (_controls) { controlsBack(); return; }
#if INKADE_INKBOY_VIDEO
    if (_screen == SCREEN_SETTINGS) {
        if (_settingsPage != PAGE_MAIN) _settingsPage = PAGE_MAIN;
        else _screen = SCREEN_LIBRARY;
        _redraw = true;
        return;
    }
#endif
    if (_playing) { _message = ""; pauseGame(); }
    else if (_paused && _confirmation) { _confirmation = 0; _redraw = true; }
    else if (_paused) resumeGame();
    else AppMgr::getInstance().switchTo(0);
}

void AppPaperboy::openBook(const String& path) {
    if (!_task || !_latest || !_snapshot || !_packedFrame || !_workFrame) return;
    BatteryMgr::getInstance().resetIdleTimer();  // load and play at the full clock
    if (!_savePath.isEmpty() && !save()) { _message = "Save failed; cannot change games"; _redraw = true; return; }
    auto& d = DisplayMgr::getInstance().getDisplay();
    InkSystem selected=inkRomSystem(path.c_str());
    d.setFullWindow(); d.fillScreen(GxEPD_WHITE); label(d,"Inkade",30,100,4);
    label(d,"Opening your game",30,205,3);
    label(d,String(inkSystemName(selected))+" emulator",30,264,2);
    String title=path.substring(path.lastIndexOf('/')+1);if(title.length()>38)title=title.substring(0,35)+"...";
    label(d,title,30,310,2);label(d,"Loading ROM and checking saved progress...",30,386,1);d.refresh(false);
    // Built-in Arduboy games have no ROM file: `bytes` is the game's index.
    const int builtIn = selected == INK_SYSTEM_ARDUBOY ? inkArduboyFind(path.c_str()) : -1;
    File f = builtIn < 0 ? EbookFS.open(path, "r") : File();
    const size_t bytes = builtIn >= 0 ? size_t(builtIn) : f ? f.size() : 0;
    if (builtIn < 0 && !inkRomSizeValid(selected,bytes)) { _message = "Invalid ROM size for this system"; _redraw = true; return; }
    xSemaphoreTake(_mutex, portMAX_DELAY);
    inkConsoleClose(); free(_rom); _rom = nullptr;
    stopAudio();  // the previous game's sound ends here
    // No renderer may retain a borrowed frame while changing its allocation.
    // Keep the larger NES allocations in PSRAM, leaving internal RAM
    // available for display DMA. GB retains its internal-first preference.
    d.setGameMode(false);
    if(!configureVideo(selected==INK_SYSTEM_NES)) {
        if (_romFile) _romFile.close();
        if (f) f.close();
        _savePath="";_message="Not enough NES video memory";_redraw=true;
        xSemaphoreGive(_mutex);return;
    }
    d.setNesGame(_nesVideo);
    auto placeFrame = [selected](uint8_t*& frame, size_t size) {
#if defined(BOARD_METALIO_EINK4_PLUS)
        const bool wantInternal=false;  // PSRAM: internal RAM is for Wi-Fi, Bluetooth, sound, SD
        (void)selected;
#else
        const bool wantInternal=selected==INK_SYSTEM_GB;
#endif
        if (esp_ptr_internal(frame)==wantInternal) return;
        uint8_t* replacement=wantInternal ?
            (uint8_t*)heap_caps_calloc(size,1,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT) :
            (uint8_t*)ps_calloc(size,1);
        if (replacement) { free(frame);frame=replacement; }
    };
    placeFrame(_latest,packedBytes());
    placeFrame(_snapshot,packedBytes());
    placeFrame(_packedFrame,packedBytes());
    placeFrame(_workFrame,160*144);
    if (_romFile) _romFile.close();
    bool banked = selected==INK_SYSTEM_GB && bytes > 4U * 1024U * 1024U;
    size_t loaded = banked ? 16384 : bytes;
    _rom = builtIn < 0 ? (uint8_t*)ps_malloc(loaded) : nullptr;
    bool readOk = builtIn >= 0 || (_rom && f.read(_rom, loaded) == loaded);
    bool ok = readOk;
    if (ok && banked) {
        _romFile = f;
        ok = inkConsoleOpen(selected,_rom, bytes, [](void* context, size_t offset, uint8_t* out, size_t count) {
            File* file = static_cast<File*>(context);
            return file->seek(offset) && file->read(out, count) == count;
        }, &_romFile);
    } else {
        if (f) f.close();
        if (ok) ok = inkConsoleOpen(selected,_rom, bytes,nullptr,nullptr);
    }
    if (ok) {
        // A built-in game saves its EEPROM to /roms when there is a card.
        if (builtIn >= 0 && romStorageReady() && !EbookFS.exists("/roms")) EbookFS.mkdir("/roms");
        _savePath = builtIn >= 0 && !romStorageReady() ? String() : path + ".inkdeck.sav";
        size_t size; uint8_t* ram = inkConsoleRam(&size);
        String source = EbookFS.exists(_savePath) ? _savePath : _savePath + ".bak";
        if (ram && size && EbookFS.exists(source)) {
            File saved = EbookFS.open(source, "r");
            if (!saved || saved.size() != size || saved.read(ram, size) != size) {
                _message = "Invalid save file; left untouched"; ok = false;
            }
            if (saved) saved.close();
        }
        if (ok && inkConsoleHasRtc()) {
            String rtcPath = _savePath + ".rtc";
            String source = EbookFS.exists(rtcPath) ? rtcPath : rtcPath + ".bak";
            if (EbookFS.exists(source)) {
                uint8_t state[INK_RTC_STATE_BYTES]; File rtc = EbookFS.open(source, "r");
                if (!rtc || rtc.size() != sizeof(state) || rtc.read(state, sizeof(state)) != sizeof(state) || !inkConsoleRtcImport(state)) {
                    _message = "Invalid RTC save; left untouched"; ok = false;
                }
                if (rtc) rtc.close();
            }
        }
        inkConsoleSaved();
    } else _message = !_rom && builtIn < 0 ? "Not enough ROM memory" : !readOk ? "Could not read ROM from SD" : inkConsoleError();
    _producedSequence = _latestSequence = _snapshotSequence = 0;
    _snapshotValid = false;
    xSemaphoreGive(_mutex);
    _failed = false; _frameReady = false;
    if (ok) {
        _gameRotation = playRotation(); // Stable while playing (resumeGame sets it).
        _gamePeriodUs=inkConsolePeriod();
        memset(_snapshot, whiteFill(), packedBytes()); // NES shade 0 / GB bit 1 are white.
        _coreFault = false; _paused = false; _confirmation = 0;
        inspectSlots();
        bool autoFailed = _slots[0] && !loadState(0);
        // Without the fast video scan every new frame is a partial update of
        // the game window (refreshGame(clean, false)); refreshGame(smooth)
        // returning false also falls back to that.
        _videoEnabled = INKADE_VIDEO_SCAN || INKADE_INKBOY_VIDEO;
        _redraw = false;
        _forceClean = true; // Establish the first game frame at full contrast.
        _renderUs = _refreshUs = _regularUpdates = 0;
        _emulationUs = _packingUs = _overBudgetFrames = 0;
        _lastScanStarted = 0;
        _presentations.reset();
        resetFrameTiming();
        Serial.println(_nesVideo ? "Inkade NES 2x: native 256x240, window 512x480, four shades, fixed Contrast" :
                                  INKBOY_GB_VIDEO_LOG);
#if defined(BOARD_METALIO_EINK4_PLUS)
        // Sound on the speaker / earbuds, at the touch-sound volume.
        const char* audio = inkConsoleSystem() == INK_SYSTEM_GB ? "grayscale, sound: APU 44.1 kHz -> 16 kHz speaker" :
                            inkConsoleSystem() == INK_SYSTEM_NES ? "grayscale, sound: APU 16 kHz speaker" :
                                                                   "sound: beeper tones";
#else
        const char* audio = "grayscale, no audio";
#endif
        Serial.printf("Game core: %s; %u us/frame (%s); CPU %u MHz\n",inkConsoleName(),_gamePeriodUs,audio,getCpuFrequencyMhz());
        _lastClean = _lastStats = millis(); _frames = 0; _drawnFrames = 0; _updates = 0;
        if (autoFailed) { _paused = true; _redraw = true; }
        else resumeGame();
    } else {
        Serial.printf("Inkade load failed: %s\n", _message.c_str());
        xSemaphoreTake(_mutex, portMAX_DELAY);
        inkConsoleClose(); free(_rom); _rom = nullptr;
        if (_romFile) _romFile.close();
        xSemaphoreGive(_mutex);
        _savePath = ""; _redraw = true;
    }
}

void AppPaperboy::tap(uint16_t x, uint16_t y) {
    if (_controls) { controlsTap(x, y); return; }
#if INKADE_INKBOY_VIDEO
    if (_screen == SCREEN_SETTINGS) { settingsTap(x, y); return; }
    if (!_playing && !_paused && y < 60 && x >= InkBoyLibraryUi::SETTINGS_X) { openSettings(); return; }
#endif
    if (!_playing && !_paused && InkBoyLibraryUi::controlsAt(x, y)) { openControls(); return; }
    // The header: Home in the library, Back (resume) on the pause screen.
    if (y < (_playing && _nesVideo ? NesViewport::Y : InkBoyLibraryUi::HEADER_TAP) ||
        (!_playing && AppHeader::hit(x, y))) { back(); return; }
    if (_paused) {
        const PauseLayout& p = PAUSE;
        if (_confirmation) {
            if (inside(x,y,p.left,p.confirmY,p.confirmW,p.confirmH)) { _confirmation = 0; _redraw = true; }
            else if (inside(x,y,p.confirmRightX,p.confirmY,p.confirmW,p.confirmH)) {
                uint8_t action = _confirmation; _confirmation = 0;
                if (action == 1) saveState(_selectedSlot);
                else if (action == 2) { if (loadState(_selectedSlot)) { resumeGame(); return; } }
                else {
                    xSemaphoreTake(_mutex, portMAX_DELAY);
                    bool ok = inkConsoleRestart();
                    _frameReady = false; _snapshotValid = false;
                    memset(_snapshot, whiteFill(), packedBytes());
                    xSemaphoreGive(_mutex);
                    _coreFault = !ok;
                    if (ok) { resumeGame(); return; }
                    _message = inkConsoleError();
                }
                _redraw = true;
            }
        } else if (inside(x,y,p.left,p.resumeY,RESUME_W,p.resumeH)) resumeGame();
#if INKADE_PAUSE_ORIENT
        else if (inside(x,y,ORIENT_X,ORIENT_Y,ORIENT_W,ORIENT_H)) {
            _orientation = (_orientation + 1) % 3;
            saveOrientation();
            _redraw = true;
        }
#endif
#if INKADE_VIDEO_SCAN
        else if (inside(x,y,FPS_BUTTON_X,p.resumeY,FPS_BUTTON_W,p.resumeH)) {
            _fpsCap30 = !_fpsCap30;
            saveFrameRate();
            _redraw = true;
        }
#endif
        else if (inkConsoleSystem() == INK_SYSTEM_ARDUBOY) {  // only Resume and Exit
            if (inside(x,y,p.left,p.exitY,p.width,p.exitH)) exitGame();
        }
        else if (y >= p.slotY && y < p.slotY + 4 * p.slotStep) {
            unsigned slot = (y - p.slotY) / p.slotStep;
            if ((y - p.slotY) % p.slotStep < p.slotH) {
                _selectedSlot = slot;
#if defined(BOARD_METALIO_EINK4_PLUS)
                const int loadX = (slot ? p.loadX : p.saveX) - 8, saveX = p.saveX - 8;  // as drawn
#else
                const int loadX = p.loadX, saveX = p.saveX;
#endif
                if (x >= loadX && x < loadX + p.slotButtonW && _slots[slot]) _confirmation = 2;
                else if (x >= saveX && x < saveX + p.slotButtonW && slot && !_coreFault) {
                    if (_slots[slot]) _confirmation = 1; else saveState(slot);
                }
                _redraw = true;
            }
        } else if (inside(x,y,p.left,p.exitY,p.width,p.exitH)) { exitGame(); }
        else if (inside(x,y,p.left,p.restartY,RESTART_W,p.restartH)) { _confirmation = 3; _redraw = true; }
        return;
    }
    if (_playing) {
        // A manual recovery for accumulated ghosting, without clearing the
        // touch controls or restarting emulation. Page/game taps aren't keys.
        const bool land = GameViewport::landscape(_gameRotation);
        const int gx = _nesVideo ? (land ? NesViewport::LX : NesViewport::X) : (land ? GameViewport::LX : GameViewport::X);
        const int gy = _nesVideo ? (land ? NesViewport::LY : NesViewport::Y) : (land ? GameViewport::LY : GameViewport::Y);
        if (_nesVideo ? inside(x,y,gx,gy,NesViewport::W,NesViewport::H) :
                        inside(x,y,gx,gy,GameViewport::W,GameViewport::H)) {
#if INKADE_INKBOY_VIDEO
            // The Sticky's per-pixel drive has no cleaning scan: hold the game
            // while a full refresh cleans the whole panel, then carry on.
            if (_coreFault) return;
            _playing = false; _buttons = 0;
            if (_task) xTaskNotifyGive(_task);
            DisplayMgr::getInstance().getDisplay().setGameMode(false);
            xSemaphoreTake(_mutex, portMAX_DELAY); // Wait for a complete core frame.
            xSemaphoreGive(_mutex);
            stopAudio();
            resumeGame();
#else
            _forceClean = true;
#endif
            return;
        }
#if defined(BOARD_METALIO_EINK4_PLUS)
        back();  // no touch controls: any other tap opens the pause menu
#else
        if (land) back();  // landscape has no touch controls either
#endif
        return; // held/multi-touch game controls are sampled separately
    }
    InkSystem tab=InkBoyLibraryUi::tabAt(_systemMask,x,y);
    if(tab!=INK_SYSTEM_NONE){if(tab!=_selectedSystem){_selectedSystem=tab;filterRoms();_redraw=true;}return;}
    int row=InkBoyLibraryUi::rowAt(x,y);
    if(row>=0) {
        unsigned index=_page*InkBoyLibraryUi::ROWS+row;
        if(index<_filtered.size())openBook(_roms[_filtered[index]]);
    } else {
        const int nav = InkBoyLibraryUi::navAt(x,y);
        if (nav < 0) return;
        if (nav==0&&_page) --_page;
        else if (nav==2&&(_page+1)*InkBoyLibraryUi::ROWS<_filtered.size()) ++_page;
        else if (nav==1) scan();
        _redraw = true;
    }
}

void AppPaperboy::resetFrameTiming() {
    // Opening a game or entering the safety fallback waits only for current
    // emulation, never for a VSYNC while holding this mutex.
    xSemaphoreTake(_mutex, portMAX_DELAY);
#if INKADE_INKBOY_VIDEO
    // InkBoy: the emulator keeps its own 59.7 fps clock; the display samples
    // the newest finished frame on its 33.3 ms image clock.
    _scanSynchronized = false;
#else
    _scanSynchronized = _videoEnabled;
#endif
    _frameClock.reset(_producedSequence,_gamePeriodUs);
    _requestedFrame = _frameClock.target();
    xSemaphoreGive(_mutex);
    if (_task) xTaskNotifyGive(_task);
}

void AppPaperboy::requestNextFrame(bool maintenance) {
    if (!_videoEnabled || !_playing) return;
    _requestedFrame = _frameClock.boundary(esp_timer_get_time(), maintenance);
    xTaskNotifyGive(_task);
}

void AppPaperboy::run(void* argument) {
    auto* app = static_cast<AppPaperboy*>(argument);
    int64_t next = esp_timer_get_time();
    bool previousSync = false;
    for (;;) {
        if (!app->_playing || app->_scanSynchronized) {
            // Coalesce old boundaries; always read the newest cumulative target.
            // Timeout is only for lifecycle checks, not an independent frame clock.
            if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50))) continue;
        }
        if (!app->_playing) { next = esp_timer_get_time(); continue; }
        xSemaphoreTake(app->_mutex, portMAX_DELAY);
        const bool synchronized = app->_scanSynchronized;
        if (synchronized != previousSync) next = esp_timer_get_time();
        previousSync = synchronized;
        // Bound each work batch so stop/save can acquire the core lock promptly.
        // Catch-up executes every core frame; only presentation may skip frames.
#if defined(BOARD_METALIO_EINK4_PLUS)
        // A Metalio scan took 37 ms (2.24 Game Boy frames; 28 ms queued, at
        // 30 scans a second): with at most two per batch the game ran 10% slow
        // (and its sound 10% low). Three keep up with the 59.7 fps clock.
        constexpr uint32_t BATCH = 3;
#else
        constexpr uint32_t BATCH = 2;
#endif
        const uint32_t due = synchronized ?
            std::min(BATCH, app->_requestedFrame.load() - app->_producedSequence) : 1;
        for (uint32_t frame = 0; frame < due && app->_playing; ++frame) {
            const int64_t coreStarted = esp_timer_get_time();
            // Draw only frames the display will show (InkBoy): in a batch the
            // last one; on the free-running clock, the last to finish before
            // the display's next image deadline.
            bool shown = frame + 1 == due;
            // The Sticky draws every frame, as in 1.4.8: skipping the ones its
            // panel would not sample (tried for 1.4.9) came with heavy ghosting.
            if (!synchronized) shown = true;
            if (!shown) {
                if (inkConsoleFrameHidden(app->_buttons.load(), app->_nesVideo ? nullptr : app->_workFrame)) {
                    app->_emulationUs.fetch_add(esp_timer_get_time() - coreStarted);
                    ++app->_producedSequence;
                    ++app->_frames;
#if BOOK32_HAS_BUZZER || BOOK32_HAS_SPEAKER
                    SoundMgr::getInstance().tone(inkConsoleSystem() == INK_SYSTEM_ARDUBOY ? inkArduboyToneHz() : 0);
#endif
                    app->streamAudio();
                } else { app->_failed = true; app->_playing = false; }
                continue;
            }
            if (inkConsoleFrame(app->_buttons.load(), app->_nesVideo ? nullptr : app->_workFrame)) {
                const uint32_t workUs = esp_timer_get_time() - coreStarted;
                app->_emulationUs.fetch_add(workUs);
                const uint32_t sequence = ++app->_producedSequence;
                // Keep image preparation off the scan-driving core.
                const int64_t packingStarted = esp_timer_get_time();
                app->packVideo(app->_packedFrame);
                const uint32_t packingUs = esp_timer_get_time() - packingStarted;
#if BOOK32_HAS_BUZZER || BOOK32_HAS_SPEAKER
                // The Arduboy's one-voice beeper fits the piezo buzzer.
                SoundMgr::getInstance().tone(inkConsoleSystem() == INK_SYSTEM_ARDUBOY ? inkArduboyToneHz() : 0);
#endif
                app->streamAudio();
                app->_packingUs.fetch_add(packingUs);
                // Drawing + packing cost of a shown frame, smoothed.
                app->_frameCostUs = (app->_frameCostUs * 7 + int64_t(workUs + packingUs)) / 8;
                // Publish only complete pictures at scan boundaries.
                xSemaphoreTake(app->_frameMutex, portMAX_DELAY);
                std::swap(app->_latest, app->_packedFrame);
                app->_latestSequence = sequence;
                app->_frameReady = true;
                xSemaphoreGive(app->_frameMutex);
                ++app->_drawnFrames;
                if (workUs + packingUs > app->_gamePeriodUs) app->_overBudgetFrames.fetch_add(1);
                ++app->_frames;
            } else { app->_failed = true; app->_playing = false; }
        }
        xSemaphoreGive(app->_mutex);
        if (synchronized) {
            // A slow core always has a queued scan notification: taking it
            // does NOT block, so IDLE0 would otherwise starve and trip TWDT.
            // Actually block for a tick, outside both locks. taskYIELD alone
            // cannot run the lower-priority idle task. Keep the watchdog on.
            vTaskDelay(1);
            continue;
        }
        next += app->_gamePeriodUs;
        int64_t remaining = next - esp_timer_get_time();
        if (remaining < -100000) next = esp_timer_get_time();
        vTaskDelay(std::max(TickType_t(1),pdMS_TO_TICKS(remaining > 1000 ? remaining / 1000 : 1)));
    }
}

void AppPaperboy::update() {
    if (_failed.exchange(false)) {
        _coreFault = true;
        _message = inkConsoleError();
        Serial.printf("Inkade stopped: %s\n", _message.c_str());
        pauseGame();
    }
    // A Bluetooth gamepad drives the game directly while playing (through
    // the Controls mapping), and navigates menus (key actions) otherwise.
    // The Controls screen also reads it raw while capturing a button.
    GamepadMgr& pad = GamepadMgr::getInstance();
    if (_controls) updateControls();
    pad.setRawMode(_playing || (_controls && (_capture >= 0 || _captureRelease)));
    const uint16_t padButtons = _playing ? pad.padButtons() : 0;
    const HidGamepad::Keys keys = _playing ? pad.keys() : HidGamepad::Keys();
    const bool padHome = PadMapping::pauses(_padMap, padButtons) || KeyMapping::pauses(_keyMap, keys);
    if (padHome && !_padHomeHeld) { _padHomeHeld = true; back(); return; }  // Home pauses
    _padHomeHeld = padHome;
#if defined(BOARD_METALIO_EINK4_PLUS)
    InputMgr::getInstance().setGameKeys(_playing);
    {
        // Game sound follows the touch-sound volume (the volume keys work in
        // game); the amplifier stays on while it plays.
        auto& controls = MetalioControls::instance();
        const uint8_t volume = controls.settings().volume;
        if (!volume && _audioVolume.load()) MetalioAudio::streamStop();
        _audioVolume = _playing ? volume : 0;
        if (_playing && MetalioAudio::streaming()) controls.holdAmplifier();
    }
#endif
    if (!_playing) return;
    InputMgr::TouchPoint points[5];
    uint8_t count = InputMgr::getInstance().heldTouches(points);
    uint16_t buttons=0;
    // Landscape is played with a gamepad: no touch controls on screen.
    for (uint8_t i = 0; i < count && !GameViewport::landscape(_gameRotation); ++i) {
        int x = points[i].x, y = points[i].y;
        buttons |= InkBoyUi::buttonsAt(x,y,inkConsoleSystem());
    }
#if defined(BOARD_SEEED_STICKY)
    // The side keys double as A and B while held, alongside the touch pad.
    if (digitalRead(PIN_BUTTON_UP) == LOW) buttons |= 1;
    if (digitalRead(PIN_BUTTON_DOWN) == LOW) buttons |= 2;
#endif
    // Pad: the Controls mapping, in the Game Boy / NES button bit order.
    buttons |= PadMapping::gameButtons(_padMap, padButtons) | KeyMapping::gameButtons(_keyMap, keys);
    if ((int32_t)(millis() - _serialPadUntil) < 0) buttons |= _serialPad;
    _buttons = buttons;
    if (buttons) BatteryMgr::getInstance().resetIdleTimer();
    if (millis() - _lastStats >= 5000) {
        float seconds = (millis() - _lastStats) / 1000.f;
        const unsigned frames = _frames.exchange(0);
        const unsigned drawn = _drawnFrames.exchange(0);
        const uint32_t work = _emulationUs.exchange(0), packing = _packingUs.exchange(0), slow = _overBudgetFrames.exchange(0);
        Serial.printf("Inkade %dx %s: emulator %.1f fps; rendered %.1f fps; core %.2f + pack %.2f ms (%u slow); panel %.1f scans/s; handoff %.2f ms; drive %.2f ms\n",
                      _nesVideo ? NesViewport::SCALE : GameViewport::SCALE, modeLabel(), frames/seconds, drawn/seconds,
                      frames ? work/(1000.f*frames) : 0, frames ? packing/(1000.f*frames) : 0, slow, _updates/seconds,
                      _regularUpdates ? _renderUs / (1000.f * _regularUpdates) : 0,
                      _regularUpdates ? _refreshUs / (1000.f * _regularUpdates) : 0);
        Serial.printf("Inkade frame sync: %s; fresh %u; repeated %u; skipped %u; maintenance %u; frame %u\n",
                      _videoEnabled ? "scan-boundary" : "native-clock fallback", _presentations.fresh,
                      _presentations.repeated, _presentations.skipped, _presentations.maintenance, _snapshotSequence);
        Serial.printf("Inkade presentation: %.1f distinct frames/s\n",_presentations.fresh/seconds);
#if defined(BOARD_METALIO_EINK4_PLUS)
        {
            const uint32_t audioUs = _audioUs.exchange(0), audioFrames = _audioFrames.exchange(0);
            uint32_t underruns, dropped, buffered;
            MetalioAudio::streamStats(underruns, dropped, buffered);
            Serial.printf("Inkade sound: %.3f ms/frame (%s); volume %u; buffered %u ms; underruns %u; dropped %u samples\n",
                          audioFrames ? audioUs / (1000.f * audioFrames) : 0.f,
                          MetalioAudio::streaming() ? "playing" : "off", unsigned(_audioVolume.load()),
                          unsigned(buffered / 16), unsigned(underruns), unsigned(dropped));
        }
#endif
        _presentations.clearCounts();
        _renderUs = _refreshUs = _regularUpdates = 0;
        _updates = 0; _lastStats = millis();
    }
}

void AppPaperboy::paintGame() {
    auto& d = DisplayMgr::getInstance().getDisplay();
    d.setFullWindow(); d.fillScreen(GxEPD_WHITE);
    if (GameViewport::landscape(d.getRotation())) {
        label(d, "< Pause / saves", 20, 24);
        InkBoyUi::drawLandscape(d, inkConsoleSystem(), inkConsoleName());
        return;
    }
#if !defined(BOARD_METALIO_EINK4_PLUS)  // there: the large panel below the game
    label(d, "< Pause / saves", 20, 24);
#endif
    label(d, inkConsoleName(), PAUSE.systemLabelX, 24, 1);
    InkBoyUi::draw(d,inkConsoleSystem());
}

void AppPaperboy::paintPause() {
    auto& d = DisplayMgr::getInstance().getDisplay();
    d.setGameMode(false); d.setFullWindow(); d.fillScreen(GxEPD_WHITE);
    // Back (to the game) in the shared header's place.
    AppHeader::drawButton(d, AppHeader::BACK);
#if defined(BOARD_METALIO_EINK4_PLUS)
    label(d, "Game saves", AppHeader::titleX(), 30, 4);
#else
    label(d, "Game saves", 20, 85, 3);
#endif
#if defined(BOARD_METALIO_EINK4_PLUS)
    // Centred labels; bold (thick-bordered) for the main action.
    auto button = [&](const String& text, int x, int y, int w, int h, bool bold = false) {
        TouchFeedback::add(x, y, w, h, 10);
        for (int i = 0; i < (bold ? 3 : 1); ++i) d.drawRoundRect(x+i,y+i,w-2*i,h-2*i,10,GxEPD_BLACK);
        label(d,text,x+(w-int(text.length())*12)/2,y+(h-16)/2);
    };
#else
    auto button = [&](const String& text, int x, int y, int w, int h, bool = false) {
        TouchFeedback::add(x, y, w, h, 8);
        d.drawRoundRect(x,y,w,h,8,GxEPD_BLACK); label(d,text,x+14,y+(h-16)/2);
    };
#endif
    const PauseLayout& p = PAUSE;
    if (_confirmation) {
        label(d, _confirmation == 1 ? "Replace this save slot?" :
                 _confirmation == 2 ? "Load this save state?" : "Restart from the title screen?", p.left, p.confirmTextY);
        label(d, _confirmation == 2 ? "Unsaved play will be discarded." :
                 _confirmation == 3 ? "Existing slots are kept." : "The old slot will be replaced.", p.left, p.confirmNoteY);
        button("Cancel",p.left,p.confirmY,p.confirmW,p.confirmH);
        button("Confirm",p.confirmRightX,p.confirmY,p.confirmW,p.confirmH);
    } else {
        button("Resume game",p.left,p.resumeY,RESUME_W,p.resumeH,true);
#if INKADE_VIDEO_SCAN
        button(_fpsCap30 ? "30 fps" : "60 fps",FPS_BUTTON_X,p.resumeY,FPS_BUTTON_W,p.resumeH);
        label(d,_fpsCap30 ? "Saves battery" : "Smoother",FPS_BUTTON_X,p.resumeY+p.resumeH+8,InkBoyLibraryUi::SMALL_TEXT);
#endif
#if defined(BOARD_METALIO_EINK4_PLUS)
        button(String("Screen: ") + ORIENT_NAMES[_orientation],ORIENT_X,ORIENT_Y,ORIENT_W,ORIENT_H);
#elif INKADE_PAUSE_ORIENT
        button(String("Screen: ") + ORIENT_SHORT[_orientation],ORIENT_X,ORIENT_Y,ORIENT_W,ORIENT_H);
#endif
        if (inkConsoleSystem() == INK_SYSTEM_ARDUBOY) {
            // The game keeps its own saves (its EEPROM, stored on the card).
            label(d,"This Arduboy game saves its own progress.",p.left,p.slotY+10);
            label(d,"Save slots are for Game Boy and NES games.",p.left,p.slotY+37);
            button("Save & exit to ROM list",p.left,p.exitY,p.width,p.exitH);
            label(d,_message,p.left,p.messageY);
            d.refresh(false);
            return;
        }
        for (unsigned i = 0; i < 4; ++i) {
            int y = p.slotY + i*p.slotStep;
#if defined(BOARD_METALIO_EINK4_PLUS)
            // Each slot a card; its buttons inside, Load where Save would be
            // for Auto resume (which can't be saved by hand).
            d.drawRoundRect(p.left,y-8,p.width,p.slotH+16,10,GxEPD_BLACK);
            label(d, i ? "Slot " + String(i) : "Auto resume",p.left+16,y+14);
            label(d,_slots[i] ? "Saved" : "Empty",p.left+16,y+48);
            if (i) button("Save",p.saveX-8,y+6,p.slotButtonW,p.slotH-12);
            if (_slots[i]) button("Load",(i ? p.loadX : p.saveX)-8,y+6,p.slotButtonW,p.slotH-12);
#else
            label(d, i ? "Slot " + String(i) : "Auto resume",p.left,y+10);
            label(d,_slots[i] ? "Saved" : "Empty",p.left,y+37);
            if (i) button("Save",p.saveX,y,p.slotButtonW,p.slotH);
            if (_slots[i]) button("Load",p.loadX,y,p.slotButtonW,p.slotH);
#endif
        }
        button("Save & exit to ROM list",p.left,p.exitY,p.width,p.exitH);
        button("Restart game",p.left,p.restartY,RESTART_W,p.restartH);
        label(d,_message,p.left,p.messageY);
        label(d,"Auto resume saves on exit / sleep.",p.left,p.noteY);
    }
    d.refresh(false);
}

void AppPaperboy::draw() {
    auto& d = DisplayMgr::getInstance().getDisplay();
#if INKADE_INKBOY_VIDEO
    if (_playing) { drawStickyGame(); return; }
#endif
    if (_playing) {
        bool repaint = _redraw || _forceClean;
        if (_redraw) { paintGame(); d.refresh(false); _redraw = false; _forceClean = true; }
        bool clean = _forceClean; // No timer: tap the game window to clean it.
        // Wait BEFORE latching the target, so a frame that finishes near the
        // deadline can still be used. The old snapshot's DMA is already drained.
        if (_videoEnabled) waitForScanSlot(clean);
        uint32_t started = micros();
        if (_frameReady.load()) {
            xSemaphoreTake(_frameMutex, portMAX_DELAY);
            if (_frameReady.exchange(false)) {
                // Triple buffering leaves the displayed snapshot immutable
                // while the emulator writes its separate work buffer.
                repaint = repaint || _videoEnabled || memcmp(_snapshot, _latest, packedBytes()) != 0;
                std::swap(_snapshot, _latest);
                _snapshotSequence = _latestSequence;
                _snapshotValid = true;
            }
            xSemaphoreGive(_frameMutex);
        }
        // Bind even an identical replacement: the previous snapshot becomes
        // writable by the producer after a swap. This snapshot stays immutable
        // until the NEXT draw, after all queued display reads have drained.
        d.setGameFrame(_snapshot);
        if (!_videoEnabled && !repaint && !clean) return;
        uint32_t rendered = micros();
        const uint32_t shownBefore = _snapshotSequence;
        scanStarted(clean);
        // Software VSYNC: latch this complete target, then let the other core
        // prepare NEXT scan's frame while this scan owns its immutable snapshot.
        // Maintenance is explicitly paused/rebased after the blocking refresh.
        if (!clean) requestNextFrame(false);
        if (!d.refreshGame(clean, _videoEnabled)) {
            // A missing video-state allocation must not strand the user.
            _videoEnabled = false; _forceClean = true;
            resetFrameTiming();
            Serial.println("Inkade: video unavailable, reverting to four-pass mode");
            return;
        }
        _presentations.observe(_snapshotSequence, _snapshotValid, clean);
        countFps(_snapshotSequence != shownBefore);
        if (clean) {
            // The final reset scan just drained; give the primed next frame a
            // full period before latching again instead of immediately repeating.
            _lastScanStarted = micros();
            requestNextFrame(true);
        }
        ++_updates;
        if (!clean) {
            _renderUs += rendered - started;
            _refreshUs += micros() - _lastScanStarted;
            ++_regularUpdates;
        }
        _forceClean = false;
        if (clean) _lastClean=millis();
        return;
    }
    if (!_redraw) return;
    _redraw = false;
    if (_controls) { paintControls(); return; }
    if (_paused) { paintPause(); return; }
#if INKADE_INKBOY_VIDEO
    if (_screen == SCREEN_SETTINGS) { paintSettings(); return; }
#endif
    d.setGameMode(false);
    d.setFullWindow();
    InkBoyLibraryUi::header(d,_systemMask,_selectedSystem,_filtered.size());
    for (unsigned row=0; row<InkBoyLibraryUi::ROWS; ++row) {
        unsigned index=_page*InkBoyLibraryUi::ROWS+row;
        if(index>=_filtered.size())break;
        const String& path=_roms[_filtered[index]];
        String name=path.substring(6),ext=name.substring(name.lastIndexOf('.')+1);ext.toUpperCase();
        name=name.substring(0,name.lastIndexOf('.'));name.replace('_',' ');
        String statePath=path+".inkdeck.sav";
        bool resume=EbookFS.exists(statePath+".state0")||EbookFS.exists(statePath+".state0.bak");
        String detail=ext+(resume?"  /  RESUME SAVED GAME":"  /  TAP TO PLAY");
        InkBoyLibraryUi::card(d,row,name.c_str(),detail.c_str());
        if (_cursorShown && index == _cursor) {
            // Key/gamepad selection: a heavier frame around the card.
            const int y = InkBoyLibraryUi::ROW_Y + row * InkBoyLibraryUi::ROW_STEP;
            for (int inset = 1; inset <= 3; ++inset)
                d.drawRoundRect(InkBoyLibraryUi::LEFT + inset, y + inset, InkBoyLibraryUi::CONTENT_W - 2 * inset,
                                InkBoyLibraryUi::ROW_H - 2 * inset, 9, GxEPD_BLACK);
        }
    }
    if(_filtered.empty()) {
        label(d,"Your next adventure starts here.",40,365,2);
        label(d,"Copy ROMs to /roms on the MicroSD card",40,420,1);
        label(d,"or upload them from InkDeck's web interface.",40,443,1);
        label(d,"Game Boy  .gb / .gbc",40,512,2);
#if !INKADE_INKBOY_VIDEO
        label(d,"NES       .nes",40,552,2);
#endif
    }
    InkBoyLibraryUi::footer(d,_page,(_filtered.size()+InkBoyLibraryUi::ROWS-1)/InkBoyLibraryUi::ROWS,_message.c_str());
    d.refresh(false);
}
#endif
