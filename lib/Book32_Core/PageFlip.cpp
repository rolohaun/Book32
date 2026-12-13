#include "PageFlip.h"
#include "Config.h"

#include <soc/soc_caps.h>
#if BOOK32_HAS_PAGE_FLIP && defined(SOC_PPA_SUPPORTED) && SOC_PPA_SUPPORTED
#define PAGE_FLIP_ON 1
#else
#define PAGE_FLIP_ON 0
#endif

#if !PAGE_FLIP_ON

namespace PageFlip {
bool begin() { return false; }
bool play(int) { return false; }
void cancel() {}
}

#else

#include <Arduino.h>
#include <math.h>
#include <atomic>
#include <driver/ppa.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include "DisplayMgr.h"
#include "LilygoLayout.h"

namespace PageFlip {
namespace {

// Canvas: the panel's landscape layout. Each canvas row is one column of the portrait
// page, so the page narrowing towards its spine (the left edge) is a squeeze of rows.
constexpr int CW = LilygoLayout::CANVAS_W, CH = LilygoLayout::CANVAS_H;  // 1184 x 652
constexpr int PITCH = LilygoLayout::PITCH;
constexpr int W = CH;  // the portrait page's width = canvas rows

constexpr float DURATION_MS = 360;
constexpr int PULSES = 4;        // a pixel catches up in 4 scans (games use 6, for contrast)
constexpr int SETTLE_SCANS = PULSES;  // then every pixel has settled
constexpr int SHADOW = 64;       // the free edge and its cast shadow (portrait pixels)
constexpr int EDGE = 3;          // the edge's solid line
constexpr int BUFFERS = 3;  // one scanning, one kept for the settling scans, one composing

struct Rows {
    int y0 = 0, y1 = 0;  // canvas rows [y0, y1)
    bool empty() const { return y1 <= y0; }
};

Rows unite(const Rows& a, const Rows& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return {min(a.y0, b.y0), max(a.y1, b.y1)};
}

uint8_t* shownPage = nullptr;  // the page on the panel at begin() (canvas, 1 bit)
uint8_t *oldGray = nullptr, *newGray = nullptr, *frame = nullptr, *shadow = nullptr;
uint8_t* packed[BUFFERS] = {};
size_t pictureSize = 0, shadowSize = 0;
ppa_client_handle_t ppaBlend = nullptr, ppaSrm = nullptr;
bool landscapeRight = true;  // display rotation 3; else 1
QueueHandle_t ready = nullptr, free_ = nullptr;
std::atomic<bool> scanOk{true}, scannerDone{false};

uint8_t* allocPicture(size_t bytes, size_t* rounded = nullptr) {
    bytes = (bytes + 127) & ~size_t(127);  // the accelerator's buffers: whole cache lines
    if (rounded) *rounded = bytes;
    return static_cast<uint8_t*>(heap_caps_aligned_alloc(128, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}

void freeWork() {
    for (uint8_t** p : {&oldGray, &newGray, &frame, &shadow}) {
        free(*p);
        *p = nullptr;
    }
    for (auto& p : packed) {
        free(p);
        p = nullptr;
    }
    for (ppa_client_handle_t* c : {&ppaBlend, &ppaSrm}) {
        if (*c) ppa_unregister_client(*c);
        *c = nullptr;
    }
    for (QueueHandle_t* q : {&ready, &free_}) {
        if (*q) vQueueDelete(*q);
        *q = nullptr;
    }
}

// Canvas rows of portrait columns [x0, x1).
Rows rowsOf(int x0, int x1) {
    x0 = max(0, x0);
    x1 = min(W, x1);
    if (x1 <= x0) return {};
    return landscapeRight ? Rows{W - x1, W - x0} : Rows{x0, x1};
}

// A 1-bit canvas as gray: 0 or 255 a pixel.
void expand(const uint8_t* bits, uint8_t* gray) {
    static uint64_t lut[256];
    static bool lutReady = false;
    if (!lutReady) {
        for (int b = 0; b < 256; b++) {
            uint64_t v = 0;
            for (int i = 0; i < 8; i++)
                if (b & (0x80 >> i)) v |= uint64_t(0xFF) << (8 * i);  // little-endian: byte i = pixel i
            lut[b] = v;
        }
        lutReady = true;
    }
    uint64_t* out = reinterpret_cast<uint64_t*>(gray);
    for (size_t i = 0; i < size_t(PITCH) * CH; i++) out[i] = lut[bits[i]];
}

// The turning page's free edge: a solid line, then the shadow it casts, darkest at the
// edge (a mask along the portrait x axis, by distance from the edge).
void buildMasks() {
    for (int d = 0; d < SHADOW; d++) {
        const float u = d < EDGE ? 1 : 0.85f * (1 - float(d - EDGE) / (SHADOW - EDGE));
        const int row = landscapeRight ? SHADOW - 1 - d : d;  // rows run against x on rotation 3
        memset(shadow + size_t(row) * CW, int(255 * u * u), CW);
    }
}

// ---- The accelerator ---------------------------------------------------------------------------

// Rows [in.y0, in.y1) of a CW-wide gray picture, scaled by `scale` along the rows, to
// row `outY` of another; returns the rows written.
int squeeze(const uint8_t* in, Rows src, uint8_t* out, int outY, float scale) {
    ppa_srm_oper_config_t c = {};
    c.in.buffer = in;
    c.in.pic_w = CW;
    c.in.pic_h = CH;
    c.in.block_w = CW;
    c.in.block_h = src.y1 - src.y0;
    c.in.block_offset_y = src.y0;
    c.in.srm_cm = PPA_SRM_COLOR_MODE_GRAY8;
    c.out.buffer = out;
    c.out.buffer_size = pictureSize;
    c.out.pic_w = CW;
    c.out.pic_h = CH;
    c.out.block_offset_y = outY;
    c.out.srm_cm = PPA_SRM_COLOR_MODE_GRAY8;
    c.rotation_angle = PPA_SRM_ROTATION_ANGLE_0;
    c.scale_x = 1;
    c.scale_y = scale;
    c.mode = PPA_TRANS_MODE_BLOCKING;
    if (ppa_do_scale_rotate_mirror(ppaSrm, &c) != ESP_OK) return 0;
    return int((src.y1 - src.y0) * scale);
}

void copyRows(const uint8_t* in, Rows r) {
    if (!r.empty()) squeeze(in, r, frame, r.y0, 1);
}

// Black ink through an A8 mask (rows maskY.. of it) onto frame rows `to`, at `alpha`.
void darken(const uint8_t* mask, int maskH, int maskY, Rows to, float alpha) {
    if (to.empty() || alpha <= 0.004f) return;
    ppa_blend_oper_config_t c = {};
    c.in_bg.buffer = frame;
    c.in_bg.pic_w = CW;
    c.in_bg.pic_h = CH;
    c.in_bg.block_w = CW;
    c.in_bg.block_h = to.y1 - to.y0;
    c.in_bg.block_offset_y = to.y0;
    c.in_bg.blend_cm = PPA_BLEND_COLOR_MODE_GRAY8;
    c.in_fg.buffer = mask;
    c.in_fg.pic_w = CW;
    c.in_fg.pic_h = maskH;
    c.in_fg.block_w = CW;
    c.in_fg.block_h = to.y1 - to.y0;
    c.in_fg.block_offset_y = maskY;
    c.in_fg.blend_cm = PPA_BLEND_COLOR_MODE_A8;
    c.out.buffer = frame;
    c.out.buffer_size = pictureSize;
    c.out.pic_w = CW;
    c.out.pic_h = CH;
    c.out.block_offset_y = to.y0;
    c.out.blend_cm = PPA_BLEND_COLOR_MODE_GRAY8;
    c.bg_alpha_update_mode = PPA_ALPHA_NO_CHANGE;
    if (alpha >= 0.996f) {
        c.fg_alpha_update_mode = PPA_ALPHA_NO_CHANGE;
    } else {
        c.fg_alpha_update_mode = PPA_ALPHA_SCALE;
        c.fg_alpha_scale_ratio = alpha;
    }
    c.fg_fix_rgb_val = {0, 0, 0};
    c.mode = PPA_TRANS_MODE_BLOCKING;
    ppa_do_blend(ppaBlend, &c);
}

// ---- Frames ------------------------------------------------------------------------------------

float easeInOut(float u) { return u < 0.5f ? 4 * u * u * u : 1 - powf(-2 * u + 2, 3) / 2; }

// One frame: `bg` flat, and `turning` narrowed to `width` (0..1) of the page at the
// spine. Returns the rows drawn besides the plain background.
Rows compose(const uint8_t* bg, const uint8_t* turning, float width, float shadowAlpha,
             const Rows& last) {
    copyRows(bg, last);  // back to the background where the last frame drew
    // The accelerator scales in 1/16 steps: scale up to the next step and leave out the
    // page's outer edge (its margin), so the page is exactly `width` wide.
    int wo = int(W * width + 0.5f);
    if (wo <= 1) return {};
    const float step = fminf(1, ceilf(width * 16 - 0.001f) / 16);
    const int src = min(W, int(wo / step + 0.5f));
    const Rows srcRows = rowsOf(0, src);
    const int outY = landscapeRight ? W - int(src * step) : 0;
    wo = squeeze(turning, srcRows, frame, outY, step);
    if (wo <= 0) return {};
    const Rows page = rowsOf(0, wo);
    // The free edge, and the shadow it casts on the page beneath.
    Rows cast = rowsOf(wo, wo + SHADOW);
    if (!cast.empty()) {
        const int maskY = landscapeRight ? SHADOW - (cast.y1 - cast.y0) : 0;
        darken(shadow, SHADOW, maskY, cast, shadowAlpha);
    }
    return unite(page, cast);
}

// Ordered 8x8 dither of frame rows to 1 bit.
void dither(const Rows& r, uint8_t* out) {
    static const uint8_t BAYER[8][8] = {
        {0, 32, 8, 40, 2, 34, 10, 42},   {48, 16, 56, 24, 50, 18, 58, 26},
        {12, 44, 4, 36, 14, 46, 6, 38},  {60, 28, 52, 20, 62, 30, 54, 22},
        {3, 35, 11, 43, 1, 33, 9, 41},   {51, 19, 59, 27, 49, 17, 57, 25},
        {15, 47, 7, 39, 13, 45, 5, 37},  {63, 31, 55, 23, 61, 29, 53, 21}};
    for (int y = r.y0; y < r.y1; y++) {
        uint8_t th[8];
        for (int i = 0; i < 8; i++) th[i] = BAYER[y & 7][i] * 4 + 2;
        const uint8_t* src = frame + size_t(y) * CW;
        uint8_t* dst = out + size_t(y) * PITCH;
        for (int bx = 0; bx < PITCH; bx++, src += 8) {
            const uint64_t eight = *reinterpret_cast<const uint64_t*>(src);
            if (eight == ~uint64_t(0)) { dst[bx] = 0xFF; continue; }
            if (eight == 0) { dst[bx] = 0; continue; }
            uint8_t b = 0;
            for (int i = 0; i < 8; i++) b = uint8_t((b << 1) | (src[i] > th[i]));
            dst[bx] = b;
        }
    }
}

// Core 0: scans composed frames; -1 ends, after settling scans of the last one.
void scanTask(void*) {
    auto& display = DisplayMgr::getInstance().getDisplay();
    int8_t index, last = -1;
    bool ok = true;
    while (xQueueReceive(ready, &index, portMAX_DELAY) == pdTRUE && index >= 0) {
        if (ok) ok = display.refreshStream(packed[index], false);
        if (last >= 0) xQueueSend(free_, &last, 0);
        last = index;  // kept for the settling scans
    }
    for (int i = 0; ok && last >= 0 && i < SETTLE_SCANS; i++) ok = display.refreshStream(packed[last], false);
    scanOk.store(ok);
    scannerDone.store(true);
    vTaskDelete(nullptr);
}

}  // namespace

bool begin() {
    auto& display = DisplayMgr::getInstance().getDisplay();
    if (!display.canStreamFromShown() || !display.getBuffer()) return false;
    if (!shownPage) shownPage = static_cast<uint8_t*>(heap_caps_malloc(size_t(PITCH) * CH, MALLOC_CAP_SPIRAM));
    if (!shownPage) return false;
    memcpy(shownPage, display.getBuffer(), size_t(PITCH) * CH);
    return true;
}

void cancel() {
    free(shownPage);
    shownPage = nullptr;
}

bool play(int direction) {
    auto& display = DisplayMgr::getInstance().getDisplay();
    if (!shownPage || direction == 0 || !display.canStreamFromShown()) {
        cancel();
        return false;
    }
    const uint32_t t0 = millis();
    landscapeRight = display.getRotation() != 1;
    oldGray = allocPicture(size_t(CW) * CH, &pictureSize);
    newGray = allocPicture(size_t(CW) * CH);
    frame = allocPicture(size_t(CW) * CH);
    shadow = allocPicture(size_t(CW) * SHADOW, &shadowSize);
    for (auto& p : packed) p = static_cast<uint8_t*>(heap_caps_malloc(size_t(PITCH) * CH, MALLOC_CAP_SPIRAM));
    ready = xQueueCreate(BUFFERS + 1, sizeof(int8_t));
    free_ = xQueueCreate(BUFFERS, sizeof(int8_t));
    ppa_client_config_t cfg = {};
    cfg.oper_type = PPA_OPERATION_BLEND;
    bool ok = oldGray && newGray && frame && shadow && ready && free_;
    for (auto* p : packed) ok = ok && p;
    ok = ok &&
              ppa_register_client(&cfg, &ppaBlend) == ESP_OK;
    cfg.oper_type = PPA_OPERATION_SRM;
    ok = ok && ppa_register_client(&cfg, &ppaSrm) == ESP_OK;
    if (!ok) {
        Serial.println("PageFlip: not enough memory; plain turn");
        freeWork();
        cancel();
        return false;
    }
    const uint8_t* newPage = display.getBuffer();
    expand(shownPage, oldGray);
    expand(newPage, newGray);
    buildMasks();
    // Forward: the shown page turns away over the next. Back: the previous page turns
    // in over the shown one.
    const bool forward = direction > 0;
    const uint8_t* bg = forward ? newGray : oldGray;
    const uint8_t* turning = forward ? oldGray : newGray;
    // The frame and both output buffers start as the background as it stands; rows a
    // frame doesn't touch keep it.
    memcpy(frame, bg, size_t(CW) * CH);
    for (auto& p : packed) memcpy(p, forward ? newPage : shownPage, size_t(PITCH) * CH);
    const uint32_t prepared = millis();

    display.setGameMode(true);
    display.setStreamPulses(PULSES);
    if (!display.beginStreamOnShown()) {
        display.setGameMode(false, false);
        freeWork();
        cancel();
        return false;
    }
    scanOk.store(true);
    scannerDone.store(false);
    TaskHandle_t scanner = nullptr;
    if (xTaskCreatePinnedToCore(scanTask, "PageFlipScan", 6144, nullptr, 2, &scanner, 0) != pdPASS) {
        display.setGameMode(false, false);
        freeWork();
        cancel();
        return false;
    }
    for (int8_t i = 0; i < BUFFERS; i++) xQueueSend(free_, &i, 0);

    Rows last, previous[BUFFERS];
    uint32_t frames = 0, composeUs = 0, ditherUs = 0;
    const uint32_t started = millis();
    for (bool final = false; !final;) {
        int8_t index;
        if (xQueueReceive(free_, &index, pdMS_TO_TICKS(1000)) != pdTRUE) break;  // the scan stopped
        const float p = fminf(1, (millis() - started) / DURATION_MS);
        final = p >= 1;
        const uint32_t c0 = micros();
        Rows drawn;
        if (!final) {
            const float e = easeInOut(p), angle = e * float(M_PI) / 2;
            const float width = forward ? cosf(angle) : sinf(angle);
            const float lift = sinf(float(M_PI) * p);  // the shadow is deepest mid-turn
            drawn = compose(bg, turning, width, fminf(1, 0.4f + lift), last);
        } else {
            // The finished page, exactly.
            copyRows(newGray, unite(last, Rows{0, CH}));
            drawn = {0, CH};
        }
        const uint32_t c1 = micros();
        dither(unite(drawn, previous[index]), packed[index]);
        ditherUs += micros() - c1;
        previous[index] = drawn;
        last = drawn;
        composeUs += micros() - c0;
        frames++;
        xQueueSend(ready, &index, portMAX_DELAY);
    }
    const int8_t stop = -1;
    xQueueSend(ready, &stop, portMAX_DELAY);
    while (!scannerDone.load()) delay(2);
    const bool shown = scanOk.load();
    display.setGameMode(false, false);
    if (shown) display.adoptCanvasAsShown();
    Serial.printf("PageFlip: %s, %lu frames in %lums (+%lums settling), compose %.1f (dither %.1f) ms a frame, prepare %lums%s\n",
                  forward ? "forward" : "back", (unsigned long)frames, (unsigned long)DURATION_MS,
                  (unsigned long)(millis() - started - DURATION_MS), composeUs / 1000.0f / max<uint32_t>(frames, 1), ditherUs / 1000.0f / max<uint32_t>(frames, 1),
                  (unsigned long)(prepared - t0), shown ? "" : " (display error)");
    freeWork();
    cancel();
    return shown;
}

}  // namespace PageFlip

#endif
