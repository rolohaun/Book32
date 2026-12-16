#pragma once
#include "Config.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include "BaseApp.h"
#include "../Book32_Core/InputMgr.h"
#include <Arduino.h>
#include <atomic>
#include <vector>

// A small MP3 player for the Metalio: plays .mp3 files from the card's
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

private:
    void handleInput(InputAction action);
    void handleTouch(uint16_t x, uint16_t y);
    void scanFiles();
    void play(int index);
    void togglePause();
    void drawScreen(bool panelOnly);
    static void decodeTask(void* arg);
    void decodeLoop();

    std::vector<String> _files;  // full paths, sorted
    int _selected = 0;           // list cursor (keys)
    int _top = 0;                // first row shown
    bool _needsRedraw = false, _panelOnly = false, _firstDraw = true;
    uint32_t _lastPanelDraw = 0, _lastIdleReset = 0;
    String _lastOutput;
    int _lastVolume = -1;  // volume last drawn: a change redraws the panel at once
    int _drawnPlaying = -1;  // the song the list last marked as playing
    bool _onEarbuds = false;  // last seen: losing them mid-song pauses it

    // Shared with the decode task.
    std::atomic<int> _requestIndex{-1};
    std::atomic<uint32_t> _requestSeq{0};
    std::atomic<int> _playingIndex{-1};
    std::atomic<bool> _playing{false}, _paused{false}, _finished{false}, _quit{false}, _taskDone{true};
    std::atomic<uint32_t> _elapsedMs{0}, _bitrate{0}, _sampleRate{0};
    std::atomic<uint32_t> _underruns{0};
    TaskHandle_t _task = nullptr;
};
#endif
