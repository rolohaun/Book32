#pragma once
#include <Adafruit_GFX.h>
#include "UiScale.h"

// The one header every app screen uses: a button in the top-left corner, the
// screen's title beside it, a rule underneath. An app's top-level screen gets
// HOME (back to the home screen, AppMgr::switchTo(0)); a screen inside an app
// gets BACK (one level up). Same place, size, style and wording everywhere.
// Sizes follow UiScale.h, so the Metalio's larger screen gets a larger header.
namespace AppHeader {
enum Kind : uint8_t { HOME, BACK };

struct Rect { int x, y, w, h; };

// Height of the header, rule included: content starts below this.
constexpr int height() { return Ui::s(64); }
// The button's outline.
constexpr Rect button() { return {Ui::s(10), Ui::s(10), Ui::s(112), Ui::s(44)}; }

// Draws the header over whatever is there (it clears its own band).
// `selected` fills the button, for boards that pick it with keys.
// `title` may be null or empty.
void draw(Adafruit_GFX& display, const char* title, Kind kind, bool selected = false);

// Only the button, in its usual place: for screens that lay out the rest of
// their header themselves (the bookcase, Inkade's library). Their title
// starts at titleX().
void drawButton(Adafruit_GFX& display, Kind kind, bool selected = false);
constexpr int titleX() { return Ui::s(10) + Ui::s(112) + Ui::s(16); }

// A tap on the button: generous, so the whole corner counts.
inline bool hit(int x, int y) {
    const Rect b = button();
    return y >= 0 && y < height() && x >= 0 && x < b.x + b.w + Ui::s(24);
}

// The button's label, for logs and tests.
inline const char* label(Kind kind) { return kind == HOME ? "Home" : "Back"; }
}
