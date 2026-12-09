#include "ShelfArt.h"

namespace ShelfArt {

namespace {

const uint16_t INK = 0x0000;    // GxEPD_BLACK
const uint16_t PAPER = 0xFFFF;  // GxEPD_WHITE

int scaled(float unit, int value) {
    const int v = static_cast<int>(value * unit + 0.5f);
    return v < 1 ? 1 : v;
}

// 4x4 Bayer thresholds: a pixel is ink when its threshold is below the
// level's share of 16.
const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
const uint8_t LEVEL_INK[5] = {0, 4, 8, 12, 16};  // of 16

bool inkAt(int x, int y, int level) {
    return BAYER[y & 3][x & 3] < LEVEL_INK[level];
}

// Clears what lies outside a corner of radius r, so a square picture gets a
// rounded corner. (cx, cy) is the corner pixel; (sx, sy) point inwards.
void roundCorner(Adafruit_GFX& g, int cx, int cy, int sx, int sy, int r, uint16_t background) {
    for (int dy = 0; dy < r; ++dy) {
        for (int dx = 0; dx < r; ++dx) {
            const float fx = r - dx - 0.5f, fy = r - dy - 0.5f;
            if (fx * fx + fy * fy > r * r) g.drawPixel(cx + sx * dx, cy + sy * dy, background);
        }
    }
}

}  // namespace

void shade(Adafruit_GFX& g, int x, int y, int w, int h, int level) {
    if (level <= 0) return;
    if (level >= 4) {
        g.fillRect(x, y, w, h, INK);
        return;
    }
    for (int py = y; py < y + h; ++py)
        for (int px = x; px < x + w; ++px)
            if (inkAt(px, py, level)) g.drawPixel(px, py, INK);
}

int plankDepth(float unit) { return scaled(unit, 12); }
int plankFront(float unit) { return scaled(unit, 44); }
int standY(int frontY, float unit) { return frontY - plankDepth(unit) / 3; }
int bookExtra(float unit) { return scaled(unit, 9); }


void drawPlank(Adafruit_GFX& g, int x, int frontY, int w, float unit) {
    const int depth = plankDepth(unit), front = plankFront(unit), r = scaled(unit, 8);

    // The top, going back: a light shelf surface that narrows a little with
    // distance, its back edge a thin line against the wall.
    for (int row = 0; row < depth; ++row) {
        const int y = frontY - depth + row;
        const int inset = (depth - row) * 2 / 3 + r / 2;
        shade(g, x + inset, y, w - 2 * inset, 1, 1);
    }
    g.drawFastHLine(x + depth * 2 / 3 + r / 2, frontY - depth, w - 2 * (depth * 2 / 3 + r / 2), INK);
    // The sides of the top run down to the rounded front corners.
    g.drawLine(x + depth * 2 / 3 + r / 2, frontY - depth, x + r / 2, frontY, INK);
    g.drawLine(x + w - 1 - depth * 2 / 3 - r / 2, frontY - depth, x + w - 1 - r / 2, frontY, INK);

    // The front: dark and rounded, with a highlight along its top edge.
    g.fillRoundRect(x, frontY, w, front, r, INK);
    g.drawFastHLine(x + r, frontY + 2, w - 2 * r, PAPER);

    // A soft shadow on the wall under it.
    const int shadow = scaled(unit, 5);
    for (int row = 0; row < shadow; ++row) {
        shade(g, x + r + row, frontY + front + row, w - 2 * (r + row), 1, row < shadow / 2 ? 2 : 1);
    }
}

void drawBookBehind(Adafruit_GFX& g, int x, int y, int w, int h, float unit) {
    const int pages = scaled(unit, 5), r = scaled(unit, 7);
    // Shadow on the wall, a pixel clear of the back board.
    shade(g, x + w + pages + 1, y + r + 2, scaled(unit, 3), h - r - 2, 2);
    // The back board behind, a little higher (seen from above), and the
    // page block between the boards with a couple of page lines.
    g.fillRoundRect(x + w - r, y + 1, r + pages, h - 1, r, INK);
    g.fillRoundRect(x + w - r, y + 3, r + pages - 2, h - 5, r - 1, PAPER);
    for (int line = x + w + 1; line < x + w + pages - 2; line += 2)
        g.drawFastVLine(line, y + r, h - 2 * r, INK);
}

void drawBookFront(Adafruit_GFX& g, int x, int y, int w, int h, float unit) {
    const int r = scaled(unit, 7);
    // The fore-edge corners round off; the spine side stays square.
    roundCorner(g, x + w - 1, y, -1, 1, r, PAPER);
    roundCorner(g, x + w - 1, y + h - 1, -1, -1, r, PAPER);
    // The outline: a heavier spine edge on the left.
    g.drawFastVLine(x, y, h, INK);
    g.drawFastVLine(x + 1, y, h, INK);
    g.drawFastHLine(x, y, w - r, INK);
    g.drawFastHLine(x, y + h - 1, w - r, INK);
    g.drawFastVLine(x + w - 1, y + r, h - 2 * r, INK);
    g.drawCircleHelper(x + w - r, y + r - 1, r - 1, 2, INK);
    g.drawCircleHelper(x + w - r, y + h - r, r - 1, 4, INK);
    // The hinge: a groove just in from the spine, lit on one side.
    const int hinge = x + scaled(unit, 7);
    g.drawFastVLine(hinge, y + 1, h - 2, PAPER);
    g.drawFastVLine(hinge + 1, y + 1, h - 2, INK);
    g.drawFastVLine(hinge + 2, y + 1, h - 2, PAPER);
}

}  // namespace ShelfArt
