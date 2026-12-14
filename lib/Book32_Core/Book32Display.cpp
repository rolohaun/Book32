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
    constexpr int W = GxEPD2_750_T7_Fast::WIDTH, H = GxEPD2_750_T7_Fast::HEIGHT, PITCH = W / 8;
    constexpr size_t FRAME_BYTES = size_t(PITCH) * H;
    if (!pulses) return false;
    uint8_t maxPulses = 0;
    for (size_t i = 0, n = size_t(w) * h; i < n; ++i) maxPulses = std::max(maxPulses, pulses[i]);
    if (!maxPulses) return true;
    // As on the Sticky: each pass is a native plane (rows of 100 bytes,
    // 1 = white) against an all-white old plane, so every black pixel of the
    // pass gets one black pulse and the rest are held.
    uint8_t* plane = static_cast<uint8_t*>(heap_caps_malloc(FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    uint8_t* white = static_cast<uint8_t*>(heap_caps_malloc(FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    // Native byte offset and bit of each image pixel (GxEPD2_BW's rotation).
    uint32_t* where = static_cast<uint32_t*>(heap_caps_malloc(sizeof(uint32_t) * w * h, MALLOC_CAP_SPIRAM));
    if (!plane || !white || !where) { free(plane); free(white); free(where); return false; }
    memset(white, 0xFF, FRAME_BYTES);
    const uint8_t rotation = getRotation();
    for (int row = 0; row < h; ++row)
        for (int col = 0; col < w; ++col) {
            int nx = x + col, ny = y + row;
            if (rotation == 1) { const int t = nx; nx = W - 1 - ny; ny = t; }
            else if (rotation == 3) { const int t = nx; nx = ny; ny = H - 1 - t; }
            else if (rotation == 2) { nx = W - 1 - nx; ny = H - 1 - ny; }
            where[row * w + col] = (nx < 0 || nx >= W || ny < 0 || ny >= H)
                ? UINT32_MAX : (uint32_t(ny * PITCH + nx / 8) << 3) | (nx & 7);
        }

    const uint32_t started = millis();
    epd2.pulseBegin(StickyGrayImage::BOOK32_PULSE_FRAMES);
    for (uint8_t pass = 1; pass <= maxPulses; ++pass) {
        memset(plane, 0xFF, FRAME_BYTES);
        for (size_t i = 0, n = size_t(w) * h; i < n; ++i)
            if (pulses[i] >= pass && where[i] != UINT32_MAX) plane[where[i] >> 3] &= ~(0x80 >> (where[i] & 7));
        epd2.pulseScan(white, plane, 0, 0, W, H);
    }
    epd2.pulseEnd();
    epd2.setGrayHeld(true);
    free(plane);
    free(white);
    free(where);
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
