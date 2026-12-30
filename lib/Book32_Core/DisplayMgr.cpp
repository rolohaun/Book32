#include "TouchFeedback.h"
#include "DisplayMgr.h"
#include "BootAnimation.h"
#include "../../include/Config.h"
#include "Book32FS.h"
#include "BatteryMgr.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSans18pt7b.h>
#include "UiScale.h"
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold24pt7b.h>

static void drawCenteredText(Book32Display& display, const char* text, const GFXfont* font, int16_t baseline, uint16_t color) {
    int16_t x1, y1;
    uint16_t w, h;
    display.setFont(font);
    display.setTextColor(color);
    display.setTextSize(1);
    display.getTextBounds(text, 0, baseline, &x1, &y1, &w, &h);
    display.setCursor((display.width() - w) / 2 - x1, baseline);
    display.print(text);
}

// Big screens (UiScale.h) get the boot screen scaled up, fonts a size larger.
static constexpr bool BOOT_BIG = BOOK32_UI_SCALE_PCT > 100;

static void drawBootProgress(Book32Display& display, uint8_t progress, const char* status) {
    int16_t screenW = display.width();
    const int16_t barW = Ui::s(320);
    const int16_t barH = Ui::s(28);
    const int16_t barX = (screenW - barW) / 2;
    const int16_t barY = Ui::y(430);
    const int16_t fillW = ((barW - 8) * progress) / 100;

    char percentText[8];
    snprintf(percentText, sizeof(percentText), "%u%%", (unsigned int)progress);

    display.fillRect(barX - 20, barY - 8, barW + 40, Ui::s(150), GxEPD_WHITE);
    display.drawRoundRect(barX, barY, barW, barH, 7, GxEPD_BLACK);
    display.drawRoundRect(barX + 2, barY + 2, barW - 4, barH - 4, 5, GxEPD_BLACK);
    if (fillW > 0) {
        display.fillRoundRect(barX + 4, barY + 4, fillW, barH - 8, 3, GxEPD_BLACK);
    }

    drawCenteredText(display, percentText, BOOT_BIG ? &FreeSansBold24pt7b : &FreeSansBold18pt7b, barY + Ui::s(76),
                     GxEPD_BLACK);
    drawCenteredText(display, status, BOOT_BIG ? &FreeSans18pt7b : &FreeSans12pt7b, barY + Ui::s(116), GxEPD_BLACK);
}

// The orientation is mirrored into NVS so the very first boot frame is drawn
// the right way up; /display_config.json (on ebook storage) stays the source
// of truth and is re-applied by loadDisplaySettings() once storage mounts.
#if !BOOK32_HAS_TOUCH
static const unsigned long PANEL_POWER_HOLD_MS = 10000;
#endif

static const char* ROTATION_PREFS_NAMESPACE = "display";
static const char* ROTATION_PREFS_KEY = "rotation";

static int loadCachedRotation() {
    Preferences prefs;
    int rotation = 3;
    if (prefs.begin(ROTATION_PREFS_NAMESPACE, true)) {
        rotation = prefs.getInt(ROTATION_PREFS_KEY, 3);
        prefs.end();
    }
    return (rotation == 1 || rotation == 3) ? rotation : 3;
}

static void saveCachedRotation(int rotation) {
    Preferences prefs;
    if (prefs.begin(ROTATION_PREFS_NAMESPACE, false)) {
        prefs.putInt(ROTATION_PREFS_KEY, rotation);
        prefs.end();
    }
}

// Constructor with Pin mapping
// GxEPD2_420(int16_t cs, int16_t dc, int16_t rst, int16_t busy)
#if BOOK32_HAS_TOUCH
DisplayMgr::DisplayMgr() : display() {}
#else
DisplayMgr::DisplayMgr() : display(GxEPD2_750_T7_Fast(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY)) {}
#endif

DisplayMgr& DisplayMgr::getInstance() {
    static DisplayMgr instance;
    return instance;
}

void DisplayMgr::init() {
    // For ESP32-S3 we must initialize SPI with custom pins before display.init
#if !BOOK32_PARALLEL_EPD
    SPI.begin(EPD_SCK, EPD_MISO, EPD_MOSI, EPD_CS);
#endif
#if !BOOK32_HAS_TOUCH
    // GxEPD2 defaults to 4MHz and sends 48KB frames byte by byte. The UC8179
    // controller accepts writes well above 10MHz; stay conservative for the
    // DIY kit's wiring.
    display.epd2.selectSPI(SPI, SPISettings(10000000, MSBFIRST, SPI_MODE0));
#endif

    _rotation = loadCachedRotation();
    display.init(115200, true, 10, false);

    display.setRotation(_rotation); // Portrait mode (480x800); _rotation = 1 or 3
    display.setTextColor(GxEPD_BLACK);
    display.setFont(NULL);

    Serial.printf("Display initialized: %dx%d (rotation %d)\n", display.width(), display.height(), _rotation);
}

void DisplayMgr::setRotation(int rotation) {
    // Constrain to the two portrait orientations so layouts never break.
    if (rotation != 1 && rotation != 3) rotation = 3;
    bool changed = (rotation != _rotation);
#if BOOK32_ASYNC_BOOT_SCREEN
    // Never rotate the canvas underneath a boot frame that is being drawn.
    if (changed) waitForBootScreenIdle();
#endif
    _rotation = rotation;
    if (changed) saveCachedRotation(rotation);
    display.setRotation(_rotation);
    // Only invalidate the boot screen when the orientation actually changes, so
    // a no-op load at boot doesn't trigger a full refresh mid-sequence. Live
    // (post-boot) rotation changes repaint via the active app's forceRedraw().
    if (changed) _bootScreenActive = false;
    Serial.printf("Display rotation set to %d (changed=%d)\n", _rotation, changed);
}

bool DisplayMgr::mapNativeTouchToScreen(uint16_t nativeX, uint16_t nativeY,
                                        uint16_t& screenX, uint16_t& screenY) const {
#if BOOK32_PARALLEL_EPD
    // The drawing rotation: Inkade turns it to landscape while a game plays.
    return LilygoLayout::mapTouch(nativeX, nativeY, display.getRotation(), screenX, screenY);
#else
    // Native panel coordinates are 800x480. These transformations mirror
    // Adafruit_GFX's rotation mapping into Book32's 480x800 portrait space.
    if (nativeX >= PANEL_WIDTH || nativeY >= PANEL_HEIGHT) return false;
#if defined(BOARD_SEEED_STICKY)
    // Inkade turns the drawing to landscape (0, 2) while a game plays.
    const int drawing = display.getRotation();
    if (drawing == 0 || drawing == 2) {
        screenX = drawing == 0 ? nativeX : PANEL_WIDTH - 1 - nativeX;
        screenY = drawing == 0 ? nativeY : PANEL_HEIGHT - 1 - nativeY;
        return true;
    }
#endif
    if (_rotation == 1) {
        screenX = nativeY;
        screenY = PANEL_WIDTH - 1 - nativeX;
    } else {
        screenX = PANEL_HEIGHT - 1 - nativeY;
        screenY = nativeX;
    }
    return screenX < SCREEN_WIDTH && screenY < SCREEN_HEIGHT;
#endif
}

void DisplayMgr::loadDisplaySettings() {
    int rotation = 3;  // Default: buttons on the right
    if (EbookFS.exists("/display_config.json")) {
        File file = EbookFS.open("/display_config.json", "r");
        if (file) {
            DynamicJsonDocument doc(256);
            if (!deserializeJson(doc, file)) {
                rotation = doc["rotation"] | 3;
            }
            file.close();
        }
    }
    setRotation(rotation);
    Serial.printf("Loaded display settings: rotation=%d\n", _rotation);
}

void DisplayMgr::clear() {
    display.clearScreen();
}

void DisplayMgr::fullRefresh() {
    display.refresh(false); // Full update
}

void DisplayMgr::showBootScreen(uint8_t progress, const char* status) {
    if (progress > 100) progress = 100;
    if (!status) status = "";
    if (!_bootAnimationDone) {
        if (!_bootAnimationTried) {
            _bootAnimationTried = true;
            _bootAnimation = BootAnimation::start();
        }
        if (_bootAnimation) {
            BootAnimation::setProgress(progress);
            return;
        }
    }

#if BOOK32_ASYNC_BOOT_SCREEN
    if (!_bootFinished) {
        if (!_bootLock) _bootLock = xSemaphoreCreateMutex();
        if (_bootLock) {
            xSemaphoreTake(_bootLock, portMAX_DELAY);
            _bootProgress = progress;
            strlcpy(_bootStatus, status, sizeof(_bootStatus));
            _bootPending = true;
            bool startWorker = !_bootTaskRunning;
            if (startWorker) _bootTaskRunning = true;
            xSemaphoreGive(_bootLock);

            if (!startWorker) return;
            if (xTaskCreatePinnedToCore(bootScreenTask, "BootScreen", 6144, this, 1, nullptr, 1) == pdPASS) {
                return;
            }
            // No worker: fall through and draw this status synchronously.
            xSemaphoreTake(_bootLock, portMAX_DELAY);
            _bootTaskRunning = false;
            _bootPending = false;
            xSemaphoreGive(_bootLock);
        }
    }
#endif
    renderBootScreen(progress, status);
}

#if BOOK32_ASYNC_BOOT_SCREEN
void DisplayMgr::bootScreenTask(void* parameter) {
    DisplayMgr* self = static_cast<DisplayMgr*>(parameter);
    for (;;) {
        xSemaphoreTake(self->_bootLock, portMAX_DELAY);
        if (!self->_bootPending) {
            self->_bootTaskRunning = false;
            xSemaphoreGive(self->_bootLock);
            break;
        }
        uint8_t progress = self->_bootProgress;
        char status[sizeof(self->_bootStatus)];
        strlcpy(status, self->_bootStatus, sizeof(status));
        self->_bootPending = false;
        xSemaphoreGive(self->_bootLock);

        self->renderBootScreen(progress, status);
    }
    vTaskDelete(nullptr);
}

void DisplayMgr::waitForBootScreenIdle() {
    while (_bootTaskRunning) delay(5);
}
#endif

void DisplayMgr::finishBootScreen() {
    if (_bootAnimation) BootAnimation::finish();
    _bootAnimation = false;
    _bootAnimationDone = true;
#if BOOK32_PARALLEL_EPD
    // The first screen after boot (menu or resumed book) is a real full refresh.
    display.forceNextFull();
#endif
#if BOOK32_ASYNC_BOOT_SCREEN
    // A status not yet on the panel would cost a refresh (~1 s) only for the
    // first screen to replace it: drop it, and wait for the frame being drawn.
    if (_bootLock) {
        xSemaphoreTake(_bootLock, portMAX_DELAY);
        _bootPending = false;
        xSemaphoreGive(_bootLock);
    }
    waitForBootScreenIdle();
    _bootFinished = true;
#endif
}

void DisplayMgr::renderBootScreen(uint8_t progress, const char* status) {
#if BOOK32_BOOT_SCREEN_ONCE
    if (_bootScreenActive) return;
#endif
    int16_t screenW = display.width();
    int16_t screenH = display.height();

    bool drawFullFrame = !_bootScreenActive;
    if (drawFullFrame) {
        display.setFullWindow();
        _bootScreenActive = true;
    } else {
        display.setPartialWindow(60, Ui::y(410), screenW - 120, Ui::s(180));
    }

    const int16_t frameInset = 18;
    const int16_t logoY = Ui::y(185);
    const int16_t titleY = Ui::y(330);
    auto S = [](int v) { return int16_t(Ui::s(v)); };

    display.firstPage();
    do {
        display.setTextColor(GxEPD_BLACK);
        display.setTextSize(1);

        if (drawFullFrame) {
            display.fillScreen(GxEPD_WHITE);
            display.drawRect(frameInset, frameInset, screenW - (frameInset * 2), screenH - (frameInset * 2), GxEPD_BLACK);
            display.drawFastHLine(54, 64, screenW - 108, GxEPD_BLACK);
            display.drawFastHLine(54, screenH - 64, screenW - 108, GxEPD_BLACK);

            // An open book; lines twice as thick when scaled up.
            const int16_t logoX = (screenW - S(116)) / 2, line = BOOT_BIG ? 2 : 1;
            for (int16_t i = 0; i < line; ++i) {
                display.drawRoundRect(logoX + i, logoY + i, S(54) - 2 * i, S(70) - 2 * i, S(5), GxEPD_BLACK);
                display.drawRoundRect(logoX + S(62) + i, logoY + i, S(54) - 2 * i, S(70) - 2 * i, S(5), GxEPD_BLACK);
            }
            display.fillRect(logoX + S(55), logoY + S(6), S(6), S(58), GxEPD_BLACK);
            for (int16_t row : {18, 32, 46}) {
                const int16_t w = S(row == 46 ? 28 : 34);
                display.fillRect(logoX + S(10), logoY + S(row), w, line, GxEPD_BLACK);
                display.fillRect(logoX + S(72), logoY + S(row), w, line, GxEPD_BLACK);
            }

            drawCenteredText(display, "InkDeck", &FreeSansBold24pt7b, titleY, GxEPD_BLACK);
            drawCenteredText(display, DEVICE_NAME, BOOT_BIG ? &FreeSans18pt7b : &FreeSans12pt7b, titleY + S(42),
                             GxEPD_BLACK);

            char versionText[20];
            snprintf(versionText, sizeof(versionText), "v%s", SYSTEM_VERSION);
            drawCenteredText(display, versionText, BOOT_BIG ? &FreeSans12pt7b : &FreeSans9pt7b, screenH - 96,
                             GxEPD_BLACK);
        }

#if BOOK32_BOOT_SCREEN_ONCE
        (void)progress;
        (void)status;
        drawCenteredText(display, "Starting...", &FreeSans12pt7b, Ui::y(500), GxEPD_BLACK);
#else
        drawBootProgress(display, progress, status);
#endif
    } while (display.nextPage());
}

void DisplayMgr::update() {
    TouchFeedback::tick();  // a pressed button back to normal, if nothing redrew it
#if defined(BOARD_METALIO_EINK4_PLUS)
    display.maintain(BatteryMgr::getInstance().getLastActivityTime());
#endif
#if !BOOK32_HAS_TOUCH
    // GxEPD2 only powers the 7.5" panel down after a full refresh; partial
    // updates leave its high-voltage booster on indefinitely, which slowly
    // darkens the panel edge. Keep it armed briefly after a button press so
    // quick page turns skip the ~150ms re-arm, then power it down.
    // powerOff() is a no-op when already off.
    if (millis() - BatteryMgr::getInstance().getLastActivityTime() >= PANEL_POWER_HOLD_MS) {
        display.powerOff();
    }
#endif
}
