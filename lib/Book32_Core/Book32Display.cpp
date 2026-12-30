#include "Book32Display.h"
#if defined(BOARD_SEEED_XIAO_ESP32S3)
#include <algorithm>
#include <cstring>
#include <esp_heap_caps.h>
#include "StickyGrayImage.h"

bool Book32Display::drawGrayCover(uint8_t* gray, int x, int y, int w, int h) {
    int16_t* errors = static_cast<int16_t*>(ps_malloc(sizeof(int16_t) * 2 * (w + 2)));
    if (!errors) return false;
    StickyGrayImage::quantize(gray, w, h, errors, StickyGrayImage::BOOK32_TONES, StickyGrayImage::BOOK32_TONE_COUNT);
    free(errors);
    return drawGrayImage(gray, x, y, w, h);
}

bool Book32Display::drawGrayImage(const uint8_t* pulses, int x, int y, int w, int h) {
    constexpr int W = GxEPD2_750_T7_Fast::WIDTH, H = GxEPD2_750_T7_Fast::HEIGHT;
    if (!pulses || w <= 0 || h <= 0) return false;
    uint8_t maxPulses = 0;
    for (size_t i = 0, n = size_t(w) * h; i < n; ++i) maxPulses = std::max(maxPulses, pulses[i]);
    if (!maxPulses) return true;

    // The image's place on the native panel (GxEPD2_BW's rotation), widened to
    // whole bytes: only this window is built and sent for each pass.
    const uint8_t rotation = getRotation();
    auto toNative = [&](int px, int py, int& nx, int& ny) {
        nx = px; ny = py;
        if (rotation == 1) { nx = W - 1 - py; ny = px; }
        else if (rotation == 3) { nx = py; ny = H - 1 - px; }
        else if (rotation == 2) { nx = W - 1 - px; ny = H - 1 - py; }
    };
    int ax, ay, bx, by;
    toNative(x, y, ax, ay);
    toNative(x + w - 1, y + h - 1, bx, by);
    const int x0 = std::max(0, std::min(ax, bx)) & ~7, x1 = std::min(W, (std::max(ax, bx) + 8) & ~7);
    const int y0 = std::max(0, std::min(ay, by)), y1 = std::min(H, std::max(ay, by) + 1);
    if (x0 >= x1 || y0 >= y1) return true;
    const int nw = x1 - x0, nh = y1 - y0;
    const size_t planeBytes = size_t(nw / 8) * nh;

    // Pulse counts in the panel's order, so that each pass reads straight through.
    uint8_t* native = static_cast<uint8_t*>(heap_caps_calloc(size_t(nw) * nh, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    uint8_t* plane = static_cast<uint8_t*>(heap_caps_malloc(planeBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    uint8_t* white = static_cast<uint8_t*>(heap_caps_malloc(planeBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!native || !plane || !white) { free(native); free(plane); free(white); return false; }
    memset(white, 0xFF, planeBytes);
    for (int row = 0; row < h; ++row)
        for (int col = 0; col < w; ++col) {
            int nx, ny;
            toNative(x + col, y + row, nx, ny);
            if (nx >= x0 && nx < x1 && ny >= y0 && ny < y1) native[size_t(ny - y0) * nw + (nx - x0)] = pulses[row * w + col];
        }

    // As on the Sticky: each pass is a native plane (1 = white) against an
    // all-white old plane, so every black pixel of the pass gets one black
    // pulse and the rest are held.
    auto buildPass = [&](uint8_t pass) {
        const uint8_t* in = native;
        for (size_t i = 0; i < planeBytes; ++i, in += 8) {
            uint8_t bits = 0;
            for (int b = 0; b < 8; ++b) bits = uint8_t(bits << 1) | (in[b] < pass);
            plane[i] = bits;
        }
    };

    const uint32_t started = millis();
    epd2.pulseBegin(StickyGrayImage::BOOK32_PULSE_FRAMES);
    epd2.pulseClear();
    buildPass(1);
    for (uint8_t pass = 1; pass <= maxPulses; ++pass) {
        epd2.pulseStart(white, plane, x0, y0, nw, nh);
        if (pass < maxPulses) buildPass(pass + 1);  // while the panel works
        epd2.pulseWait();
    }
    epd2.pulseEnd();
    epd2.setGrayHeld(true);
    free(native);
    free(plane);
    free(white);
    Serial.printf("Book32Display: grayscale image %dx%d, %u passes in %lu ms\n", w, h, maxPulses,
                  millis() - started);
    return true;
}

namespace {
constexpr size_t CAPTURE_BYTES = size_t(GxEPD2_750_T7_Fast::WIDTH / 8) * GxEPD2_750_T7_Fast::HEIGHT;
}

bool Book32Display::beginCapture() {
    if (!_capture) _capture = static_cast<uint8_t*>(heap_caps_malloc(CAPTURE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (_capture) memset(_capture, 0xFF, CAPTURE_BYTES);
    return _capture != nullptr;
}

uint8_t* Book32Display::endCapture() {
    uint8_t* frame = _capture;
    _capture = nullptr;
    return frame;
}

void Book32Display::fillScreen(uint16_t color) {
    Base::fillScreen(color);
    if (_capture) memset(_capture, color ? 0xFF : 0x00, CAPTURE_BYTES);
}

void Book32Display::capturePixel(int16_t x, int16_t y, uint16_t color) {
    // GxEPD2_BW::drawPixel's rotation (no mirroring is used).
    constexpr int W = GxEPD2_750_T7_Fast::WIDTH, H = GxEPD2_750_T7_Fast::HEIGHT;
    if (x < 0 || x >= width() || y < 0 || y >= height()) return;
    switch (getRotation()) {
        case 1: std::swap(x, y); x = W - x - 1; break;
        case 2: x = W - x - 1; y = H - y - 1; break;
        case 3: std::swap(x, y); y = H - y - 1; break;
    }
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    uint8_t& b = _capture[size_t(y) * (W / 8) + x / 8];
    const uint8_t bit = 0x80 >> (x & 7);
    if (color) b |= bit;
    else b &= ~bit;
}
#endif
