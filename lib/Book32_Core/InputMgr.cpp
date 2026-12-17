#include "InputMgr.h"
#include "TouchFeedback.h"
#include "SoundMgr.h"
#include "BatteryMgr.h"
#include "DisplayMgr.h"
#include <cstdlib>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#if defined(BOARD_METALIO_EINK4_PLUS)
extern "C" void metalio_expander_lock(void);
extern "C" void metalio_expander_unlock(void);
#endif
#if BOOK32_PARALLEL_EPD
#include <Wire.h>
#include <WiFi.h>
#include "LilygoControls.h"
#include "StickyGrayImage.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include "MetalioBoard.h"
#include "MetalioAudio.h"
#include "MetalioControls.h"
#endif
#endif
#include "AppMgr.h"
#include "GamepadMgr.h"

#if defined(BOARD_SEEED_STICKY)
InputMgr::InputMgr() : btn(PIN_BUTTON, true, true),
                       btnUp(PIN_BUTTON_UP, true, true),
                       btnDown(PIN_BUTTON_DOWN, true, true) {
#elif defined(PIN_BUTTON_PREV)
InputMgr::InputMgr() : btn(PIN_BUTTON, true, true),
                       btnPrev(PIN_BUTTON_PREV, true, true),
                       btnHome(PIN_BUTTON_HOME, true, true) {
#else
InputMgr::InputMgr() : btn(PIN_BUTTON, true, true) {
#endif
    callback = nullptr;
    touchCallback = nullptr;
}

InputMgr& InputMgr::getInstance() {
    static InputMgr instance;
    return instance;
}

void InputMgr::init() {
#if defined(BOARD_METALIO_EINK4_PLUS)
    MetalioControls::instance().init();
#elif BOOK32_PARALLEL_EPD
    LilygoControls::instance().init();
#endif
    btn.setDebounceMs(30);
    btn.setClickMs(100);
#if BOOK32_HAS_TOUCH
    // The Sticky shares confirm and power on GPIO4. A short release remains
    // Select/Back; holding for two seconds requests deep sleep.
    btn.setPressMs(2000);
#else
    btn.setPressMs(400);
#endif
    btn.attachClick(staticClick, this);
    btn.attachLongPressStart(staticLongPress, this);

#if defined(BOARD_SEEED_STICKY)
    btnUp.setDebounceMs(30);
    btnDown.setDebounceMs(30);
    btnUp.setClickMs(100);
    btnDown.setClickMs(100);
    btnUp.attachClick(staticUp, this);
    btnDown.attachClick(staticDown, this);
#endif
#if defined(PIN_BUTTON_PREV)
    // TRMNL kit: KEY1 turns back a page, KEY2 returns to the main menu.
    btnPrev.setDebounceMs(30);
    btnHome.setDebounceMs(30);
    btnPrev.setClickMs(100);
    btnHome.setClickMs(100);
    btnPrev.attachClick(staticUp, this);
    btnHome.attachClick(staticHome, this);
#endif
#if BOOK32_HAS_TOUCH
    touch.begin();
#endif
#if defined(BOARD_METALIO_EINK4_PLUS)
    // The main loop stops for every screen refresh (0.4 to 1.6 s here), so a
    // quick tap made meanwhile was never seen. A task samples the touch
    // controller and the expander's keys every 10 ms instead (Wire locks each
    // transaction), and the loop works through what it recorded.
    if (!_touchTask && touch.available()) {
        _touchFrames = xQueueCreate(TOUCH_QUEUE_LENGTH, sizeof(TouchFrame));
        _touchTaskRun = true;
        if (!_touchFrames || xTaskCreate(touchTaskMain, "TouchPoll", 4096, this, 5, &_touchTask) != pdPASS) {
            Serial.println("Touch task failed to start; touch is read by the loop");
            _touchTask = nullptr;
            _touchTaskRun = false;
        }
    }
#endif

#if !BOOK32_PARALLEL_EPD
    if (!_taskHandle) {
        BaseType_t result = xTaskCreatePinnedToCore(
            inputTask, "InputPoll", 4096, this, 2, &_taskHandle, 1);
        _taskRunning = (result == pdPASS);
        if (!_taskRunning) {
            Serial.println("Input task failed to start; falling back to loop polling");
            _taskHandle = nullptr;
        }
    }
#endif
}

void InputMgr::pollSerialCommands() {
    while (Serial.available()) {
        const char ch = Serial.read();
        if (ch != '\n' && ch != '\r') {
            if (_serialLine.length() < 128) _serialLine += ch;
            continue;
        }
        if (_serialLine.isEmpty()) continue;
        int x = 0, y = 0, ms = 0;
        (void)x; (void)y; (void)ms;
        const char* line = _serialLine.c_str();
        if (GamepadMgr::getInstance().serialCommand(line)) {
        }
#if BOOK32_HAS_TOUCH
        else if (sscanf(line, "tap %d %d", &x, &y) == 2) {
            // Like a finger: activity, so the CPU leaves its idle clock.
            BatteryMgr::getInstance().resetIdleTimer();
            enqueueTouch(x, y);
            Serial.printf("Serial: tap %d %d\n", x, y);
        }
        else if (sscanf(line, "mark %d %d", &x, &y) == 2) {
            // Test hook: the button a tap at x, y would flash, left inverted in
            // the drawing (not shown: read it with /api/screen.pbm). The next
            // redraw puts it back.
            Serial.printf("Serial: mark %d %d: %s\n", x, y, TouchFeedback::mark(x, y) ? "button" : "no button");
        }
#endif
#if BOOK32_HAS_MULTITOUCH
        else if (!strncmp(line, "pinch ", 6) || !strncmp(line, "drag ", 5)) {
            // pinch CX CY FROM TO MS: two fingers FROM..TO apart around (CX, CY).
            // drag X0 Y0 X1 Y1 MS: one finger from (X0, Y0) to (X1, Y1).
            Motion m = {};
            const bool pinch = line[0] == 'p';
            int ms2 = 0;
            const int n = pinch ? sscanf(line + 6, "%d %d %d %d %d", &m.x0, &m.y0, &m.spread0, &m.spread1, &ms2)
                                : sscanf(line + 5, "%d %d %d %d %d", &m.x0, &m.y0, &m.x1, &m.y1, &ms2);
            if (n == 5 && ms2 > 0) {
                if (pinch) { m.x1 = m.x0; m.y1 = m.y0; } else { m.spread0 = m.spread1 = -1; }
                m.ms = ms2;
                m.start = millis();
                _motion = m;
                _motionActive = true;
                Serial.printf("Serial: %s\n", line);
            }
        }
        else if (sscanf(line, "hold %d %d %d", &x, &y, &ms) == 3) {
            _injected = {uint16_t(x), uint16_t(y)};
            _injectedUntil = millis() + ms;
            Serial.printf("Serial: hold %d %d for %d ms\n", x, y, ms);
        }
#endif
        else if (!strncmp(line, "key ", 4)) {
            // Board-button actions, for testing without touching the device.
            const char* k = line + 4;
            const InputAction a = !strcmp(k, "next") ? INPUT_NEXT : !strcmp(k, "prev") ? INPUT_PREV
                                : !strcmp(k, "select") ? INPUT_SELECT : !strcmp(k, "back") ? INPUT_BACK
                                : !strcmp(k, "home") ? INPUT_HOME : INPUT_NONE;
            if (a != INPUT_NONE) enqueueAction(a);
            // Counts as activity, as a real press does (keeps long tests awake;
            // "key none" does only that).
            BatteryMgr::getInstance().resetIdleTimer();
            Serial.printf("Serial: key %s\n", k);
        }
        else if (!strcmp(line, "sleep off") || !strcmp(line, "sleep on")) {
            // Idle sleep off for long tests (until restart).
            const bool off = line[7] == 'f';
            BatteryMgr::getInstance().setIdleSleepSuspended(off);
            BatteryMgr::getInstance().resetIdleTimer();
            Serial.printf("Serial: idle sleep %s\n", off ? "off until restart" : "on");
        }
        else if (!strcmp(line, "cover")) {
            _serialLine = "";
            Serial.printf("Serial: cover %s\n", BatteryMgr::getInstance().previewSleepCover() ? "drawn" : "unavailable");
            return;
        }
#if BOOK32_PARALLEL_EPD
        else if (!strncmp(line, "gray pulses", 11)) {
            // Test hook: "gray pulses B0..B15 W0..W15", the black and white
            // pass counts per native level, until restart (for "gray levels").
            static uint8_t blacks[16], whites[16];
            const char* p = line + 11;
            char* end;
            int n = 0;
            for (; n < 32; ++n) {
                const long v = strtol(p, &end, 10);
                if (end == p) break;
                (n < 16 ? blacks[n] : whites[n - 16]) = uint8_t(v);
                p = end;
            }
            if (n == 32) DisplayMgr::getInstance().getDisplay().setGrayPulses(blacks, whites);
            Serial.printf("Serial: gray pulses %s\n", n == 32 ? "set" : "need 32 numbers");
        }
        else if (!strcmp(line, "gray ramp") || !strcmp(line, "gray levels")) {
            // The 16 native gray levels as labelled bands, 0 (top) to 15,
            // for measuring the panel's tone response. Each band's ends stay
            // white, a local reference that cancels uneven lighting.
            _serialLine = "";
            const bool raw = line[5] == 'l';  // "gray levels": native levels, no tone table
            Book32Display& display = DisplayMgr::getInstance().getDisplay();
            constexpr int LABEL_W = 48, LEVELS = StickyGrayImage::PANEL_TONE_COUNT;
            const int bandH = display.height() / LEVELS, w = display.width() - LABEL_W;
            uint8_t* gray = static_cast<uint8_t*>(ps_malloc(w * bandH * LEVELS));
            if (!gray) return;
            display.setFullWindow();
            display.fillScreen(GxEPD_WHITE);
            display.setTextColor(GxEPD_BLACK);
            display.setTextSize(2);
            for (int i = 0; i < LEVELS; ++i) {
                for (int row = 0; row < bandH; ++row) {
                    uint8_t* line = gray + (i * bandH + row) * w;
                    memset(line, 255, w);
                    memset(line + w / 5, raw ? i : StickyGrayImage::PANEL_TONES[i].lightness, w * 3 / 5);
                }
                display.setCursor(8, i * bandH + bandH / 2 - 7);
                display.print(i);
            }
            display.setTextSize(1);
            if (raw) {
                // White margins are level 15 in raw mode.
                for (int k = 0; k < w * bandH * LEVELS; ++k) if (gray[k] == 255) gray[k] = 15;
                display.setGrayRawOnce();
            }
            const bool drawn = display.drawGrayCover(gray, LABEL_W, 0, w, bandH * LEVELS);
            free(gray);
            Serial.printf("Serial: gray ramp %s\n", drawn ? "drawn" : "unavailable");
            return;
        }
#endif
        else if (sscanf(line, "cpu %d", &x) == 1) {
            // Test hook: the CPU clock (80, 160 or 240 MHz) until something changes it.
            setCpuFrequencyMhz(x);
            Serial.printf("Serial: cpu %u MHz\n", unsigned(getCpuFrequencyMhz()));
        }
#if defined(BOARD_METALIO_EINK4_PLUS)
        else if (sscanf(line, "volume %d", &x) == 1) {
            // Test hook: the game and music volume (as the volume keys set it).
            auto& controls = MetalioControls::instance();
            MetalioControls::Settings s = controls.settings();
            s.volume = constrain(x, 0, 100);
            controls.save(s);
            Serial.printf("Serial: volume %u%%\n", unsigned(s.volume));
        }
        else if (sscanf(line, "touchvolume %d", &x) == 1) {
            // Test hook: the touch sound's volume.
            auto& controls = MetalioControls::instance();
            MetalioControls::Settings s = controls.settings();
            s.touchVolume = constrain(x, 0, 100);
            controls.save(s);
            Serial.printf("Serial: touch volume %u%%\n", unsigned(s.touchVolume));
        }
        else if (!strcmp(line, "click")) {
            // Test hook: the touch sound and buzz, as a tap on a button makes them.
            SoundMgr::getInstance().beep();
            Serial.println("Serial: click");
        }
#if defined(BOARD_METALIO_EINK4_PLUS)
        else if (!strncmp(line, "earbuds ", 8)) {
            // "earbuds scan | list | connect <address> [name] | on | off | forget"
            const char* what = line + 8;
            if (!strcmp(what, "scan")) MetalioAudio::scanEarbuds();
            else if (!strcmp(what, "list")) {
                String address, name;
                for (size_t i = 0; MetalioAudio::device(i, address, name); ++i)
                    Serial.printf("Earbuds: %s %s\n", address.c_str(), name.c_str());
            }
            else if (!strncmp(what, "connect ", 8)) {
                String address = what + 8, name;
                const int space = address.indexOf(' ');
                if (space > 0) { name = address.substring(space + 1); address = address.substring(0, space); }
                MetalioAudio::connectEarbuds(address, name);
            }
            else if (!strcmp(what, "on")) MetalioAudio::reconnectEarbuds();
            else if (!strcmp(what, "off")) MetalioAudio::testSpeaker();
            else if (!strcmp(what, "forget")) MetalioAudio::forgetEarbuds();
            Serial.printf("Serial: %s (%s)\n", line, MetalioAudio::bluetoothStatus().c_str());
        }
        else if (!strncmp(line, "tone ", 5)) {
            // A plain square-wave beep at the system volume ("tone 0" stops it).
            const unsigned hz = unsigned(atoi(line + 5));
            MetalioAudio::tone(hz, MetalioControls::instance().settings().volume);
            Serial.printf("Serial: tone %u Hz\n", hz);
        }
        else if (!strcmp(line, "audio")) {
            MetalioAudio::printDiagnostics();
        }
        else if (!strcmp(line, "chip reset")) {
            MetalioAudio::powerCycleChip();  // the audio chip's power off and on; restarts
        }
        else if (!strncmp(line, "chip ", 5)) {
            MetalioAudio::rawCommand(line + 5);
            Serial.printf("Serial: to audio chip: %s\n", line + 5);
        }
#endif
        else if (!strcmp(line, "pmic")) {
            // Test hook: is the panel's power supply really off? Expander
            // port 0: P0.0 VCOM_CTRL, P0.1 PWRUP, P0.2 WAKEUP out; P0.7 PWR_GOOD in.
            auto read = [](uint8_t address, uint8_t reg) -> int {
                Wire.beginTransmission(address);
                Wire.write(reg);
                if (Wire.endTransmission(false) != 0) return -1;
                return Wire.requestFrom(address, uint8_t(1)) == 1 ? Wire.read() : -1;
            };
            metalio_expander_lock();
            const int in0 = read(0x20, 0x00), out0 = read(0x20, 0x02);
            const int pg = read(0x68, 0x0F), enable = read(0x68, 0x01);
            metalio_expander_unlock();
            Serial.printf("Serial: pmic lines out 0x%02X (VCOM %d PWRUP %d WAKEUP %d), in 0x%02X (PWR_GOOD %d), "
                          "TPS pg 0x%02X enable 0x%02X (-1 = asleep)\n",
                          out0 & 0xff, out0 >= 0 && (out0 & 1), out0 >= 0 && (out0 & 2) != 0, out0 >= 0 && (out0 & 4) != 0,
                          in0 & 0xff, in0 >= 0 && (in0 & 0x80) != 0, pg, enable);
        }
#endif
        else if (!strcmp(line, "membench")) {
            // Test hook: how fast each kind of memory is (8 KB, read and written).
            struct Kind { const char* name; uint32_t caps; };
            const Kind kinds[] = {{"main internal (DMA)", MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL},
                                  {"RTC region", MALLOC_CAP_RTCRAM},
                                  {"PSRAM", MALLOC_CAP_SPIRAM}};
            for (const Kind& kind : kinds) {
                const size_t size = 8192;
                volatile uint32_t* p = static_cast<uint32_t*>(heap_caps_malloc(size, kind.caps));
                if (!p) { Serial.printf("Serial: membench %s: no block\n", kind.name); continue; }
                const int64_t t0 = esp_timer_get_time();
                uint32_t sum = 0;
                for (int pass = 0; pass < 100; ++pass)
                    for (size_t i = 0; i < size / 4; ++i) { p[i] = p[i] * 3 + pass; sum += p[i]; }
                const int64_t us = esp_timer_get_time() - t0;
                Serial.printf("Serial: membench %s at %p: %lld us (%u)\n", kind.name, p, (long long)us, unsigned(sum & 0xFF));
                heap_caps_free(const_cast<uint32_t*>(p));
            }
        }
#if defined(BOARD_METALIO_EINK4_PLUS)
        else if (!strcmp(line, "heap blocks")) {
            // Test hook: what holds the main internal heap. Every block of
            // 1 KB or more, with the task whose stack it is, and totals by size.
            struct Walk { void* ptr[160]; uint32_t size[160]; unsigned n; uint32_t bytes[5]; uint32_t count[5]; uint32_t free; };
            static Walk* w = nullptr;
            if (!w) w = static_cast<Walk*>(heap_caps_malloc(sizeof(Walk), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (w) {
                memset(w, 0, sizeof(*w));
                heap_caps_walk(MALLOC_CAP_DMA, [](walker_heap_into_t, walker_block_info_t block, void* user) {
                    Walk* walk = static_cast<Walk*>(user);
                    if (!block.used) { walk->free += block.size; return true; }
                    const int bucket = block.size < 128 ? 0 : block.size < 512 ? 1 : block.size < 1024 ? 2 : block.size < 4096 ? 3 : 4;
                    walk->bytes[bucket] += block.size; ++walk->count[bucket];
                    if (block.size >= 1024 && walk->n < 160) { walk->ptr[walk->n] = block.ptr; walk->size[walk->n++] = block.size; }
                    return true;
                }, w);
                static TaskStatus_t tasks[40];
                const UBaseType_t taskCount = uxTaskGetSystemState(tasks, 40, nullptr);
                Serial.printf("Serial: main heap free %u; used under 128 B: %u in %u; under 512: %u in %u; under 1 KB: %u in %u; under 4 KB: %u in %u; larger: %u in %u\n",
                              unsigned(w->free), unsigned(w->bytes[0]), unsigned(w->count[0]), unsigned(w->bytes[1]), unsigned(w->count[1]),
                              unsigned(w->bytes[2]), unsigned(w->count[2]), unsigned(w->bytes[3]), unsigned(w->count[3]),
                              unsigned(w->bytes[4]), unsigned(w->count[4]));
                for (unsigned i = 0; i < w->n; ++i) {
                    const char* owner = "";
                    for (UBaseType_t t = 0; t < taskCount; ++t)
                        if (static_cast<void*>(tasks[t].pxStackBase) == w->ptr[i]) owner = tasks[t].pcTaskName;
                    Serial.printf("Serial: block %p %u %s\n", w->ptr[i], unsigned(w->size[i]), owner);
                }
                for (UBaseType_t t = 0; t < taskCount; ++t)
                    Serial.printf("Serial: task %s stack at %p, %u bytes never used\n", tasks[t].pcTaskName,
                                  static_cast<void*>(tasks[t].pxStackBase), unsigned(tasks[t].usStackHighWaterMark));
            }
        }
        else if (!strncmp(line, "extmem ", 7)) {
            // Test hook: plain malloc() of this many bytes or more prefers PSRAM.
            heap_caps_malloc_extmem_enable(size_t(atoi(line + 7)));
            Serial.printf("Serial: malloc prefers PSRAM from %d bytes\n", atoi(line + 7));
        }
#endif
        else if (!strcmp(line, "heap regions")) {
            // Test hook: every internal heap region, and how many tasks exist.
            Serial.printf("Serial: %u tasks; internal total %u, DMA total %u\n", unsigned(uxTaskGetNumberOfTasks()),
                          unsigned(heap_caps_get_total_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                          unsigned(heap_caps_get_total_size(MALLOC_CAP_DMA)));
            heap_caps_print_heap_info(MALLOC_CAP_INTERNAL);
        }
        else if (!strcmp(line, "heap")) {
            // Test hook: internal RAM (Wi-Fi and Bluetooth need it) and PSRAM.
            // (No largest-block query on the 16 MB PSRAM: that walk holds the
            // heap lock long enough to trip the interrupt watchdog.)
            Serial.printf("Serial: internal free %u, largest %u, min %u | dma free %u, largest %u | psram free %u\n",
                          unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                          unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                          unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                          unsigned(heap_caps_get_free_size(MALLOC_CAP_DMA)),
                          unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)),
                          unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
        }
        else if (!strncmp(line, "app ", 4)) {
            _serialLine = "";
            Serial.printf("Serial: app %s\n", line + 4);
            AppMgr::getInstance().switchTo(line + 4);
            return;
        }
#if defined(BOARD_SEEED_STICKY) || defined(BOARD_LILYGO_T5S3_PRO) || defined(BOARD_METALIO_EINK4_PLUS)
        else if (!strcmp(line, "screen")) {
            // Test hook: the drawing canvas as hex rows, for a picture of the
            // screen without a camera: "row:hex" lines of the raw canvas, 1 = white.
            _serialLine = "";
            Book32Display& display = DisplayMgr::getInstance().getDisplay();
            const uint8_t* buffer = display.getBuffer();
            const int rotation = display.getRotation();
            const int rawW = rotation & 1 ? display.height() : display.width();
            const int rawH = rotation & 1 ? display.width() : display.height();
            const int stride = (rawW + 7) / 8;
#if defined(BOARD_METALIO_EINK4_PLUS)
            Serial.setTxTimeoutMs(100);  // a reader is there: wait, don't drop rows
#endif
            Serial.printf("SCREEN %d %d %d\n", rawW, rawH, rotation);
            static const char HEX_DIGITS[] = "0123456789abcdef";
            char row[2 * 160 + 1];
            for (int y = 0; buffer && y < rawH; ++y) {
                for (int x = 0; x < stride && x < 160; ++x) {
                    row[2 * x] = HEX_DIGITS[buffer[y * stride + x] >> 4];
                    row[2 * x + 1] = HEX_DIGITS[buffer[y * stride + x] & 15];
                }
                row[2 * min(stride, 160)] = 0;
                // Numbered, so a reader can tell which rows a busy USB link
                // dropped and ask again; the pause lets native USB drain.
                Serial.printf("%d:%s\n", y, row);
                Serial.flush();
                delay(2);
            }
            Serial.println("END SCREEN");
#if defined(BOARD_METALIO_EINK4_PLUS)
            Serial.flush();
            Serial.setTxTimeoutMs(0);  // never block when nobody reads
#endif
            return;
        }
#endif
        else if (!strcmp(line, "sleep")) {
            _serialLine = "";
            Serial.println("Serial: sleep");
            BatteryMgr::getInstance().enterIdleSleep();
            return;
        }
        else if (serialHandler) serialHandler(line);
        _serialLine = "";
    }
}

void InputMgr::update() {
    pollSerialCommands();
    // Bluetooth gamepad: menu actions for new presses (games read it raw).
    GamepadMgr::getInstance().pollActions([this](int action) {
        BatteryMgr::getInstance().resetIdleTimer();
        switch (action) {
        case 1: enqueueAction(INPUT_NEXT); break;
        case 2: enqueueAction(INPUT_PREV); break;
        case 3: enqueueAction(INPUT_SELECT); break;
        case 4: enqueueAction(INPUT_BACK); break;
        case 5: enqueueAction(INPUT_HOME); break;
        }
    });
#if defined(BOARD_METALIO_EINK4_PLUS)
    MetalioControls::instance().apply();
    // A finger on the screen: the amplifier wakes now, for the tap's click.
    if (_liveCount) MetalioControls::instance().fingerDown();
    pollFrontlightButton();
    // The audio chip did not answer at start-up: its power off and on, once.
    if (MetalioAudio::powerCycleWanted()) MetalioAudio::powerCycleChip();
#elif BOOK32_PARALLEL_EPD
    LilygoControls::instance().apply();
    pollFrontlightButton();
#endif
    if (!_taskRunning) {
        btn.tick();
#if defined(BOARD_SEEED_STICKY)
        btnUp.tick();
        btnDown.tick();
#endif
#if defined(PIN_BUTTON_PREV)
        btnPrev.tick();
        btnHome.tick();
#endif
#if BOOK32_HAS_TOUCH
        pollTouch();
#endif
    }

    InputEvent event;
    while (dequeueEvent(event)) {
        // Home (LILYGO front key, gamepad Home) returns to the main menu.
        if (!event.touch && event.action == INPUT_HOME) {
            auto& apps = AppMgr::getInstance();
            if (apps.getCurrentApp() && strcmp(apps.getCurrentApp()->getName(), "Main Menu") != 0)
                apps.switchTo(0);
            continue;
        }
        if (!event.touch && event.action == INPUT_POWER_SLEEP) {
            BatteryMgr::getInstance().enterIdleSleep();
            return;
        }
        if (event.touch) {
            if (touchCallback) {
                // A tap on a button: its sound (and buzz) at once, then the
                // button darkens, then the app acts. The app's own beep for
                // the tap would be a second one, late: held back.
                SoundMgr& sound = SoundMgr::getInstance();
                if (TouchFeedback::buttonAt(event.x, event.y)) {
                    sound.beep();
                    sound.holdBeeps(true);
                }
                TouchFeedback::press(event.x, event.y);
                touchCallback(event.x, event.y);
                sound.holdBeeps(false);
            }
        } else if (callback) {
            callback(event.action);
        }
    }
}

void InputMgr::prepareForSleep() {
    if (_taskHandle) {
        vTaskDelete(_taskHandle);
        _taskHandle = nullptr;
    }
    _taskRunning = false;
#if defined(BOARD_METALIO_EINK4_PLUS)
    // Let the touch task finish its transfer and exit: deleting it could leave
    // the Wire lock held.
    _touchTaskRun = false;
    for (int i = 0; i < 50 && _touchTask; ++i) delay(2);
#endif
#if BOOK32_HAS_TOUCH
    touch.stop();
#endif
    clearCallback();
    clearTouchCallback();
}

void InputMgr::inputTask(void* parameter) {
    InputMgr* self = static_cast<InputMgr*>(parameter);
    while (true) {
        self->btn.tick();
#if defined(BOARD_SEEED_STICKY)
        self->btnUp.tick();
        self->btnDown.tick();
#endif
#if defined(PIN_BUTTON_PREV)
        self->btnPrev.tick();
        self->btnHome.tick();
#endif
#if BOOK32_HAS_TOUCH
        self->pollTouch();
#endif
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void InputMgr::enqueueAction(InputAction action) {
    if (action == INPUT_NONE) return;
    portENTER_CRITICAL(&_queueMux);
    uint8_t nextHead = (_queueHead + 1) % QUEUE_SIZE;
    if (nextHead != _queueTail) {
        _queue[_queueHead] = {action, 0, 0, false};
        _queueHead = nextHead;
    }
    portEXIT_CRITICAL(&_queueMux);
}

void InputMgr::dropInputBefore(unsigned long now) {
    portENTER_CRITICAL(&_queueMux);
    _queueTail = _queueHead;
    portEXIT_CRITICAL(&_queueMux);
    _touchCutoff = now;
}

void InputMgr::enqueueTouch(uint16_t x, uint16_t y) {
    portENTER_CRITICAL(&_queueMux);
    uint8_t nextHead = (_queueHead + 1) % QUEUE_SIZE;
    if (nextHead != _queueTail) {
        _queue[_queueHead] = {INPUT_NONE, x, y, true};
        _queueHead = nextHead;
    }
    portEXIT_CRITICAL(&_queueMux);
}

bool InputMgr::dequeueEvent(InputEvent& event) {
    bool hasEvent = false;
    portENTER_CRITICAL(&_queueMux);
    if (_queueTail != _queueHead) {
        event = _queue[_queueTail];
        _queueTail = (_queueTail + 1) % QUEUE_SIZE;
        hasEvent = true;
    }
    portEXIT_CRITICAL(&_queueMux);
    return hasEvent;
}

void InputMgr::staticClick(void* ptr) { if (ptr) static_cast<InputMgr*>(ptr)->onClick(); }
void InputMgr::staticDoubleClick(void* ptr) { if (ptr) static_cast<InputMgr*>(ptr)->onDoubleClick(); }
void InputMgr::staticLongPress(void* ptr) { if (ptr) static_cast<InputMgr*>(ptr)->onLongPress(); }
void InputMgr::staticUp(void* ptr) { if (ptr) static_cast<InputMgr*>(ptr)->onUp(); }
void InputMgr::staticDown(void* ptr) { if (ptr) static_cast<InputMgr*>(ptr)->onDown(); }
void InputMgr::staticHome(void* ptr) { if (ptr) static_cast<InputMgr*>(ptr)->onHome(); }

void InputMgr::onClick() {
    BatteryMgr::getInstance().resetIdleTimer();
#if defined(BOARD_METALIO_EINK4_PLUS)
    metalioKey(MetalioControls::KEY_BOOT);  // holding BOOT for 2 s always sleeps
#elif BOOK32_HAS_TOUCH
    enqueueAction(INPUT_SELECT);
#else
    enqueueAction(INPUT_NEXT);
#endif
}

void InputMgr::onDoubleClick() {
    BatteryMgr::getInstance().resetIdleTimer();
    enqueueAction(INPUT_PREV);
}

void InputMgr::onLongPress() {
#if BOOK32_HAS_TOUCH
    enqueueAction(INPUT_POWER_SLEEP);
#else
    BatteryMgr::getInstance().resetIdleTimer();
    enqueueAction(INPUT_SELECT);
#endif
}

void InputMgr::onUp() {
    BatteryMgr::getInstance().resetIdleTimer();
    enqueueAction(INPUT_PREV);
}

void InputMgr::onDown() {
    BatteryMgr::getInstance().resetIdleTimer();
    enqueueAction(INPUT_NEXT);
}

void InputMgr::onHome() {
    BatteryMgr::getInstance().resetIdleTimer();
    enqueueAction(INPUT_HOME);
}

#if defined(BOARD_METALIO_EINK4_PLUS)
void InputMgr::touchTaskMain(void* arg) {
    auto* self = static_cast<InputMgr*>(arg);
    TouchFrame last = {};
    uint16_t keysHeld = 0xFFFF;  // keys held since power-on are not presses
    uint32_t keysReadAt = 0;
    unsigned long failedSince = 0;
    bool full = false;
    while (self->_touchTaskRun) {
        TouchFrame f = {};
        f.at = millis();
        uint16_t xs[5], ys[5];
        const bool read = self->touch.readPoints(xs, ys, f.count, f.home);
        // Diagnostics: say when the controller stops answering, and for how long.
        if (!read && !failedSince) {
            failedSince = f.at ? f.at : 1;
            Serial.println("Touch task: controller not answering");
        } else if (read && failedSince) {
            Serial.printf("Touch task: controller back after %lu ms\n", (unsigned long)(f.at - failedSince));
            failedSince = 0;
        }
        if (uxQueueSpacesAvailable(self->_touchFrames) == 0 && !full) {
            full = true;
            Serial.println("Touch task: queue full (loop not reading touch)");
        } else if (uxQueueSpacesAvailable(self->_touchFrames) > 0) {
            full = false;
        }
        if (read) {
            if (f.count > 2) f.count = 2;
            for (uint8_t i = 0; i < f.count; ++i) { f.x[i] = xs[i]; f.y[i] = ys[i]; }
            f.bezel = self->touch.takeBezelPress();
            portENTER_CRITICAL(&self->_liveMux);
            if (f.count && !self->_liveCount) {
                self->_pressX = f.x[0]; self->_pressY = f.y[0];
                self->_pressPending = true;
            }
            self->_liveCount = f.count;
            for (uint8_t i = 0; i < f.count; ++i) { self->_liveX[i] = f.x[i]; self->_liveY[i] = f.y[i]; }
            portEXIT_CRITICAL(&self->_liveMux);
            // Keep every change of finger count and every key; moves only
            // while there is room, so a long drag cannot push out a tap.
            const bool changed = f.count != last.count || f.home || f.bezel;
            // Diagnostics: every finger down and lift the controller reports.
            if (f.count != last.count)
                Serial.printf("Touch task: %u finger(s) at %u,%u (wifi %s)\n", f.count, f.count ? f.x[0] : 0,
                              f.count ? f.y[0] : 0, WiFi.getMode() == WIFI_OFF ? "off" : "on");
            const bool moved = f.count && (f.x[0] != last.x[0] || f.y[0] != last.y[0] ||
                                           f.x[1] != last.x[1] || f.y[1] != last.y[1]);
            if (changed || (moved && uxQueueSpacesAvailable(self->_touchFrames) > 8)) {
                if (xQueueSend(self->_touchFrames, &f, 0) == pdTRUE) last = f;
            }
        }
        if (f.at - keysReadAt >= 20) {
            keysReadAt = f.at;
            const uint16_t held = MetalioBoard::heldKeys();
            self->_keyPresses.fetch_or(held & ~keysHeld);
            self->_keysHeldNow = held;
            keysHeld = held;
        }
        // The motor's pulse ends here too: the loop is held for a whole
        // screen refresh, which made a 35 ms buzz last as long.
        MetalioControls::instance().endVibration();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    self->_touchTask = nullptr;
    vTaskDelete(nullptr);
}
#endif

void InputMgr::pollTouch() {
#if BOOK32_HAS_TOUCH
#if BOOK32_HAS_MULTITOUCH
    uint16_t nx[5], ny[5];
#if defined(BOARD_METALIO_EINK4_PLUS)
    if (_touchTask) {
        // Oldest first, each as it was when it happened.
        TouchFrame f;
        while (xQueueReceive(_touchFrames, &f, 0) == pdTRUE) {
            if (f.bezel) {
                BatteryMgr::getInstance().resetIdleTimer();
                metalioKey(f.bezel == 2 ? MetalioControls::KEY_LEFT_BAR : MetalioControls::KEY_RIGHT_BAR);
            }
            for (uint8_t i = 0; i < f.count; ++i) { nx[i] = f.x[i]; ny[i] = f.y[i]; }
            touchPoints(nx, ny, f.count, f.home, f.at);
        }
        return;
    }
#endif
    uint8_t count = 0;
    bool homePressed = false;
    if (!touch.readPoints(nx, ny, count, homePressed)) return;
    touchPoints(nx, ny, count, homePressed, millis());
#else
    bool touching = false;
    uint16_t nativeX = 0;
    uint16_t nativeY = 0;
    if (!touch.readFrame(touching, nativeX, nativeY)) return;
    touchState(touching, nativeX, nativeY, millis());
#endif
#endif
}

#if BOOK32_HAS_TOUCH
#if BOOK32_HAS_MULTITOUCH
void InputMgr::touchPoints(const uint16_t* nx, const uint16_t* ny, uint8_t count, bool homePressed,
                           unsigned long at) {
    // LILYGO polls on the display-owning loop (all H752-01 peripherals share
    // Wire); Sticky polls from the input task; the Metalio from its touch
    // task. All keep every held finger.
    _pointCount = 0;
    _pointsAt = at;
#if BOOK32_PARALLEL_EPD
    if (homePressed) {
        _touchDown = false; // Cancel any pending screen tap; bezel is separate.
#if defined(BOARD_METALIO_EINK4_PLUS)
        BatteryMgr::getInstance().resetIdleTimer();
        metalioKey(MetalioControls::KEY_ROUND);
#else
        mappedButton(true);
#endif
        return;
    }
#endif
    uint8_t kept = 0;
    for (uint8_t i = 0; i < count; ++i) {
        uint16_t sx, sy;
        if (DisplayMgr::getInstance().mapNativeTouchToScreen(nx[i], ny[i], sx, sy))
            _points[kept++] = {sx, sy};
    }
    _pointCount = kept;
    const bool touching = _pointCount > 0;
    touchState(touching, touching ? nx[0] : 0, touching ? ny[0] : 0, at);
}
#endif

void InputMgr::touchState(bool touching, uint16_t nativeX, uint16_t nativeY, unsigned long at) {
    uint16_t x = _touchLastX;
    uint16_t y = _touchLastY;
    if (touching && !DisplayMgr::getInstance().mapNativeTouchToScreen(nativeX, nativeY, x, y)) return;

    if (touching) {
        if (!_touchDown) {
            _touchDown = true;
            _touchMoved = false;
            _touchStartX = _touchLastX = x;
            _touchStartY = _touchLastY = y;
            _touchStartedAt = at;
        } else {
            _touchLastX = x;
            _touchLastY = y;
            if (abs(static_cast<int>(x) - static_cast<int>(_touchStartX)) > 24 ||
                abs(static_cast<int>(y) - static_cast<int>(_touchStartY)) > 24) {
                _touchMoved = true;
            }
        }
    } else if (_touchDown) {
        unsigned long held = at - _touchStartedAt;
        _touchDown = false;
        if (_touchMoved || held >= 1200)
            Serial.printf("Touch: lift ignored (%s, held %lu ms)\n", _touchMoved ? "moved" : "long", held);
        if (int32_t(_touchStartedAt - _touchCutoff) < 0) {
            Serial.printf("Touch: tap at %u,%u dropped (made while the screen changed)\n", _touchLastX, _touchLastY);
        } else if (!_touchMoved && held < 1200) {
            BatteryMgr::getInstance().resetIdleTimer();
            const unsigned long late = millis() - at;
            Serial.printf("Touch: tap at %u,%u, %lu ms after lift\n", _touchLastX, _touchLastY, late);
            enqueueTouch(_touchLastX, _touchLastY);
        }
    }
}
#endif

#if BOOK32_PARALLEL_EPD
void InputMgr::pollFrontlightButton() {
    const uint32_t now = millis();
    if (uint32_t(now - _frontlightPolledAt) < 20) return;
    _frontlightPolledAt = now;
#if defined(BOARD_METALIO_EINK4_PLUS)
    // Bezel PREV / NEXT (touch controller) and the expander's side keys, on the
    // display-owning loop like every other I2C device. Keys act on press.
    // Each key does what Settings > Light & buttons assigns it.
    uint16_t pressed;
    if (_touchTask) {
        pressed = _keyPresses.exchange(0);  // recorded by the touch task
    } else {
        if (const uint8_t bezel = touch.takeBezelPress()) {
            BatteryMgr::getInstance().resetIdleTimer();
            metalioKey(bezel == 2 ? MetalioControls::KEY_LEFT_BAR : MetalioControls::KEY_RIGHT_BAR);
        }
        const uint16_t held = MetalioBoard::heldKeys();
        pressed = held & ~_metalioKeysHeld;
        _metalioKeysHeld = held;
    }
    if (!pressed) return;
    BatteryMgr::getInstance().resetIdleTimer();
    {
        // In a game only volume actions run (page turns and the like would
        // reach the game as keys).
        const auto& keys = MetalioControls::instance().settings().keys;
        auto volume = [&](int key) {
            return keys[key] == MetalioControls::LOUDER || keys[key] == MetalioControls::QUIETER;
        };
        if ((pressed & (1u << MetalioBoard::PIN_VOLUME_UP)) && (!_gameKeys || volume(MetalioControls::KEY_VOLUME_UP)))
            metalioKey(MetalioControls::KEY_VOLUME_UP);
        if ((pressed & (1u << MetalioBoard::PIN_VOLUME_DOWN)) && (!_gameKeys || volume(MetalioControls::KEY_VOLUME_DOWN)))
            metalioKey(MetalioControls::KEY_VOLUME_DOWN);
    }
    if (pressed & (1u << MetalioBoard::PIN_POWER_KEY)) metalioKey(MetalioControls::KEY_POWER);
#else
    // Run only on the display-owning loop, never a second I2C task. FastEPD
    // already configures IO1_2 as input; do not touch its cached power outputs.
    Wire.beginTransmission(FRONTLIGHT_BUTTON_I2C_ADDRESS);
    Wire.write(FRONTLIGHT_BUTTON_INPUT_REGISTER);
    bool valid = Wire.endTransmission(false) == 0;
    bool pressed = false;
    if (valid) {
        valid = Wire.requestFrom(uint8_t(FRONTLIGHT_BUTTON_I2C_ADDRESS), uint8_t(1)) == 1;
        if (valid) pressed = (Wire.read() & FRONTLIGHT_BUTTON_MASK) == 0;
        else while (Wire.available()) Wire.read();
    }
    if (_frontlightButton.update(valid, pressed, now)) {
        mappedButton(false);
    }
#endif
}

#if defined(BOARD_METALIO_EINK4_PLUS)
void InputMgr::metalioKey(int key) {
    static const InputAction actions[] = {INPUT_NEXT, INPUT_PREV, INPUT_SELECT, INPUT_BACK, INPUT_HOME};
    const auto action = MetalioControls::instance().keyPressed(MetalioControls::Key(key));
    if (action <= MetalioControls::HOME) enqueueAction(actions[action]);
    else if (action == MetalioControls::SLEEP) enqueueAction(INPUT_POWER_SLEEP);
}
#endif

void InputMgr::mappedButton(bool front) {
    const auto action = front ? LilygoControls::instance().frontAction() : LilygoControls::instance().sideAction();
    BatteryMgr::getInstance().resetIdleTimer();
    if (action == LilygoControls::HOME) enqueueAction(INPUT_HOME);
    else if (action == LilygoControls::BACK) enqueueAction(INPUT_BACK);
    else if (action == LilygoControls::LIGHT) {
        auto& display = DisplayMgr::getInstance().getDisplay();
        display.setFrontlight(!display.frontlightOn());
        Serial.printf("Frontlight: %s (%s)\n", display.frontlightOn() ? "on" : "off", front ? "front touch key" : "S3 switch");
    }
}

#endif

#if BOOK32_HAS_MULTITOUCH
uint8_t InputMgr::heldTouches(TouchPoint* points) const {
    uint8_t count = 0;
#if defined(BOARD_METALIO_EINK4_PLUS)
    if (_touchTask) {
        // Straight from the touch task: a finger held still stays held, and a
        // press that came and went during a refresh is reported once.
        uint16_t nx[2], ny[2];
        uint8_t live;
        portENTER_CRITICAL(&_liveMux);
        live = _liveCount;
        for (uint8_t i = 0; i < live; ++i) { nx[i] = _liveX[i]; ny[i] = _liveY[i]; }
        if (!live && _pressPending) { nx[0] = _pressX; ny[0] = _pressY; live = 1; }
        _pressPending = false;
        portEXIT_CRITICAL(&_liveMux);
        for (uint8_t i = 0; i < live; ++i) {
            uint16_t sx, sy;
            if (DisplayMgr::getInstance().mapNativeTouchToScreen(nx[i], ny[i], sx, sy)) points[count++] = {sx, sy};
        }
    } else
#endif
    {
        count = millis() - _pointsAt > 250 ? 0 : _pointCount;
        for (uint8_t i = 0; i < count; ++i) points[i] = _points[i];
    }
    if (count < 5 && long(_injectedUntil - millis()) > 0) points[count++] = _injected;
    if (_motionActive && count < 4) {
        const Motion& m = _motion;
        const unsigned long elapsed = millis() - m.start;
        if (elapsed <= m.ms) {
            const float t = float(elapsed) / m.ms;
            const int x = m.x0 + int((m.x1 - m.x0) * t), y = m.y0 + int((m.y1 - m.y0) * t);
            if (m.spread0 >= 0) {
                const int half = (m.spread0 + int((m.spread1 - m.spread0) * t)) / 2;
                points[count++] = {uint16_t(max(0, x - half)), uint16_t(y)};
                points[count++] = {uint16_t(x + half), uint16_t(y)};
            } else {
                points[count++] = {uint16_t(x), uint16_t(y)};
            }
        }
    }
    return count;
}
#endif
