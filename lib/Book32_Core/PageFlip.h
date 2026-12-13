#pragma once
#include <stdint.h>

// The "Flip" page turn (Metalio): the page swings about the spine. Turning forward,
// the shown page narrows towards the spine, its free edge a dark line casting a soft
// shadow on the next page beneath; turning back, the previous page swings in over the
// shown one. Frames are composed in 8-bit gray by the ESP32-S31's 2D accelerator
// (copies, the squeeze and the shadow blend), dithered, and shown as video scans (4
// pulses) while the next frame is composed on the other core. Partial-refresh turns
// only: about 0.36 s of motion and 0.25 s of settling, against ~0.33 s for Standard.
namespace PageFlip {
// Before the next page is drawn: keeps the page on the panel. False if a flip can't
// run now (the panel shows a grayscale page, no video scan, no memory): turn as usual.
bool begin();
// The next page is drawn on the canvas (not refreshed): plays the turn
// (direction > 0 forward, < 0 back) and leaves the panel showing that page. False if
// it couldn't: refresh as usual.
bool play(int direction);
// Drops what begin() kept, without playing.
void cancel();
}
