#include "LilygoDisplay.h"
#include "TouchFeedback.h"
#include "FastRam.h"
#if BOOK32_PARALLEL_EPD
#include <Wire.h>
#include <driver/gpio.h>
#include <esp_idf_version.h>
#if ESP_IDF_VERSION_MAJOR >= 5
#include <esp_memory_utils.h>
#else
#include <soc/soc_memory_types.h>
#endif
#if BOOK32_HAS_INKBOY
#include "GameViewport.h"
#include "NesViewport.h"
#endif
#if INKADE_VIDEO_SCAN
#include "GameVideoSelfTest.h"
#endif
#include "StickyGrayImage.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include "MetalioBoard.h"
#endif
namespace {
constexpr uint8_t FRONTLIGHT_CHANNEL = 7;
// Black passes at the end of a full refresh. The Metalio's larger panel left
// big black areas (Inkade's controls) gray at FastEPD's default of five.
#if defined(BOARD_METALIO_EINK4_PLUS)
constexpr uint8_t FULL_PASSES = 7;
#else
constexpr uint8_t FULL_PASSES = 5;
#endif
#if defined(BOARD_METALIO_EINK4_PLUS)
// One black-to-white cycle before the image, like the vendor's single GC16
// pass. CLEAR_SLOW cycles twice and showed as two flashes on every full refresh.
constexpr int FULL_CLEAR = CLEAR_FAST;
// Screen changes (a new page, a menu) refresh without a flash; a real full
// refresh comes once this many refreshes have built up, as the vendor's
// default "full refresh interval" of 15.
constexpr uint16_t PARTIALS_PER_FULL = 15;
#else
constexpr int FULL_CLEAR = CLEAR_SLOW;
#endif
constexpr int NATIVE_PITCH_1BPP = LilygoLayout::PANEL_W / 8;
constexpr size_t NATIVE_BYTES_1BPP = size_t(NATIVE_PITCH_1BPP) * LilygoLayout::PANEL_H;
#if defined(BOARD_METALIO_EINK4_PLUS)
// Warm and cool strings at the vendor's 20 kHz / 10-bit PWM, capped at 10% duty
// as the vendor firmware does; equal shares give the neutral (full) mix.
constexpr uint32_t FRONTLIGHT_HZ = 20000;
constexpr uint8_t FRONTLIGHT_BITS = 10;
constexpr uint32_t FRONTLIGHT_MAX_DUTY = 1023 / 10;
#endif
}

#if defined(BOARD_METALIO_EINK4_PLUS)
void LilygoDisplay::init(uint32_t, bool, uint16_t, bool) {
#if INKADE_VIDEO_SCAN
    // Same hardware-free checks as the LILYGO (scratch buffers only).
    _videoAvailable = gameVideoSelfTest();
    Serial.printf("Game video self-test (GB 3x, NES 2x, pulses, clipping, queued DMA, frame timing): %s\n",
                  _videoAvailable ? "PASS" : "FAIL");
#else
    _videoAvailable = false;
#endif
    for (int pin : {PIN_FRONTLIGHT_COOL, PIN_FRONTLIGHT_WARM}) {
        gpio_hold_dis(gpio_num_t(pin));
        ledcAttach(pin, FRONTLIGHT_HZ, FRONTLIGHT_BITS);
    }
    setFrontlight(false);
    // Rails first: the screen rail and the radio rail that feeds the TPS65185.
    if (!MetalioBoard::begin()) {
        Serial.println("Metalio board not answering; display disabled");
        return;
    }
    _ready = _panel.initPanel(BB_PANEL_METALIO_PLUS) == BBEP_SUCCESS;
    _panel.setPasses(4, FULL_PASSES);
    if (!_ready) Serial.println("Metalio panel init failed; display disabled");
    if (_ready) _ready = _panel.setMode(BB_MODE_1BPP) == BBEP_SUCCESS;
    setGrayPulses(StickyGrayImage::PANEL_BLACKS, StickyGrayImage::PANEL_WHITES);
    if (_ready) clearScreen();
}
#else
void LilygoDisplay::init(uint32_t, bool, uint16_t, bool) {
    _videoAvailable = gameVideoSelfTest();
    Serial.printf("Game video self-test (GB 3x, NES 2x, pulses, clipping, queued DMA, frame timing): %s\n",
                  _videoAvailable ? "PASS" : "FAIL");
    // Restore a known off level before releasing the deep-sleep pin hold.
    pinMode(PIN_FRONTLIGHT, OUTPUT);
    digitalWrite(PIN_FRONTLIGHT, LOW);
    gpio_hold_dis(gpio_num_t(PIN_FRONTLIGHT));
    gpio_deep_sleep_hold_dis();
    ledcSetup(FRONTLIGHT_CHANNEL, 500, 8); // PT4103 requires <= 1 kHz PWM.
    ledcAttachPin(PIN_FRONTLIGHT, FRONTLIGHT_CHANNEL);
    setFrontlight(false);
    Wire.begin(TOUCH_SDA, TOUCH_SCL, 400000);
    Wire.setTimeOut(20);
    // Do not energize a panel using the older H752's incompatible pinout.
    Wire.beginTransmission(0x20);
    if (Wire.endTransmission() != 0) {
        Serial.println("LILYGO H752-01 expander missing; display disabled");
        return;
    }
    // Official H752-01 examples use the EPDiy V7 parallel/power mapping.
    _ready = _panel.initPanel(BB_PANEL_EPDIY_V7, 20000000) == BBEP_SUCCESS;
    if (_ready) _ready = _panel.setPanelSize(960, 540) == BBEP_SUCCESS;
    if (_ready) _ready = _panel.setMode(BB_MODE_1BPP) == BBEP_SUCCESS;
    setGrayPulses(StickyGrayImage::PANEL_BLACKS, StickyGrayImage::PANEL_WHITES);
    if (_ready) clearScreen();
}
#endif

void LilygoDisplay::copyCanvas(const uint8_t* canvas) {
    // Both buffers are MSB-first, native-landscape, white=1.
    memset(_panel.currentBuffer(), 0xff, NATIVE_BYTES_1BPP);
    for (int y = 0; y < LilygoLayout::CANVAS_H; ++y)
        memcpy(_panel.currentBuffer() + (y + LilygoLayout::INSET) * NATIVE_PITCH_1BPP + LilygoLayout::INSET / 8,
               canvas + y * LilygoLayout::PITCH, LilygoLayout::PITCH);
}

namespace {
// The parallel panel's line timing comes from the CPU (the S31 needs 320 MHz):
// an update runs at the full clock even when the board idles slower between
// updates (BatteryMgr), then the clock goes back.
struct FullClock {
    uint32_t was = getCpuFrequencyMhz();
    FullClock() { if (was < CPU_FULL_SPEED_MHZ) setCpuFrequencyMhz(CPU_FULL_SPEED_MHZ); }
    ~FullClock() { if (was < CPU_FULL_SPEED_MHZ) setCpuFrequencyMhz(was); }
};
}

void LilygoDisplay::fillScreen(uint16_t color) {
    TouchFeedback::clear();
    GFXcanvas1::fillScreen(color);
}

// Passes of a touch-feedback flash (a normal partial update takes 4): the
// button only has to darken visibly, and each pass costs its scan time.
namespace { constexpr uint8_t QUICK_PASSES = 2; }

void LilygoDisplay::quickRefresh() {
    if (!quickRefreshOk() || !getBuffer() || !_panel.currentBuffer()) return;
    ++_refreshCount;
    FullClock clock;
    copyCanvas(getBuffer());
    _panel.setPasses(QUICK_PASSES, FULL_PASSES);
    checkResult(_panel.partialUpdate(true));
    _panel.setPasses(4, FULL_PASSES);
}

void LilygoDisplay::refresh(bool partial) {
    if (!_ready || !getBuffer() || !_panel.currentBuffer()) return;
    ++_refreshCount;
    FullClock clock;
    stopVideo();
    if (!_ready) return;
    copyCanvas(getBuffer());
#if defined(BOARD_METALIO_EINK4_PLUS)
    bool driveAll = false;
    if (!partial && !_fullDue && _partialsSinceFull < PARTIALS_PER_FULL) {
        // A screen change inside the budget: no flash. Every pixel is driven
        // (the inverse reference below), so the old screen leaves no ghost.
        partial = true;
        driveAll = true;
    }
    if (partial) {
        ++_partialsSinceFull;
    } else {
        _partialsSinceFull = 0;
        _fullDue = false;
    }
    if ((_forceFull || driveAll) && partial) {
#else
    if (_forceFull && partial) {
#endif
        // The reference is a 4-bit (grayscale) image. Instead of a flashing
        // full refresh, the inverse of the new frame becomes the reference,
        // so this partial drives every pixel and clears the grays.
        _panel.backupPlane();
        uint8_t* reference = _panel.previousBuffer();
        for (size_t i = 0; i < NATIVE_BYTES_1BPP; ++i) reference[i] = ~reference[i];
    }
    _forceFull = false;
    const uint32_t started = millis();
    int result = partial ? _panel.partialUpdate(_gaming)
                         : _panel.fullUpdate(FULL_CLEAR, false);
    checkResult(result);
    if (!partial) Serial.printf("LilygoDisplay: full refresh %lu ms\n", (unsigned long)(millis() - started));
}

void LilygoDisplay::forceNextFull() {
#if defined(BOARD_METALIO_EINK4_PLUS)
    _fullDue = true;
#endif
}

namespace {
// FastEPD keeps a pointer to the matrix: levels x passes, 1 darkens, 2 lightens.
constexpr int MAX_GRAY_PASSES = 32;
uint8_t grayMatrix[16 * MAX_GRAY_PASSES];
int grayPasses = 0;
}

void LilygoDisplay::setGrayPulses(const uint8_t* blacks, const uint8_t* whites) {
    int passes = 1;
    for (int level = 0; level < 16; ++level)
        passes = max(passes, blacks[level] + (whites ? whites[level] : 0));
    passes = min(passes, MAX_GRAY_PASSES);
    // Pulses come last, so every level finishes together.
    for (int level = 0; level < 16; ++level) {
        const int white = whites ? whites[level] : 0, start = passes - blacks[level] - white;
        for (int pass = 0; pass < passes; ++pass)
            grayMatrix[level * passes + pass] = pass < start ? 0 : pass < passes - white ? 1 : 2;
    }
    grayPasses = passes;
}

bool LilygoDisplay::drawGrayCover(uint8_t* gray, int x, int y, int w, int h) {
    TouchFeedback::clear();  // the buttons drawn before are no longer what is shown
    using namespace LilygoLayout;
    if (!_ready || !getBuffer() || !_panel.currentBuffer() || _gaming || !gray) return false;
    int16_t* errors = static_cast<int16_t*>(ps_malloc(sizeof(int16_t) * 2 * (w + 2)));
    if (!errors) return false;
    if (!_grayRaw)
        StickyGrayImage::quantize(gray, w, h, errors, StickyGrayImage::PANEL_TONES, StickyGrayImage::PANEL_TONE_COUNT);
    _grayRaw = false;
    free(errors);
    stopVideo();
    if (_panel.setMode(BB_MODE_4BPP) != BBEP_SUCCESS) return false;
    if (grayPasses && _panel.setCustomMatrix(grayMatrix, 16 * grayPasses) != BBEP_SUCCESS) {
        _panel.setMode(BB_MODE_1BPP);  // the caller falls back to a dithered cover
        return false;
    }
    // 4-bit native-landscape buffer, two pixels per byte (high nibble first),
    // 15 white: the canvas in black and white, then the cover in gray.
    uint8_t* panel = _panel.currentBuffer();
    constexpr int NATIVE_PITCH = PANEL_W / 2;
    memset(panel, 0xff, NATIVE_PITCH * PANEL_H);
    auto put = [&](int nx, int ny, uint8_t level) {
        uint8_t& pair = panel[ny * NATIVE_PITCH + nx / 2];
        pair = (nx & 1) ? (pair & 0xf0) | level : (pair & 0x0f) | (level << 4);
    };
    const uint8_t* canvas = getBuffer();
    for (int ry = 0; ry < CANVAS_H; ++ry)
        for (int rx = 0; rx < CANVAS_W; ++rx)
            if (!(canvas[ry * PITCH + rx / 8] & (0x80 >> (rx & 7)))) put(rx + INSET, ry + INSET, 0);
    // Bounds are the rotated (portrait) size: GFX's own WIDTH and HEIGHT,
    // which shadow LilygoLayout's here, are the raw landscape canvas.
    const uint8_t rotation = getRotation();
    for (int row = 0; row < h; ++row) {
        const int py = y + row;
        if (py < 0 || py >= height()) continue;
        for (int col = 0; col < w; ++col) {
            const int px = x + col;
            if (px < 0 || px >= width()) continue;
            // GFXcanvas1's rotation (1 or 3) to the raw landscape canvas.
            const int rx = rotation == 1 ? CANVAS_W - 1 - py : py;
            const int ry = rotation == 1 ? px : CANVAS_H - 1 - px;
            put(rx + INSET, ry + INSET, gray[row * w + col]);
        }
    }
    const uint32_t started = millis();
    {
        FullClock clock;
        checkResult(_panel.fullUpdate(FULL_CLEAR, false));
    }
#if defined(BOARD_METALIO_EINK4_PLUS)
    _partialsSinceFull = 0;  // as good as a full refresh
    _fullDue = false;
#endif
    _panel.setMode(BB_MODE_1BPP);
    // The previous-image buffer shares memory with the 4-bit frame.
    _forceFull = true;
    Serial.printf("LilygoDisplay: grayscale image %dx%d in %lu ms\n", w, h, millis() - started);
    return _ready;
}

namespace { constexpr uint8_t LIVE_PASSES = 3; }  // Normal partial updates use 4

bool LilygoDisplay::liveBegin() {
    TouchFeedback::clear();  // the buttons drawn before are no longer what is shown
    if (_live) return true;
    if (!_ready || _gaming || !_panel.currentBuffer()) return false;
    stopVideo();
    _panel.setPasses(LIVE_PASSES, FULL_PASSES);
    _live = _liveBase = true;
    return true;
}

bool LilygoDisplay::liveFrame(const uint8_t* frame) {
    if (!_live || !_ready || !frame) return false;
    copyCanvas(frame);
    if (_liveBase) {
        // The screen may hold a grayscale page, which a black-and-white
        // reference can't describe: with the inverse as the reference, the
        // first frame drives every pixel (no flash), clearing the grays.
        _panel.backupPlane();
        uint8_t* reference = _panel.previousBuffer();
        for (size_t i = 0; i < NATIVE_BYTES_1BPP; ++i) reference[i] = ~reference[i];
        _liveBase = false;
    }
    FullClock clock;
    checkResult(_panel.partialUpdate(true));
    return _ready;
}

void LilygoDisplay::liveEnd() {
    if (!_live) return;
    _panel.setPasses(4, FULL_PASSES);
    _live = false;
    _forceFull = false;  // The reference is the last live frame (1-bit)
}

void LilygoDisplay::checkResult(int result) {
    if (result != BBEP_SUCCESS) {
        Serial.printf("Parallel display error %d; disabling panel\n", result);
        _panel.einkPower(0);
        _ready = false;
    }
}

void LilygoDisplay::clearScreen(uint8_t value) {
    if (getBuffer()) memset(getBuffer(), value, LilygoLayout::PITCH * LilygoLayout::CANVAS_H);
    forceNextFull();
    refresh(false);
}

void LilygoDisplay::setGameMode(bool active, bool countAsPlay) {
#if !BOOK32_HAS_INKBOY
    _gaming = false;  // no Inkade video on this board
    (void)active;
    (void)countAsPlay;
    return;
#endif
    stopVideo();
    if (active) TouchFeedback::clear();  // a game's picture has none of the page's buttons
    if (!countAsPlay) _videoMs = 0;
    if (!active) {
        free(_videoHistory); _videoHistory = nullptr;
        for(auto& bank:_nesHistoryBanks){free(bank);bank=nullptr;}
        _gameImage = nullptr; // Borrowed from AppPaperboy's compact triple buffer.
    } else {
        // Permanent profile: Contrast's six pulses, without the experimental
        // settled boost or scan tail. App entry performs a clean/history reset.
#if INKADE_VIDEO_SCAN
        _panel.setVideoPulses(6, false);
        _panel.setVideoScanTail(false);
#endif
    }
#if BOOK32_HAS_INKBOY
    _gaming = active;
#endif
    // Start with normal-strength drive. One pass can leave changed pixels gray
    // even though the differential driver has marked them as fully updated.
    _panel.setPasses(4, FULL_PASSES); // Normal UI and internal low-memory fallback.
    if (!active && _ready) _panel.einkPower(0);
#if defined(BOARD_METALIO_EINK4_PLUS)
    // After a game the panel's charge settles for a while and shows as a dark
    // bleed; cleaning straight away doesn't help, one full refresh once it has
    // settled does (as entering the eReader showed). maintain() does it.
    // Play adds up across pause/resume, so a short resume doesn't drop the
    // clean a long session before it needs.
    // A game's scans leave the panel unlike its reference image: the first
    // refresh after one is a real full refresh, not a flash-free one.
    if (!active && _videoMs) _fullDue = true;
    _playMs += _videoMs;
    _videoMs = 0;
    if (active) {
        _settleCleanAt = _settleLateAt = 0;
    } else if (_playMs >= 3000) {
        const uint32_t now = millis();
        _settleCleanAt = now + SETTLE_CLEAN_MS;
        _settleLateAt = _playMs >= SETTLE_LATE_PLAY_MS ? now + SETTLE_LATE_MS : 0;
    }
#endif
}

void LilygoDisplay::maintain(uint32_t lastActivityMs) {
#if defined(BOARD_METALIO_EINK4_PLUS)
    if ((!_settleCleanAt && !_settleLateAt) || _gaming || _live || !_ready) return;
    const uint32_t now = millis();
    if (now - lastActivityMs < 3000) return;  // wait for a quiet moment
    const bool early = _settleCleanAt && int32_t(now - _settleCleanAt) >= 0;
    const bool late = !_settleCleanAt && _settleLateAt && int32_t(now - _settleLateAt) >= 0;
    if (!early && !late) return;
    if (early) _settleCleanAt = 0;
    else _settleLateAt = 0;
    if (!_settleCleanAt && !_settleLateAt) _playMs = 0;
    const uint32_t started = millis();
    forceNextFull();
    refresh(false);
    Serial.printf("LilygoDisplay: %s settle refresh after the game, %lu ms\n", early ? "first" : "second",
                  (unsigned long)(millis() - started));
#else
    (void)lastActivityMs;
#endif
}

void LilygoDisplay::hibernate() {
    stopVideo();
    if (_ready) _panel.einkPower(0);
    setFrontlight(false);
#if defined(BOARD_METALIO_EINK4_PLUS)
    // The board's power is cut after this; just leave both strings dark.
    for (int pin : {PIN_FRONTLIGHT_COOL, PIN_FRONTLIGHT_WARM}) {
        ledcDetach(pin);
        pinMode(pin, OUTPUT);
        digitalWrite(pin, LOW);
    }
}
#else
    ledcDetachPin(PIN_FRONTLIGHT);
    pinMode(PIN_FRONTLIGHT, OUTPUT);
    digitalWrite(PIN_FRONTLIGHT, LOW);
    gpio_hold_en(gpio_num_t(PIN_FRONTLIGHT));
    gpio_deep_sleep_hold_en();
}
#endif

void LilygoDisplay::setFrontlight(bool on) {
    // PWM is independent of panel refresh and does not disturb game video.
    _frontlightOn = on;
#if defined(BOARD_METALIO_EINK4_PLUS)
    // The vendor's mix: each string runs at full share up to the middle of
    // the warmth range and fades out towards the other end.
    const uint32_t duty = on ? (_brightness * FRONTLIGHT_MAX_DUTY + 50) / 100 : 0;
    const uint32_t coolShare = min(100, 2 * (100 - _warmth)), warmShare = min(100, 2 * _warmth);
    ledcWrite(PIN_FRONTLIGHT_COOL, (duty * coolShare + 50) / 100);
    ledcWrite(PIN_FRONTLIGHT_WARM, (duty * warmShare + 50) / 100);
#else
    ledcWrite(FRONTLIGHT_CHANNEL, on ? (_brightness * 255 + 50) / 100 : 0);
#endif
}

void LilygoDisplay::setBrightness(uint8_t percent) {
    _brightness = constrain(percent, 10, 100);
    setFrontlight(_frontlightOn);
}

void LilygoDisplay::setWarmth(uint8_t percent) {
    _warmth = min<uint8_t>(percent, 100);
    setFrontlight(_frontlightOn);
}

void LilygoDisplay::stopVideo() {
#if INKADE_VIDEO_SCAN
    if (_videoRunning && _ready) checkResult(_panel.videoNeutral());
#endif
    if (_videoRunning) _videoMs += millis() - _videoStartedAt;
    _videoRunning = false;
    _videoReset = true;
}

void LilygoDisplay::copyRegion(const BB_RECT& rect) {
    for (int y = rect.y; y < rect.y + rect.h; ++y)
        memcpy(_panel.currentBuffer() + y * NATIVE_PITCH_1BPP + rect.x / 8,
               getBuffer() + (y - LilygoLayout::INSET) * LilygoLayout::PITCH +
               (rect.x - LilygoLayout::INSET) / 8, rect.w / 8);
}

bool LilygoDisplay::refreshGame(bool clean, bool smooth) {
#if !BOOK32_HAS_INKBOY
    (void)clean; (void)smooth;
    return false;
#else
    if (!_ready || !_gaming || !_gameImage || !getBuffer() || !_panel.currentBuffer()) return false;
    // Without the fast video scan (or after its self-test failed) AppPaperboy
    // shows frames as partial updates of the game window (smooth = false).
    if (smooth && (!INKADE_VIDEO_SCAN || !_videoAvailable)) return false;
    const uint8_t rotation = getRotation();
    // Portrait (1, 3), or landscape (0, 2) for gamepad play.
    if (rotation > 3) return false;
    const bool landscape = GameViewport::landscape(rotation);
    const int rowRepeat = _nesGame ? 2 : 3;
    BB_RECT rect = {(_nesGame ? NesViewport::nativeX(rotation) : GameViewport::nativeX(rotation)) + LilygoLayout::INSET,
                    (_nesGame ? NesViewport::nativeY(rotation) : GameViewport::nativeY(rotation)) + LilygoLayout::INSET,
                    _nesGame ? NesViewport::nativeW(rotation) : GameViewport::nativeW(rotation),
                    _nesGame ? NesViewport::nativeH(rotation) : GameViewport::nativeH(rotation)};
    if (smooth && !_videoHistory && !_nesHistoryBanks[0]) {
        const size_t stateBytes = _nesGame ? NesViewport::HISTORY_BYTES : (rect.w / 2) * (rect.h / rowRepeat);
        // An all-internal requirement wastes usable SRAM if a single bank
        // cannot fit. Each smaller bank can fall back independently, while
        // reserving 20 KiB for runtime work and rolling back on real failure.
        // Landscape NES rows (256 pixels) don't divide into the banks: one
        // PSRAM history, copied a row at a time by the scan.
        if(_nesGame && landscape) _videoHistory = (uint8_t*)ps_malloc(stateBytes);
        else if(_nesGame) {
            NesHistoryMemory::allocate(_nesHistoryBanks,
                [](){return heap_caps_get_free_size(BOOK32_FAST_RAM);},
                [](size_t bytes){return (uint8_t*)heap_caps_malloc(bytes,BOOK32_FAST_RAM);},
                [](size_t bytes){return (uint8_t*)ps_malloc(bytes);},
                [](uint8_t* bank){free(bank);});
        }
#if defined(BOARD_METALIO_EINK4_PLUS)
        // PSRAM here: Wi-Fi, Bluetooth, sound and the SD card's DMA need the
        // internal RAM, and the S31 builds the scan with time to spare.
        if (!_nesGame) _videoHistory = (uint8_t*)ps_malloc(stateBytes);
#else
        if (!_nesGame)
            _videoHistory = (uint8_t*)heap_caps_malloc(stateBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#endif
        if (!_videoHistory && !_nesHistoryBanks[0]) _videoHistory = (uint8_t*)ps_malloc(stateBytes);
        if (!_videoHistory && !_nesHistoryBanks[0]) return false; // App falls back to the known four-pass mode.
        if (_nesGame && !landscape) {
            unsigned internal=0;
            for(auto bank:_nesHistoryBanks)if(bank && esp_ptr_internal(bank))++internal;
            Serial.printf("NES video history: %u bytes; %u/%u internal banks; internal free %u; largest %u\n",
                unsigned(stateBytes),internal,unsigned(NesViewport::HISTORY_BANKS),
                unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)),
                unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)));
        }
    }
    // Manual cleaning is confined to the game rectangle.
    // The panel still scans all physical rows, with neutral data everywhere else.
    if (clean || !smooth) {
        stopVideo();
        if (!_ready) return false;
        if (_gameImage) {
            if (_nesGame) NesViewport::blitPacked(getBuffer(), _gameImage, rotation);
            else GameViewport::blitPacked(getBuffer(), _gameImage, rotation);
        }
        copyRegion(rect);
    }
    if (clean) {
        checkResult(_panel.fullUpdate(CLEAR_SLOW, true, &rect));
        if (!_ready) return false;
        _videoReset = true;
    }
#if INKADE_VIDEO_SCAN
    if (smooth) {
        // Stop safely before arbitrary app code can run after a failed scan.
        if (!_videoRunning) _videoStartedAt = millis();
        _videoRunning = true;
#if defined(BOARD_METALIO_EINK4_PLUS)
        const int result = _panel.videoScan(rect, _gameImage, _videoHistory, _videoReset, rowRepeat, rotation==3,
                                            _nesHistoryBanks[0] ? _nesHistoryBanks : nullptr,NesViewport::HISTORY_BANK_ROWS);
        if (result == BBEP_ERROR_BAD_PARAMETER) {
            // Rejected before the panel was touched (power and rows unchanged):
            // keep the display and let the app fall back to partial updates.
            Serial.println("Metalio video scan rejected its parameters; using partial updates");
            _videoRunning = false;
            _videoAvailable = false;
            return false;
        }
        checkResult(result);  // Transport faults were already powered down (fail closed).
#else
        checkResult(_panel.videoScan(rect, _gameImage, _videoHistory, _videoReset, rowRepeat, rotation==3,
                                    _nesHistoryBanks[0] ? _nesHistoryBanks : nullptr,NesViewport::HISTORY_BANK_ROWS));
#endif
        _videoReset = false;
    } else
#endif
    if (!clean) {
        checkResult(_panel.partialUpdate(true, rect.y, rect.y + rect.h - 1));
    }
    return _ready;
#endif
}

bool LilygoDisplay::refreshStream(const uint8_t* packed, bool clean) {
#if !(defined(BOARD_METALIO_EINK4_PLUS) && INKADE_VIDEO_SCAN)
    (void)packed; (void)clean;
    return false;
#else
    if (!_ready || !_gaming || !packed || !getBuffer() || !_panel.currentBuffer()) return false;
    BB_RECT rect = {LilygoLayout::INSET, LilygoLayout::INSET, LilygoLayout::CANVAS_W, LilygoLayout::CANVAS_H};  // fullUpdate takes it non-const
    if (_videoAvailable && !_videoHistory) {
        // 4 bits a pixel: ~400 KB. PSRAM, as Inkade's: internal RAM is for the radio.
        _videoHistory = (uint8_t*)ps_malloc((rect.w / 2) * rect.h);
        if (!_videoHistory) return false;
        clean = true;
    }
    if (clean || !_videoAvailable) {
        stopVideo();
        if (!_ready) return false;
        memcpy(getBuffer(), packed, LilygoLayout::PITCH * LilygoLayout::CANVAS_H);
        copyRegion(rect);
        if (!_videoAvailable) {
            // No video scan on this panel (or its self-test failed): a partial update a frame.
            checkResult(_panel.partialUpdate(true, rect.y, rect.y + rect.h - 1));
            return _ready;
        }
        checkResult(_panel.fullUpdate(FULL_CLEAR, true, &rect));
        if (!_ready) return false;
        _videoReset = true;
    }
    if (!_videoRunning) _videoStartedAt = millis();
    _videoRunning = true;
    const int result = _panel.videoScan(rect, packed, _videoHistory, _videoReset, 1, false);
    if (result == BBEP_ERROR_BAD_PARAMETER) {
        // Rejected before the panel was touched (e.g. FastEPD without the
        // whole-canvas rect): fall back to partial updates.
        Serial.println("Stream video scan rejected its parameters; using partial updates");
        _videoRunning = false;
        _videoAvailable = false;
        return refreshStream(packed, false);
    }
    checkResult(result);  // transport faults were already powered down (fail closed)
    _videoReset = false;
    return _ready;
#endif
}

bool LilygoDisplay::beginStreamOnShown() {
#if !(defined(BOARD_METALIO_EINK4_PLUS) && INKADE_VIDEO_SCAN)
    return false;
#else
    if (!_ready || !_gaming || !_videoAvailable || _forceFull) return false;
    if (!_videoHistory) {
        _videoHistory = (uint8_t*)ps_malloc((LilygoLayout::CANVAS_W / 2) * LilygoLayout::CANVAS_H);
        if (!_videoHistory) return false;
    }
    stopVideo();  // the history restarts from the shown (settled) canvas
    return _ready;
#endif
}

void LilygoDisplay::setStreamPulses(uint8_t pulses) {
#if defined(BOARD_METALIO_EINK4_PLUS) && INKADE_VIDEO_SCAN
    if (_gaming) _panel.setVideoPulses(pulses, false);
#else
    (void)pulses;
#endif
}

void LilygoDisplay::adoptCanvasAsShown() {
    if (!_ready || !getBuffer() || !_panel.currentBuffer()) return;
    copyCanvas(getBuffer());
    _panel.backupPlane();  // the previous image = the current one
    _forceFull = false;
}

void LilygoDisplay::pauseStream(bool powerDown) {
#if defined(BOARD_METALIO_EINK4_PLUS) && INKADE_VIDEO_SCAN
    if (_videoRunning && _ready) checkResult(_panel.videoNeutral());
    if (_videoRunning) _videoMs += millis() - _videoStartedAt;
    _videoRunning = false;  // _videoReset stays false: the history still matches the panel
    if (_ready && powerDown) _panel.einkPower(0);
#endif
}

#endif
