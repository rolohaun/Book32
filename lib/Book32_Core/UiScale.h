#pragma once
#include "Config.h"

// Coordinates of the system screens, drawn for 480 x 800, on this board's
// screen (Config.h BOOK32_UI_*). On boards without scaling these are identity.
namespace Ui {
constexpr int x(int v) { return v * BOOK32_UI_WIDTH / 480; }
constexpr int y(int v) { return v * BOOK32_UI_HEIGHT / 800; }
// Sizes that keep their shape: icons, and font sizes (FontMgr picks the GFX
// font for the scaled size).
constexpr int s(int v) { return v * BOOK32_UI_SCALE_PCT / 100; }
}
