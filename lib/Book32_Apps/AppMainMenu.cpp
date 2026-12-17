#include "TouchFeedback.h"
#include "AppMainMenu.h"
#include "DisplayMgr.h"
#include "AppMgr.h"
#include "../Book32_Core/BatteryMgr.h"
#include "../Book32_Core/InputMgr.h"
#include "../Book32_Core/FontMgr.h"
#include "../Book32_Core/SoundMgr.h"
#include "../Book32_Web/WebMgr.h"
#include "../../include/Config.h"
#include "icon_update.h"
#include "../Book32_Update/GitHubMgr.h"
#include "HomeServices.h"
#include "HomeFooter.h"
#include "../Book32_Core/UiScale.h"

// No title: the tiles start near the top; the footer names InkDeck.
#if defined(BOARD_SEEED_STICKY)
// With Inkade the Sticky and Book32 have five tiles: three tighter rows end above the
// footer on its 800 px screen.
static constexpr int MENU_START_Y = 40, MENU_ROW_HEIGHT = 200;
#else
static constexpr int MENU_START_Y = Ui::y(40), MENU_ROW_HEIGHT = Ui::y(240);
#endif
// The icons are 160 px bitmaps, drawn larger on big screens (UiScale.h).
static constexpr int ICON_BITMAP = 160;
static constexpr int ICON_SIZE = Ui::s(ICON_BITMAP);
static constexpr int MENU_FONT = Ui::s(FONT_SIZE_MENU);

// A square 1-bit bitmap at `dst` px, nearest neighbour, in horizontal runs.
static void drawIcon(Book32Display& display, int x, int y, const uint8_t* bitmap) {
    if (ICON_SIZE == ICON_BITMAP) {
        display.drawBitmap(x, y, bitmap, ICON_BITMAP, ICON_BITMAP, GxEPD_BLACK);
        return;
    }
    constexpr int stride = (ICON_BITMAP + 7) / 8;
    for (int dy = 0; dy < ICON_SIZE; ++dy) {
        const uint8_t* row = bitmap + (dy * ICON_BITMAP / ICON_SIZE) * stride;
        int run = -1;
        for (int dx = 0; dx <= ICON_SIZE; ++dx) {
            bool on = false;
            if (dx < ICON_SIZE) {
                const int sx = dx * ICON_BITMAP / ICON_SIZE;
                on = pgm_read_byte(row + (sx >> 3)) & (0x80 >> (sx & 7));
            }
            if (on && run < 0) run = dx;
            else if (!on && run >= 0) {
                display.drawFastHLine(x + run, y + dy, dx - run, GxEPD_BLACK);
                run = -1;
            }
        }
    }
}
// The footer's partial refresh: the Book32's hint line over the home footer.
static constexpr int FOOTER_H = BOOK32_HAS_TOUCH ? HomeFooter::HEIGHT + 6 : HomeFooter::HEIGHT + 34;

struct MenuDirtyRect {
    int x;
    int y;
    int w;
    int h;
};

// The update card. Every board shows one on the main menu when an update is
// ready: a tile in the next free place of the 2 x 3 grid, or, when all six
// places hold apps (the Metalio with every app), a bar under the tiles, whose
// rows move closer to make room.
enum class UpdateCard : uint8_t { NONE, TILE, BAR };
static constexpr int MENU_PLACES = 6;
static constexpr int MENU_ROW_COMPACT = Ui::y(215);
static UpdateCard updateCardFor(size_t tiles, bool available) {
    if (!available) return UpdateCard::NONE;
    return tiles < MENU_PLACES ? UpdateCard::TILE : UpdateCard::BAR;
}
// The layout as last drawn: taps are tested against what is on the screen.
static UpdateCard s_card = UpdateCard::NONE;
static int s_rowHeight = MENU_ROW_HEIGHT;

static MenuDirtyRect menuBarRect(int screenW) {
    return {Ui::s(30), MENU_START_Y + 3 * MENU_ROW_COMPACT - Ui::s(4), screenW - 2 * Ui::s(30), Ui::s(50)};
}

static MenuDirtyRect menuItemRect(int index, int screenW) {
    const int COLS = 2;
    const int ROW_HEIGHT = s_rowHeight;
    const int START_Y = MENU_START_Y;
    int colWidth = screenW / COLS;
    int idx = index - 1;
    int col = idx % COLS;
    int row = idx / COLS;
    int x = col * colWidth + (colWidth - ICON_SIZE) / 2;
    int y = START_Y + row * ROW_HEIGHT;
    return {x - Ui::s(14), y - Ui::s(14), ICON_SIZE + Ui::s(28), ICON_SIZE + Ui::s(70)};
}

static MenuDirtyRect unionRect(MenuDirtyRect a, MenuDirtyRect b) {
    int x1 = min(a.x, b.x);
    int y1 = min(a.y, b.y);
    int x2 = max(a.x + a.w, b.x + b.w);
    int y2 = max(a.y + a.h, b.y + b.h);
    return {x1, y1, x2 - x1, y2 - y1};
}

bool AppMainMenu::updateAvailable() const { return HomeServices::getInstance().updateAvailable(); }

void AppMainMenu::start() {
    selectedIndex = 1; // Start with first app (skip main menu itself)
    _needsRedraw = true;
    _firstDraw = true;  // Force full refresh on first draw
    _selectionOnlyRedraw = false;
    _batteryOnlyRedraw = false;
    _previousSelectedIndex = selectedIndex;
    _lastWifiFooterText = "";
    _lastBatteryPoll = millis();
    _lastBatteryStatus = BatteryMgr::getInstance().refreshNow();
    InputMgr::getInstance().setCallback(std::bind(&AppMainMenu::handleInput, this, std::placeholders::_1));
    InputMgr::getInstance().setTouchCallback(std::bind(&AppMainMenu::handleTouch, this,
                                                       std::placeholders::_1, std::placeholders::_2));
    HomeServices::getInstance().enter();
}

void AppMainMenu::stop() {
    HomeServices::getInstance().leave();
    InputMgr::getInstance().clearCallback();
    InputMgr::getInstance().clearTouchCallback();
}

void AppMainMenu::handleTouch(uint16_t x, uint16_t y) {
    AppMgr& appMgr = AppMgr::getInstance();
    std::vector<App*>& apps = appMgr.getApps();
    // The update card as it is on the screen (s_card): a tile after the apps, or a bar.
    const int updateIndex = static_cast<int>(apps.size());
    const int maxSelectable = updateIndex - 1 + (s_card == UpdateCard::TILE ? 1 : 0);
    if (s_card == UpdateCard::BAR) {
        const MenuDirtyRect bar = menuBarRect(SCREEN_WIDTH);
        if (x >= bar.x && x < bar.x + bar.w && y >= bar.y && y < bar.y + bar.h) {
            SoundMgr::getInstance().beep();
            GitHubMgr::getInstance().triggerUpdate(SYSTEM_VERSION);
            return;
        }
    }
    for (int index = 1; index <= maxSelectable; ++index) {
        MenuDirtyRect rect = menuItemRect(index, SCREEN_WIDTH);
        if (x >= rect.x && x < rect.x + rect.w && y >= rect.y && y < rect.y + rect.h) {
            selectedIndex = index;
            SoundMgr::getInstance().beep();
            if (index == updateIndex) GitHubMgr::getInstance().triggerUpdate(SYSTEM_VERSION);
            else appMgr.switchTo(index);
            return;
        }
    }
}

void AppMainMenu::forceRedraw() {
    _firstDraw = true;  // Full-frame repaint at the new orientation
    _selectionOnlyRedraw = false;
    _batteryOnlyRedraw = false;
    _footerOnlyRedraw = false;
    _needsRedraw = true;
}

void AppMainMenu::handleInput(InputAction action) {
#if BOOK32_HAS_TOUCH
    // Sticky launches apps directly by touch; its hardware buttons are used as
    // back controls inside apps rather than navigating an invisible selection.
    (void)action;
    return;
#else
    AppMgr& appMgr = AppMgr::getInstance();
    std::vector<App*>& apps = appMgr.getApps();

    int maxSelectable = apps.size() - 1 + (updateAvailable() ? 1 : 0);
    int updateIndex = static_cast<int>(apps.size());

    if (action == INPUT_NEXT) {
        _previousSelectedIndex = selectedIndex;
        selectedIndex++;
        if (selectedIndex > maxSelectable) selectedIndex = 1;
        if (selectedIndex == 0) selectedIndex = 1; // Should not happen but safety
        _selectionOnlyRedraw = !_firstDraw;
        _needsRedraw = true;
    }
    else if (action == INPUT_SELECT) {
        if (updateAvailable() && selectedIndex == updateIndex) {
            // Update selected
             GitHubMgr::getInstance().triggerUpdate(SYSTEM_VERSION);
        }
        else if (selectedIndex > 0 && selectedIndex < (int)apps.size()) {
            appMgr.switchTo(selectedIndex);
        }
    }
#endif
}

void AppMainMenu::update() {
    unsigned long now = millis();

    if (HomeServices::getInstance().poll()) {
        // A new update notice adds a tile; Wi-Fi changes only touch the footer.
        const bool update = updateAvailable() != _shownUpdate;
        _selectionOnlyRedraw = false;
        _batteryOnlyRedraw = false;
        _footerOnlyRedraw = !_firstDraw && !update;
        _needsRedraw = true;
    }

    if (now - _lastBatteryPoll >= 10000) {
        _lastBatteryPoll = now;
        BatteryStatus status = BatteryMgr::getInstance().refreshNow();
#if BOOK32_HAS_TOUCH
        bool changed = status.charging != _lastBatteryStatus.charging ||
                       status.percentage != _lastBatteryStatus.percentage ||
                       fabsf(status.voltage - _lastBatteryStatus.voltage) >= 0.03f;
#else
        // The XIAO's ADC reading wobbles by a percent or two, and every
        // partial update drives the whole 7.5" panel. Only repaint the
        // icon-only indicator for a visible change.
        bool changed = status.charging != _lastBatteryStatus.charging ||
                       abs(status.percentage - _lastBatteryStatus.percentage) >= 5 ||
                       (status.percentage == 0) != (_lastBatteryStatus.percentage == 0);
#endif
        if (changed) {
            _lastBatteryStatus = status;
            _selectionOnlyRedraw = false;
            _batteryOnlyRedraw = !_firstDraw;
            _needsRedraw = true;
        }
    }
}

void AppMainMenu::draw() {
    if (!_needsRedraw) return;
    _needsRedraw = false;

    DisplayMgr& dispMgr = DisplayMgr::getInstance();
    Book32Display& display = dispMgr.getDisplay();
    FontMgr& fontMgr = FontMgr::getInstance();
    AppMgr& appMgr = AppMgr::getInstance();
    std::vector<App*>& apps = appMgr.getApps();

    int16_t screenW = display.width();   // 480
    int16_t screenH = display.height();  // 800

    // Layout constants
    _shownUpdate = updateAvailable();
    s_card = updateCardFor(apps.size() - 1, _shownUpdate);
    s_rowHeight = s_card == UpdateCard::BAR ? MENU_ROW_COMPACT : MENU_ROW_HEIGHT;
    const int COLS = 2;
    const int ROW_HEIGHT = s_rowHeight;
    const int START_Y = MENU_START_Y;

#if !BOOK32_HAS_TOUCH
    // Partial updates slowly accumulate ghosting on the 7.5" panel; clear it
    // with an occasional full refresh, as the reader does every N pages.
    if (!_firstDraw && ++_partialRefreshes >= MENU_FULL_REFRESH_INTERVAL) {
        _firstDraw = true;
        _selectionOnlyRedraw = false;
        _batteryOnlyRedraw = false;
        _footerOnlyRedraw = false;
    }
    if (_firstDraw) _partialRefreshes = 0;
#endif

    // Use full refresh only on first draw, partial refresh for navigation
    if (_firstDraw) {
        display.setFullWindow();
        _firstDraw = false;
    } else if (_selectionOnlyRedraw) {
        MenuDirtyRect dirty = unionRect(menuItemRect(_previousSelectedIndex, screenW),
                                       menuItemRect(selectedIndex, screenW));
        dirty.x = max(0, dirty.x);
        dirty.y = max(0, dirty.y);
        if (dirty.x + dirty.w > screenW) dirty.w = screenW - dirty.x;
        if (dirty.y + dirty.h > screenH) dirty.h = screenH - dirty.y;
        display.setPartialWindow(dirty.x, dirty.y, dirty.w, dirty.h);
    } else if (_batteryOnlyRedraw || _footerOnlyRedraw) {  // the battery is in the footer
        display.setPartialWindow(0, screenH - FOOTER_H, screenW, FOOTER_H);
    } else {
        display.setPartialWindow(0, 0, screenW, screenH);
    }
    _selectionOnlyRedraw = false;
    _batteryOnlyRedraw = false;
    _footerOnlyRedraw = false;

    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        display.setTextColor(GxEPD_BLACK);

        // === App Icons Grid ===
        int colWidth = screenW / COLS;

        for (size_t i = 0; i < apps.size(); i++) {
            if (i == 0) continue;

            App* app = apps[i];
            int idx = i - 1;
            int col = idx % COLS;
            int row = idx / COLS;

            int x = col * colWidth + (colWidth - ICON_SIZE) / 2;
            int y = START_Y + row * ROW_HEIGHT;

#if !BOOK32_HAS_TOUCH
            if ((int)i == selectedIndex) {
                display.drawRect(x - 8, y - 8, ICON_SIZE + 16, ICON_SIZE + 16, GxEPD_BLACK);
                display.drawRect(x - 7, y - 7, ICON_SIZE + 14, ICON_SIZE + 14, GxEPD_BLACK);
            }
#endif

            TouchFeedback::add(x, y, ICON_SIZE, ICON_SIZE, Ui::s(24));
            const uint8_t* icon = app->getIconImage();
            if (icon) {
                drawIcon(display, x, y, icon);
#if BOOK32_HAS_INKBOY
            } else if (strcmp(app->getName(), "Inkade") == 0) {
                // A 4 px frame as a filled shape minus its inside: nested
                // outlines with one radius leave gaps in the corners.
                // Drawn for the 160 px icon; Ui::s scales it with ICON_SIZE.
                using Ui::s;
                display.fillRoundRect(x+s(10),y+s(32),s(140),s(98),s(24),GxEPD_BLACK);
                display.fillRoundRect(x+s(14),y+s(36),s(132),s(90),s(20),GxEPD_WHITE);
                display.fillRoundRect(x+s(35),y+s(65),s(46),s(14),s(3),GxEPD_BLACK);
                display.fillRoundRect(x+s(51),y+s(49),s(14),s(46),s(3),GxEPD_BLACK);
                display.fillCircle(x+s(119),y+s(63),s(10),GxEPD_BLACK);
                display.fillCircle(x+s(98),y+s(86),s(10),GxEPD_BLACK);
                display.fillRoundRect(x+s(61),y+s(111),s(17),s(5),s(2),GxEPD_BLACK);
                display.fillRoundRect(x+s(88),y+s(111),s(17),s(5),s(2),GxEPD_BLACK);
#endif
            } else {
                display.drawRect(x, y, ICON_SIZE, ICON_SIZE, GxEPD_BLACK);
            }

#if BOOK32_HAS_TOUCH
            String name = app->getName();
            int nameWidth = fontMgr.getTextWidth(name.c_str(), MENU_FONT);
            int nameX = x + (ICON_SIZE - nameWidth) / 2;
            fontMgr.drawText(display, name.c_str(), nameX, y + ICON_SIZE + Ui::s(25), MENU_FONT, GxEPD_BLACK);
#else
            const char* name = app->getName();
            int nameWidth = fontMgr.getTextWidth(name, MENU_FONT);
            int nameX = x + (ICON_SIZE - nameWidth) / 2;
            fontMgr.drawText(display, name, nameX, y + ICON_SIZE + Ui::s(25), MENU_FONT, GxEPD_BLACK);
#endif
        }

        // The update card (see UpdateCard): a tile after the apps on every board...
        if (s_card == UpdateCard::TILE) {
            int i = apps.size(); // Index for update app (virtual index)
            int idx = i - 1;
            int col = idx % COLS;
            int row = idx / COLS;

            int x = col * colWidth + (colWidth - ICON_SIZE) / 2;
            int y = START_Y + row * ROW_HEIGHT;

#if !BOOK32_HAS_TOUCH
             if ((int)i == selectedIndex) {
                 // Selection Box
                display.drawRect(x - 8, y - 8, ICON_SIZE + 16, ICON_SIZE + 16, GxEPD_BLACK);
                display.drawRect(x - 7, y - 7, ICON_SIZE + 14, ICON_SIZE + 14, GxEPD_BLACK);
            }
#endif

            TouchFeedback::add(x, y, ICON_SIZE, ICON_SIZE, Ui::s(24));
            drawIcon(display, x, y, icon_update_160x160);

            String updateText = "Update " + HomeServices::getInstance().updateVersion();
            int nameWidth = fontMgr.getTextWidth(updateText.c_str(), MENU_FONT);
            int nameX = x + (ICON_SIZE - nameWidth) / 2;
            fontMgr.drawText(display, updateText.c_str(), nameX, y + ICON_SIZE + Ui::s(25), MENU_FONT, GxEPD_BLACK);
        }
        // ...or a bar under them when every place holds an app.
        if (s_card == UpdateCard::BAR) {
            const MenuDirtyRect bar = menuBarRect(screenW);
            const int radius = Ui::s(12);
            display.fillRoundRect(bar.x, bar.y, bar.w, bar.h, radius, GxEPD_BLACK);
            display.fillRoundRect(bar.x + 3, bar.y + 3, bar.w - 6, bar.h - 6, radius - 3, GxEPD_WHITE);
            TouchFeedback::add(bar.x, bar.y, bar.w, bar.h, radius);
            const String text = "Update " + HomeServices::getInstance().updateVersion() + "  -  tap to install";
            const int textW = fontMgr.getTextWidth(text.c_str(), MENU_FONT);
            fontMgr.drawText(display, text.c_str(), bar.x + (bar.w - textW) / 2, bar.y + bar.h / 2 + Ui::s(7),
                             MENU_FONT, GxEPD_BLACK);
        }

        // === Footer: the buttons' hint on the Book32, then the home footer ===
#if !BOOK32_HAS_TOUCH
        fontMgr.drawTextCentered(display, "Press: Next  |  Hold: Select", screenH - FOOTER_H + 22,
                                 FONT_SIZE_SMALL, GxEPD_BLACK);
#endif
        HomeFooter::draw(display, true);
        _lastWifiFooterText = HomeServices::getInstance().footerText();

    } while (display.nextPage());
}
