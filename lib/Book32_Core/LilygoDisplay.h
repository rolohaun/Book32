#pragma once
#include "Config.h"
#if BOOK32_PARALLEL_EPD
#include <Adafruit_GFX.h>
#include <FastEPD.h>
#include "LilygoLayout.h"
#include "NesHistoryMemory.h"

// Safe 944x524 canvas inside the physical 960x540 panel, rotated by the UI.
class LilygoDisplay : public GFXcanvas1 {
public:
    LilygoDisplay() : GFXcanvas1(LilygoLayout::CANVAS_W, LilygoLayout::CANVAS_H) {}
    void init(uint32_t = 115200, bool = true, uint16_t = 10, bool = false);
    void setFullWindow() { _partial = false; }
    // The panel's calibrated VCOM (mV, negative), from the next power-up.
    void setVcom(int mv) { _panel.setVCOM(mv); }
    int vcom() const { return _panel.getVCOM(); }
    void setPartialWindow(int16_t, int16_t, int16_t, int16_t) { _partial = true; }
    void firstPage() {}
    bool nextPage() { if (!_holdRefresh) refresh(_partial); return false; }
    // While held, drawing ends without a refresh (the page flip shows it instead).
    void holdRefresh(bool hold) { _holdRefresh = hold; }
    void refresh(bool partial = false);
    // Metalio: a full refresh (partial = false) normally shows without a flash
    // until enough refreshes have built up; this makes the next one a real,
    // flashing full refresh (the reader's every-N-pages clean, after a game).
    void forceNextFull();
    // Clears the drawing, and with it the list of buttons on it (TouchFeedback.h).
    void fillScreen(uint16_t color);
    // Touch feedback: whether a quick black-and-white partial refresh can be
    // done now (not during a game, a live gesture or over a grayscale page),
    // and how many refreshes there have been.
    bool quickRefreshOk() const { return _ready && !_gaming && !_live && !_holdRefresh && !_forceFull; }
    // Shows the drawing with a lighter, quicker partial update (fewer passes)
    // and leaves the panel powered: only for a moment's feedback that a
    // normal refresh() follows at once (TouchFeedback does).
    void quickRefresh();
    uint32_t refreshCount() const { return _refreshCount; }
    // From the main loop: one full refresh a while after a game (Metalio).
    void maintain(uint32_t lastActivityMs);
    void clearScreen(uint8_t value = 0xff);
    void hibernate();
    void setFrontlight(bool on);
    void setBrightness(uint8_t percent);
    // Metalio: 0 = cool LEDs only .. 50 = both at full share .. 100 = warm only.
    void setWarmth(uint8_t percent);
    bool frontlightOn() const { return _frontlightOn; }
    // countAsPlay false: the video time doesn't count towards the clean refresh after
    // games (the boot animation and page flips are short and leave no bleed).
    void setGameMode(bool active, bool countAsPlay = true);
    void setNesGame(bool nes) { if(_nesGame!=nes) { setGameMode(false); _nesGame=nes; } }
    // Borrowed, immutable compact frame; caller keeps it alive until refresh
    // returns and releases it only after setGameMode(false).
    void setGameFrame(const uint8_t* packed) { _gameImage = packed; }
    bool refreshGame(bool clean, bool smooth);
    // Streams (Metalio: the boot animation, page flips): one video scan of the whole canvas, inside
    // setGameMode(true). `packed` is CANVAS_W x CANVAS_H in the canvas buffer's
    // native layout (1 = white), borrowed until this returns. `clean` first
    // full-refreshes the canvas to it and restarts the pulse history (needed
    // for the first frame). Without the video scan it falls back to a partial
    // update. Returns false if the panel failed.
    bool refreshStream(const uint8_t* packed, bool clean);
    // Starts a stream from what the panel shows now, without the clean refresh: only
    // when the canvas was just full-refreshed and not drawn on since (the boot
    // animation, straight after init's clear). The next refreshStream(.., false)
    // scans from it. False if it can't: use refreshStream(.., true) instead.
    bool beginStreamOnShown();
    // Whether beginStreamOnShown can work now: the panel shows the canvas, settled and
    // in black and white (not a grayscale page), with no stream or live view running.
    bool canStreamFromShown() const { return _ready && _videoAvailable && !_forceFull && !_gaming && !_live; }
    // After a stream that ended on the canvas's picture: the panel buffers take it as
    // shown, so the next partial update works from it.
    void adoptCanvasAsShown();
    // Pulses a stream's transition takes: 6 (games' contrast, the default on entering game
    // mode) or 4 (pixels catch up sooner: page flips). Before beginStreamOnShown.
    void setStreamPulses(uint8_t pulses);
    // Between bursts of a stream, once every pixel has settled (several scans
    // of the same frame): end the scan and power the panel down. The pulse
    // history stays valid, so the next refreshStream carries on without a clean.
    // powerDown false ends the scan only (the next one starts without waiting
    // for the supply); call again with true to power down.
    void pauseStream(bool powerDown = true);
    // Grayscale sleep cover: shows the canvas (drawn, not yet refreshed) with
    // `gray` (8-bit, 0 black .. 255 white, w x h at rotated x, y; overwritten)
    // in 16 gray levels, as one full refresh.
    bool drawGrayCover(uint8_t* gray, int x, int y, int w, int h);
    // Gray waveform: from the white the clear leaves, level L gets
    // `blacks[L]` black passes, then `whites[L]` white ones (lighter steps
    // than a black pass alone). Used by later grayscale refreshes.
    void setGrayPulses(const uint8_t* blacks, const uint8_t* whites = nullptr);
    // Test hook (serial "gray levels"): the next drawGrayCover takes `gray` as
    // native levels 0..15, not 8-bit lightness.
    void setGrayRawOnce() { _grayRaw = true; }

    // Live frames while a gesture moves a page: quick black-and-white partial
    // updates with fewer passes and the panel kept powered. `frame` is in the
    // canvas layout (CANVAS_W x CANVAS_H, 1 = white). The first frame only
    // sets the reference (the screen may hold a grayscale page), so it should
    // match what is shown. liveEnd() restores normal refreshes.
    bool liveBegin();
    bool liveFrame(const uint8_t* frame);
    unsigned livePending() const { return 0; }
    void liveEnd();
    bool liveActive() const { return _live; }
private:
    FASTEPD _panel;
    bool _ready = false, _partial = false, _gaming = false, _holdRefresh = false;
    bool _grayRaw = false;
    uint32_t _refreshCount = 0;
    bool _frontlightOn = false;
    uint8_t _brightness = 100;
    uint8_t _warmth = 50;
    uint8_t* _videoHistory = nullptr;
    uint8_t* _nesHistoryBanks[NesHistoryMemory::BANKS] = {};
    const uint8_t* _gameImage = nullptr;
    bool _videoRunning = false, _videoReset = true;
    bool _videoAvailable = false;
    bool _nesGame = false;
    bool _forceFull = false;  // the panel buffers hold a 4-bit image
    bool _fullDue = false;    // the next refresh(false) flashes (forceNextFull)
    uint16_t _partialsSinceFull = 0;
    // Game video time since the last deep clean (ms): long scanning leaves
    // charge in the panel that a normal full refresh doesn't clear.
    uint32_t _videoMs = 0, _videoStartedAt = 0;
    uint32_t _settleCleanAt = 0, _settleLateAt = 0;
    // Play since the last settle refresh, across pauses and resumes (ms).
    uint32_t _playMs = 0;
    static constexpr uint32_t SETTLE_CLEAN_MS = 20000;
    // After a long session the first settle refresh lands while the panel is
    // still relaxing and leaves a light patch where the game was (measured
    // after 10 minutes: gone by ~100 s). A second refresh then clears that.
    static constexpr uint32_t SETTLE_LATE_MS = 60000, SETTLE_LATE_PLAY_MS = 60000;
    bool _live = false, _liveBase = false;
    void copyCanvas(const uint8_t* canvas);
    void stopVideo();
    void checkResult(int result);
    void copyRegion(const BB_RECT& rect);
};
#endif
