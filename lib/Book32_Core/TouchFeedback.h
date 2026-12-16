#pragma once
#include "Config.h"

// Visual feedback for touches: a button that is tapped turns black for a
// moment (a quick partial refresh) before the app acts on the tap, so a press
// is seen to have landed even where the action takes a while or changes little.
//
// Buttons announce themselves as they are drawn: add() the outline of
// anything that can be tapped (the shared helpers do: AppHeader's button, the
// settings cards, the list rows). The list empties by itself when the screen
// is cleared (the displays' fillScreen), so it always matches what is shown.
// InputMgr calls press() for each tap before handing it to the app, and
// makes the touch sound (and buzz) first, at the moment of the tap.
namespace TouchFeedback {
#if BOOK32_HAS_TOUCH
// Forget every button (a new screen is being drawn).
void clear();
// A button now on the screen, in the display's rotated coordinates; radius
// rounds the corners of what is inverted.
void add(int x, int y, int w, int h, int radius = 0);
// Whether a button is at x, y (as press() finds it).
bool buttonAt(int x, int y);
// A tap at x, y: inverts the button there, shows it, and puts the drawing
// back (the next refresh shows it as it was). False when no button is there
// or the panel cannot do a quick refresh now (a game, a grayscale page).
bool press(int x, int y);
// Test hook: inverts the button at x, y in the drawing and leaves it so,
// without showing it. False when no button is there.
bool mark(int x, int y);
// From the main loop: if nothing redrew the screen since press(), show the
// button as it was.
void tick();
#else
inline void clear() {}
inline void add(int, int, int, int, int = 0) {}
inline bool buttonAt(int, int) { return false; }
inline bool press(int, int) { return false; }
inline bool mark(int, int) { return false; }
inline void tick() {}
#endif
}  // namespace TouchFeedback
