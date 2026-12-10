#pragma once

#include <atomic>
#include <Arduino.h>
#include <OneButton.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <functional>
#include "Config.h"
#if BOOK32_PARALLEL_EPD
#include "DebouncedPress.h"
#endif
#if BOOK32_HAS_TOUCH
#include "StickyTouch.h"
#endif

enum InputAction {
    INPUT_NONE,
    INPUT_NEXT,
    INPUT_PREV,
    INPUT_SELECT,
    INPUT_BACK,
    INPUT_HOME,
    INPUT_POWER_SLEEP
};

class InputMgr {
public:
    static InputMgr& getInstance();
    void init();
    void update();
    void prepareForSleep();
#if BOOK32_HAS_MULTITOUCH
    // Every finger currently down, for held/multi-touch game controls.
    struct TouchPoint { uint16_t x, y; };
    uint8_t heldTouches(TouchPoint* points) const;
#endif
    // USB serial test commands, one per line:
    //   tap X Y          a single tap at portrait (X, Y)
    //   hold X Y MS      a finger held at (X, Y) for MS milliseconds (game controls)
    void pollSerialCommands();
    // Other lines go to this handler (e.g. Inkade's "set ..." tuning).
    using SerialHandler = std::function<void(const char*)>;
    void setSerialHandler(SerialHandler handler) { serialHandler = handler; }
    void clearSerialHandler() { serialHandler = nullptr; }

    using InputCallback = std::function<void(InputAction)>;
    using TouchCallback = std::function<void(uint16_t, uint16_t)>;
    void setCallback(InputCallback cb) { callback = cb; }
    void clearCallback() { callback = nullptr; }
    void setTouchCallback(TouchCallback cb) { touchCallback = cb; }
    void clearTouchCallback() { touchCallback = nullptr; }
    // A new screen is up: drop input made while it was coming up, which was
    // aimed at the screen before (taps would land on the wrong thing).
    void dropInputBefore(unsigned long now);
#if defined(BOARD_METALIO_EINK4_PLUS)
    // The expander keys held right now (MetalioBoard pin bits), for games.
    uint16_t metalioHeldKeys() const { return _keysHeldNow.load(); }
    // While a game runs, volume up/down are its A and B, not their actions.
    void setGameKeys(bool on) { _gameKeys = on; }
#endif

private:
    InputMgr();
    OneButton btn;
#if defined(BOARD_SEEED_STICKY)
    OneButton btnUp;
    OneButton btnDown;
#endif
#if defined(PIN_BUTTON_PREV)
    OneButton btnPrev;
    OneButton btnHome;
#endif
#if BOOK32_HAS_TOUCH
#if BOOK32_HAS_MULTITOUCH
    void touchPoints(const uint16_t* nx, const uint16_t* ny, uint8_t count, bool homePressed, unsigned long at);
#endif
    void touchState(bool touching, uint16_t nativeX, uint16_t nativeY, unsigned long at);
    StickyTouch touch;
    bool _touchDown = false;
    bool _touchMoved = false;
    uint16_t _touchStartX = 0;
    uint16_t _touchStartY = 0;
    uint16_t _touchLastX = 0;
    uint16_t _touchLastY = 0;
    unsigned long _touchStartedAt = 0;
#endif
#if BOOK32_HAS_MULTITOUCH
    TouchPoint _points[5] = {};
    TouchPoint _injected = {};
    volatile unsigned long _injectedUntil = 0;
    // Serial "pinch" and "drag": fingers that move, for testing gestures.
    struct Motion { int x0, y0, x1, y1, spread0, spread1; unsigned long start, ms; };
    Motion _motion = {};
    volatile bool _motionActive = false;
    volatile uint8_t _pointCount = 0;
    volatile unsigned long _pointsAt = 0;
#endif
    String _serialLine;
    SerialHandler serialHandler;
#if BOOK32_PARALLEL_EPD
    DebouncedPress _frontlightButton;
    uint32_t _frontlightPolledAt = 0;
#if defined(BOARD_METALIO_EINK4_PLUS)
    uint16_t _metalioKeysHeld = 0xFFFF;  // first poll: keys held since power-on are not presses
    // Touch and key samples from the touch task, for the loop.
    struct TouchFrame { unsigned long at; uint16_t x[2], y[2]; uint8_t count; bool home; uint8_t bezel; };
    static constexpr int TOUCH_QUEUE_LENGTH = 64;
    QueueHandle_t _touchFrames = nullptr;
    TaskHandle_t _touchTask = nullptr;
    volatile bool _touchTaskRun = false;
    std::atomic<uint16_t> _keyPresses{0};
    std::atomic<uint16_t> _keysHeldNow{0};
    volatile bool _gameKeys = false;
    // Fingers as the touch task last read them (native), for games: the loop
    // can be held for a whole refresh. A press is kept until a game has seen it.
    mutable portMUX_TYPE _liveMux = portMUX_INITIALIZER_UNLOCKED;
    uint16_t _liveX[2] = {}, _liveY[2] = {}, _pressX = 0, _pressY = 0;
    uint8_t _liveCount = 0;
    mutable bool _pressPending = false;
    static void touchTaskMain(void* arg);
#endif
    void pollFrontlightButton();
    void mappedButton(bool front);
#if defined(BOARD_METALIO_EINK4_PLUS)
    void metalioKey(int key);  // a MetalioControls::Key, as its saved action
#endif
#endif
    InputCallback callback;
    TouchCallback touchCallback;
    TaskHandle_t _taskHandle = nullptr;
    bool _taskRunning = false;

    struct InputEvent {
        InputAction action;
        uint16_t x;
        uint16_t y;
        bool touch;
    };
    static const uint8_t QUEUE_SIZE = 8;
    volatile uint8_t _queueHead = 0;
    volatile uint8_t _queueTail = 0;
    volatile unsigned long _touchCutoff = 0;
    InputEvent _queue[QUEUE_SIZE];
    portMUX_TYPE _queueMux = portMUX_INITIALIZER_UNLOCKED;

    void enqueueAction(InputAction action);
    void enqueueTouch(uint16_t x, uint16_t y);
    bool dequeueEvent(InputEvent& event);
    static void inputTask(void* parameter);
    void pollTouch();

    void onClick();
    void onDoubleClick();
    void onLongPress();
    void onUp();
    void onDown();
    void onHome();
    static void staticClick(void* ptr);
    static void staticDoubleClick(void* ptr);
    static void staticLongPress(void* ptr);
    static void staticUp(void* ptr);
    static void staticDown(void* ptr);
    static void staticHome(void* ptr);
};
