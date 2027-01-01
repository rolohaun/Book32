#pragma once
#include "Config.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include "BaseApp.h"
#include "../Book32_Core/InputMgr.h"
#include <Arduino.h>
#include <atomic>
#include <vector>

// A small player for the Metalio: plays .mp3 and .flac files from the card's
// /music folder (or the card's top folder) through the audio chip, so to
// Bluetooth earbuds when they are connected (Settings > Bluetooth audio),
// otherwise to the speaker. Output is the chip's 16 kHz, mono.
class AppMusic : public App {
public:
    const char* getName() override { return "Music"; }
    const uint8_t* getIconImage() override;

    void start() override;
    void stop() override;
    void update() override;
    void draw() override;
    void forceRedraw() override;
    bool allowsIdleCpu() override { return !_playing.load(); }
    // By the name's ending.
    static bool isSong(const String& name);
    static bool isFlac(const String& name);
    // Diagnostics: what the decode task is doing (for a stuck main loop).
    static const char* decodeStage();

private:
    void handleInput(InputAction action);
    void handleTouch(uint16_t x, uint16_t y);
    void scanFiles();
    void play(int index);
    void pick(int index);
    int nextIndex(bool wrap);
    int prevIndex(bool wrap);
    void shuffleFrom(int first);
    void saveOptions();
    void togglePause();
    void drawScreen(bool panelOnly);
    static void decodeTask(void* arg);
    void decodeLoop();

    enum Repeat : uint8_t { REPEAT_OFF, REPEAT_ALL, REPEAT_ONE };

    std::vector<String> _files;  // full paths, sorted
    // Shuffle: the songs in the order they play, and where the song that
    // plays is in it (-1 before the first).
    std::vector<uint16_t> _order;
    int _orderPos = -1;
    int _current = -1;  // the song last asked for (the decoder follows a moment later)
    bool _shuffle = false;
    Repeat _repeat = REPEAT_OFF;
    int _selected = 0;           // list cursor (keys)
    int _top = 0;                // first row shown
    bool _needsRedraw = false, _panelOnly = false, _firstDraw = true;
    uint32_t _lastPanelDraw = 0, _lastIdleReset = 0;
    String _lastOutput;
    int _lastVolume = -1;  // volume last drawn: a change redraws the panel at once
    int _drawnPlaying = -1;  // the song the list last marked as playing
    String _message;  // shown while nothing plays: why the last song stopped
    bool _onEarbuds = false;  // last seen: losing them mid-song pauses it

    // Shared with the decode task.
    std::atomic<int> _requestIndex{-1};
    std::atomic<uint32_t> _requestSeq{0};
    std::atomic<int> _playingIndex{-1};
    std::atomic<bool> _playing{false}, _paused{false}, _finished{false}, _failed{false}, _unplayable{false}, _quit{false}, _taskDone{true};
    std::atomic<uint32_t> _elapsedMs{0}, _bitrate{0}, _sampleRate{0};
    std::atomic<uint32_t> _underruns{0};
    TaskHandle_t _task = nullptr;
};
#endif
