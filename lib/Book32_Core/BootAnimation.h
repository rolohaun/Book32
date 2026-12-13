#pragma once
#include <stdint.h>

// The Metalio's boot animation: an ink drop falls, splashes, and the open-book
// logo and wordmark appear out of it, then a slim bar follows startup. Frames are
// composed in 8-bit gray by the ESP32-S31's 2D accelerator (PPA: fills, alpha
// blending of anti-aliased masks, scaling, and the turn from the portrait picture
// to the panel's landscape layout), dithered, and shown as fast video scans while
// startup carries on. Other boards keep the plain boot screen.
namespace BootAnimation {
// Starts it on its own task. False if this board can't (no 2D accelerator, video
// scan or memory): show the plain boot screen instead.
bool start();
// Startup progress, 0..100, for the bar.
void setProgress(uint8_t percent);
// Lets the animation finish (it plays to the end, then fills the bar), waits for
// it, ends the video scan and frees its memory. The next screen draws normally.
void finish();
}
