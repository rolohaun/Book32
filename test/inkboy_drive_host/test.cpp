// Host test for the Sticky's port of the InkBoy display drive.
// Build: c++ -std=c++17 -DBOARD_SEEED_STICKY -I lib/Book32_Core test/inkboy_drive_host/test.cpp
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include "InkBoyDrive.h"
#include "GameViewport.h"

using namespace InkBoyDrive;

static int popcount(const std::vector<uint8_t>& v) {
    int n = 0;
    for (uint8_t b : v) n += __builtin_popcount(b);
    return n;
}

int main() {
    // --- Dithered counters: a pixel turning black is driven for exactly its
    // budget of scans, then a HOLD ending (all-zero masks) follows.
    {
        static DriveCounters c;
        std::vector<uint8_t> frame(PLANE_BYTES, 0xFF), black(PLANE_BYTES), white(PLANE_BYTES);
        c.seed(frame.data());
        frame[0] = 0x7F;  // first panel pixel black
        int scans = 0;
        while (c.prepare(frame.data(), 8, 8, black.data(), white.data())) {
            assert(black[0] == 0x80 && !white[0] && popcount(black) == 1);
            c.complete(black.data(), white.data());
            ++scans;
            assert(scans <= 8);
        }
        assert(scans == 8 && popcount(black) == 0 && c.pendingPixels == 0);
        // Reversal mid-drive restarts only that pixel's budget, now white.
        frame[0] = 0xFF;
        c.prepare(frame.data(), 8, 3, black.data(), white.data());
        assert(white[0] == 0x80 && !black[0]);
        c.complete(black.data(), white.data());
        int more = 1;
        while (c.prepare(frame.data(), 8, 3, black.data(), white.data())) { c.complete(black.data(), white.data()); ++more; }
        assert(more == 3);
        // Undelivered masks are not consumed.
        frame[1] = 0x00;
        assert(c.prepare(frame.data(), 2, 2, black.data(), white.data()) == 8);
        assert(c.prepare(frame.data(), 2, 2, black.data(), white.data()) == 8);  // nothing completed
    }

    // --- Grayscale planner (InkBoy defaults).
    static std::vector<uint16_t> pixels(PIXELS);
    static std::vector<GrayHistory> history(PIXELS);
    static GrayPlan p;
    std::vector<uint8_t> game(SOURCE_BYTES, 0), black(MASK_BYTES), white(MASK_BYTES), fb(MASK_BYTES), fw(MASK_BYTES);
    p.pixel = pixels.data();
    p.history = history.data();
    p.seed(3);  // white
    p.target(game.data());
    assert(p.pending == 0 && p.masks(black.data(), white.data()) == 0);

    // Single scans: W > K takes dose[W][K] = 7 scans of black drive.
    game[0] = 0xC0;  // first source pixel black (Peanut shade 3)
    p.target(game.data());
    int scans = 0;
    while (p.pending) {
        assert(p.masks(black.data(), white.data()) == 1 && black[0] == 0x80 && !white[0]);
        p.complete(black.data(), white.data());
        ++scans;
        p.target(game.data());
    }
    assert(scans == GRAY_CONFIG_DEFAULT.dose[3][0]);
    assert(GrayPlan::levelOf(pixels[0]) == 0 && GrayPlan::targetOf(pixels[0]) == 0);

    // Pair mode: K > W (HOLD off by default) also drives in the follow-up scan.
    game[0] = 0x00;
    p.target(game.data());
    unsigned pairs = 0;
    while (p.pending) {
        p.masks(black.data(), white.data(), fb.data(), fw.data(), GRAY_HOLDS_DEFAULT);
        assert(white[0] == 0x80);
        p.complete(black.data(), white.data(), fb.data(), fw.data());
        ++pairs;
        p.target(game.data());
    }
    assert(pairs == (GRAY_CONFIG_DEFAULT.dose[0][3] + 1) / 2);
    // W > L has HOLD on by default: no follow-up drive.
    game[0] = 0x40;  // Peanut shade 1 = InkBoy L
    p.target(game.data());
    p.masks(black.data(), white.data(), fb.data(), fw.data(), GRAY_HOLDS_DEFAULT);
    assert(black[0] == 0x80 && !fb[0] && (GRAY_HOLDS_DEFAULT & (1u << (3 * 4 + 2))));

    // Plan order matches GameViewport: from white, a black/white picture's
    // first black masks are GameViewport::pack of that picture.
    std::vector<uint8_t> shades(PIXELS), source(SOURCE_BYTES), packed(GameViewport::PACKED_BYTES);
    std::vector<uint8_t> newPlane(PLANE_BYTES), oldPlane(PLANE_BYTES);
    srand(5);
    // Landscape (0, 2) too: plan rows are source rows there.
    for (uint8_t rotation : {uint8_t(1), uint8_t(3), uint8_t(0), uint8_t(2)}) {
        for (auto& v : shades) v = rand() & 1 ? 3 : 0;
        packSource(source.data(), shades.data(), rotation);
        p.seed(3);
        p.target(source.data());
        p.masks(black.data(), white.data());
        masksToPlanes(black.data(), white.data(), newPlane.data(), oldPlane.data(), landscape(rotation));
        GameViewport::pack(packed.data(), shades.data(), rotation);
        assert(memcmp(packed.data(), newPlane.data(), PLANE_BYTES) == 0);
        for (uint8_t o : oldPlane) assert(o == 0xFF);  // no white drive
    }

    // Bayer: white has no black dots, black is solid, grays 5/16 and 11/16.
    for (uint8_t shade = 0; shade < 4; ++shade) {
        memset(shades.data(), shade, PIXELS);
        packDithered(packed.data(), shades.data(), 3);
        int blackDots = 0;
        for (uint8_t b : packed) blackDots += 8 - __builtin_popcount(b);
        assert(blackDots == PLANE_BYTES * 8 * BAYER_LEVEL[shade] / 16);
    }
    // Landscape dithering: black and white pixels land where GameViewport's
    // landscape pack puts them, and the Bayer pattern follows the window
    // (row 0 of rotation 0 is window row 0; rotation 2 is turned half round).
    for (uint8_t rotation : {uint8_t(0), uint8_t(2)}) {
        for (auto& v : shades) v = rand() & 1 ? 3 : 0;
        std::vector<uint8_t> reference(PLANE_BYTES);
        packDithered(packed.data(), shades.data(), rotation);
        GameViewport::pack(reference.data(), shades.data(), rotation);
        assert(memcmp(packed.data(), reference.data(), PLANE_BYTES) == 0);
        memset(shades.data(), 1, PIXELS);
        packDithered(packed.data(), shades.data(), rotation);
        for (int row = 0; row < LANDSCAPE_ROWS; ++row)
            for (int c = 0; c < WIN_W; ++c) {
                const int wy = rotation == 0 ? row : WIN_H - 1 - row, wx = rotation == 0 ? c : WIN_W - 1 - c;
                const bool white = packed[row * LANDSCAPE_ROW_BYTES + c / 8] & (0x80 >> (c % 8));
                assert(white == !(BAYER[wy & 3][wx & 3] < BAYER_LEVEL[1]));
            }
    }

    // Image clock keeps its phase and skips missed slots.
    assert(nextImage(0, 1000) == 1000 + IMAGE_PERIOD_US);
    assert(nextImage(50000, 40000) == 50000);
    assert(nextImage(50000, 50000 + 2 * IMAGE_PERIOD_US + 5) == 50000 + 3 * IMAGE_PERIOD_US);
    assert(wakeTime(0, 10, 100, true, 50) == 10);    // completion fits before the image
    assert(wakeTime(0, 10, 100, true, 95) == 100);   // it does not: wait for the image
    assert(wakeTime(0, 10, 100, false, 50) == 100);

    // Game VCOM: automatic is the panel's own, but no more negative than -2.5 V.
    assert(gameVcomCode(0x64, 0) == 0x64 && gameVcomCode(0x8C, 0) == 0x64 && gameVcomCode(0x68, 0) == 0x64);
    assert(gameVcomCode(0x60, 0) == 0x60 && gameVcomCode(0x30, 0) == 0x30);
    // The user's 0.1 V steps count from there: at most 1 V, within the chip's range.
    assert(gameVcomCode(0x64, -10) == 0x8C && gameVcomCode(0x8C, -10) == 0x8C && gameVcomCode(0x8C, 1) == 0x60);
    assert(gameVcomCode(0x64, -50) == 0x8C && gameVcomCode(0x64, 50) == 0x3C && gameVcomCode(0x10, 10) == 0x08);
    // A bad reading is never written.
    for (int steps : {-10, 0, 10}) assert(gameVcomCode(0x00, steps) == 0x00 && gameVcomCode(0xFF, steps) == 0xFF);
    assert(vcomVolts(0x64) == -2.5f && vcomVolts(0x8C) == -3.5f);

    Settings s = DEFAULT_SETTINGS;
    sanitize(s);
    assert(s.mode == MODE_GRAYSCALE && s.blackPulses == 8 && s.holds == 0xc667 && s.immediate);

    puts("InkBoy drive PASS: dithered counters, gray doses, pair/hold, plan order, Bayer, image clock, game VCOM");
    return 0;
}
