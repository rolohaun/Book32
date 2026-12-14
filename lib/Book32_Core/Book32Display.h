#pragma once

#if defined(BOARD_SEEED_XIAO_ESP32S3)

#include <GxEPD2_BW.h>
#include "GxEPD2_750_T7_Fast.h"

// Book32's 7.5" GD7965 panel: GxEPD2 for everything, plus grayscale sleep
// covers pulsed in with the panel's per-pixel drive.
class Book32Display : public GxEPD2_BW<GxEPD2_750_T7_Fast, GxEPD2_750_T7_Fast::HEIGHT> {
public:
    using Base = GxEPD2_BW<GxEPD2_750_T7_Fast, GxEPD2_750_T7_Fast::HEIGHT>;
    explicit Book32Display(GxEPD2_750_T7_Fast driver) : Base(driver) {}

    // As on the Sticky and LILYGO, refresh() shows the drawn buffer (GxEPD2's
    // own refresh only re-shows controller memory).
    void refresh(bool partial = false) { Base::display(partial); }
    using Base::refresh;  // keep the (x, y, w, h) form

    // Grayscale sleep cover: `gray` is 8-bit (0 black .. 255 white), w x h at
    // rotated (x, y), and is overwritten. Call right after a full refresh that
    // left that area white; the image is pulsed in like on the Sticky.
    bool drawGrayCover(uint8_t* gray, int x, int y, int w, int h);
    // `pulses` holds each pixel's black pulse count (StickyGrayImage tones).
    bool drawGrayImage(const uint8_t* pulses, int x, int y, int w, int h);

    // A copy of what is drawn, in the panel's native layout (rows of 100 bytes,
    // 1 = white), kept only between beginCapture() and endCapture(): the frame
    // writePlanes() needs after grays are pulsed in (GxEPD2's buffer is private).
    void drawPixel(int16_t x, int16_t y, uint16_t color) override {
        Base::drawPixel(x, y, color);
        if (_capture) capturePixel(x, y, color);
    }
    void fillScreen(uint16_t color);
    bool beginCapture();
    uint8_t* endCapture();   // the frame (caller frees), or nullptr

private:
    void capturePixel(int16_t x, int16_t y, uint16_t color);
    uint8_t* _capture = nullptr;
};

#endif
