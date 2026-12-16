#include "AppHeader.h"
#include "TouchFeedback.h"
#include <GxEPD2.h>  // GxEPD_BLACK / GxEPD_WHITE
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSans18pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>

namespace AppHeader {
namespace {
constexpr bool BIG = BOOK32_UI_SCALE_PCT > 100;

// A small house: roof and body, drawn in `color`, fitting a size x size box.
void drawHouse(Adafruit_GFX& d, int x, int y, int size, uint16_t color) {
    const int mid = x + size / 2, roofBottom = y + size * 9 / 20;
    for (int t = 0; t < (BIG ? 3 : 2); ++t) {
        d.drawLine(x + t, roofBottom, mid, y + t, color);
        d.drawLine(mid, y + t, x + size - 1 - t, roofBottom, color);
    }
    const int bodyX = x + size / 6, bodyW = size - 2 * (size / 6), bodyH = y + size - roofBottom;
    for (int t = 0; t < (BIG ? 3 : 2); ++t)
        d.drawRect(bodyX + t, roofBottom + t, bodyW - 2 * t, bodyH - 2 * t, color);
    // The door.
    const int doorW = bodyW / 3;
    d.fillRect(mid - doorW / 2, y + size - bodyH / 2, doorW, bodyH / 2, color);
}

// A left-pointing chevron in a size x size box.
void drawChevron(Adafruit_GFX& d, int x, int y, int size, uint16_t color) {
    const int tipX = x + size / 4, rightX = x + size * 3 / 4, midY = y + size / 2;
    for (int t = 0; t < (BIG ? 4 : 3); ++t) {
        d.drawLine(rightX + t, y + 1, tipX + t, midY, color);
        d.drawLine(tipX + t, midY, rightX + t, y + size - 2, color);
    }
}
}  // namespace

void drawButton(Adafruit_GFX& display, Kind kind, bool selected) {
    // The button: a double rounded outline, filled when selected by keys.
    const Rect b = button();
    const int radius = Ui::s(8);
    TouchFeedback::add(b.x, b.y, b.w, b.h, radius);
    const uint16_t ink = selected ? GxEPD_WHITE : GxEPD_BLACK;
    if (selected) {
        display.fillRoundRect(b.x, b.y, b.w, b.h, radius, GxEPD_BLACK);
    } else {
        display.drawRoundRect(b.x, b.y, b.w, b.h, radius, GxEPD_BLACK);
        display.drawRoundRect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, radius - 1, GxEPD_BLACK);
    }
    const int icon = Ui::s(20), pad = Ui::s(10);
    const int iconX = b.x + pad, iconY = b.y + (b.h - icon) / 2;
    if (kind == HOME) drawHouse(display, iconX, iconY, icon, ink);
    else drawChevron(display, iconX, iconY, icon, ink);

    const char* text = label(kind);
    display.setFont(BIG ? &FreeSans18pt7b : &FreeSans12pt7b);
    display.setTextColor(ink);
    int16_t bx, by;
    uint16_t bw, bh;
    display.getTextBounds(text, 0, 0, &bx, &by, &bw, &bh);
    const int textLeft = iconX + icon + Ui::s(6);
    const int textX = textLeft + (b.x + b.w - Ui::s(6) - textLeft - int(bw)) / 2 - bx;
    display.setCursor(textX, b.y + (b.h - int(bh)) / 2 - by);
    display.print(text);
    display.setTextColor(GxEPD_BLACK);
}

void draw(Adafruit_GFX& display, const char* title, Kind kind, bool selected) {
    const int w = display.width(), h = height();
    display.fillRect(0, 0, w, h, GxEPD_WHITE);
    drawButton(display, kind, selected);
    const Rect b = button();
    int16_t bx, by;
    uint16_t bw, bh;

    // The title, vertically centred on the button, cut to the screen width.
    if (title && *title) {
        display.setFont(BIG ? &FreeSansBold18pt7b : &FreeSansBold12pt7b);
        display.setTextColor(GxEPD_BLACK);
        const int left = titleX(), room = w - left - Ui::s(10);
        String shown = title;
        display.getTextBounds(shown.c_str(), 0, 0, &bx, &by, &bw, &bh);
        while (shown.length() > 1 && int(bw) > room) {
            shown.remove(shown.length() - 1);
            display.getTextBounds((shown + "...").c_str(), 0, 0, &bx, &by, &bw, &bh);
            if (int(bw) <= room) shown += "...";
        }
        display.getTextBounds(shown.c_str(), 0, 0, &bx, &by, &bw, &bh);
        display.setCursor(left - bx, b.y + (b.h - int(bh)) / 2 - by);
        display.print(shown);
    }

    // The rule.
    display.fillRect(0, h - (BIG ? 3 : 2), w, BIG ? 3 : 2, GxEPD_BLACK);
    display.setTextColor(GxEPD_BLACK);
}
}  // namespace AppHeader
