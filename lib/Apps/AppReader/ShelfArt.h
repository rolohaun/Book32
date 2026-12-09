#pragma once
#include <Adafruit_GFX.h>

// The bookshelf's drawing: rounded planks seen a little from above, and
// books with a page block, a hinge by the spine and a soft shadow. Plain
// Adafruit_GFX, so every board draws the same shelf (and it can be tried
// out off the device). Sizes scale with `unit`, 1.0 on the Sticky's 480
// pixel wide screen.
namespace ShelfArt {

// Shades of gray as ordered dither, 0 (white) to 4 (black).
void shade(Adafruit_GFX& g, int x, int y, int w, int h, int level);

// The plank's depth and front height for a scale.
int plankDepth(float unit);
int plankFront(float unit);
// Where books stand: their bottom edge, on the plank's top a little behind
// the front edge at `frontY`.
int standY(int frontY, float unit);

// A plank whose front face starts at `frontY`: a shaded top going back,
// a dark rounded front (for white titles) and a soft shadow under it.
void drawPlank(Adafruit_GFX& g, int x, int frontY, int w, float unit);

// A book's 3D parts around a cover box. Call drawBookBehind() before the
// cover picture and drawBookFront() after it.
void drawBookBehind(Adafruit_GFX& g, int x, int y, int w, int h, float unit);
void drawBookFront(Adafruit_GFX& g, int x, int y, int w, int h, float unit);

// How far a book reaches past its cover box on the right (pages, shadow).
int bookExtra(float unit);

}  // namespace ShelfArt
