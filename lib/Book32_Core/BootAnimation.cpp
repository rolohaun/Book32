#include "BootAnimation.h"
#include "Config.h"

#include <soc/soc_caps.h>
#if defined(BOARD_METALIO_EINK4_PLUS) && INKADE_VIDEO_SCAN && defined(SOC_PPA_SUPPORTED) && SOC_PPA_SUPPORTED
#define BOOT_ANIMATION_ON 1
#else
#define BOOT_ANIMATION_ON 0
#endif

#if !BOOT_ANIMATION_ON

namespace BootAnimation {
bool start() { return false; }
void setProgress(uint8_t) {}
void finish() {}
}

#else

#include <Arduino.h>
#include <math.h>
#include <atomic>
#include <driver/ppa.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include "DisplayMgr.h"
#include "LilygoLayout.h"
#include "BootWordmark.h"
// The reader's Open Sans bitmap fonts (file-local: only the ones used here are linked).
#include "../Apps/AppReader/fonts/OpenSansGFXFonts.h"

namespace BootAnimation {
namespace {

// The animation is laid out in portrait pixels, as the UI is, and drawn straight into
// the panel's landscape canvas: each shape's position is turned as it is drawn, and the
// masks are turned once at the start.
constexpr int W = LilygoLayout::WIDTH, H = LilygoLayout::HEIGHT;         // 652 x 1184 (portrait)
constexpr int CW = LilygoLayout::CANVAS_W, CH = LilygoLayout::CANVAS_H;  // 1184 x 652 (canvas)
constexpr int PITCH = LilygoLayout::PITCH;
constexpr int SCRATCH = 512;  // scaled masks land here before blending

// Layout (portrait).
constexpr int CX = W / 2;
constexpr int LOGO_Y = 470;
constexpr int WORD_Y = 640;  // wordmark centre
constexpr int RULE_Y = 708;
constexpr int NAME_Y = 760;
constexpr int BAR_Y = 1000, BAR_W = 320, BAR_H = 4;
constexpr int VERSION_Y = 1110;

// Timeline (ms).
constexpr float DROP_END = 430, SQUASH_END = 530;
constexpr float POOL_START = 480, POOL_END = 1100;
constexpr float CONTRACT_START = 1050, CONTRACT_END = 1450;
constexpr float BOOK_START = 1100, BOOK_END = 1520;
constexpr float WORD_START = 1350, WORD_END = 1950;
constexpr float RULE_START = 1500, RULE_END = 2000;
constexpr float TEXT_START = 1800, TEXT_END = 2300;
constexpr float BAR_START = 2200, BAR_FILL_MS = 450;  // the bar fills no faster than this
constexpr float MAIN_END = 2600;

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool empty() const { return w <= 0 || h <= 0; }
};

Rect unite(const Rect& a, const Rect& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    const int x0 = min(a.x, b.x), y0 = min(a.y, b.y);
    return {x0, y0, max(a.x + a.w, b.x + b.w) - x0, max(a.y + a.h, b.y + b.h) - y0};
}

Rect clipTo(Rect r, int w, int h) {
    if (r.x < 0) { r.w += r.x; r.x = 0; }
    if (r.y < 0) { r.h += r.y; r.y = 0; }
    r.w = min(r.w, w - r.x);
    r.h = min(r.h, h - r.y);
    return r;
}

struct Mask {
    uint8_t* px = nullptr;  // A8 (alpha), also read as GRAY8 for scaling and turning
    int w = 0, h = 0;       // as laid out (portrait)
    uint8_t* turned = nullptr;  // as drawn: h x w
};

constexpr int BUFFERS = 2;  // composed frames waiting for (or in) the scan
uint8_t* frame = nullptr;   // CW x CH gray
uint8_t* scratch = nullptr; // SCRATCH x SCRATCH gray
uint8_t* packed[BUFFERS] = {};  // CW x CH, 1 bit (1 = white)
size_t frameSize = 0, scratchSize = 0;
Mask book, word, name, version;
ppa_client_handle_t ppaFill = nullptr, ppaBlend = nullptr, ppaSrm = nullptr;
bool landscapeRight = true;  // display rotation 3 (buttons on the right); else 1

QueueHandle_t ready = nullptr, free_ = nullptr;  // buffer indexes; -1 ends the scan
TaskHandle_t composer = nullptr, scanner = nullptr;
std::atomic<uint8_t> progressTarget{0};
std::atomic<bool> finishing{false};
std::atomic<bool> composerDone{false}, scannerDone{false};
Rect drawn;  // everything drawn into the frame since it was cleared (canvas)

uint8_t* allocPicture(size_t bytes, size_t* rounded = nullptr) {
    bytes = (bytes + 127) & ~size_t(127);  // the accelerator's buffers: whole cache lines
    if (rounded) *rounded = bytes;
    return static_cast<uint8_t*>(heap_caps_aligned_calloc(128, 1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}

void freeAll() {
    for (uint8_t** p : {&frame, &scratch, &packed[0], &packed[1], &book.px, &word.px, &name.px, &version.px,
                        &book.turned, &word.turned, &name.turned, &version.turned}) {
        free(*p);
        *p = nullptr;
    }
    for (ppa_client_handle_t* c : {&ppaFill, &ppaBlend, &ppaSrm}) {
        if (*c) ppa_unregister_client(*c);
        *c = nullptr;
    }
    for (QueueHandle_t* q : {&ready, &free_}) {
        if (*q) vQueueDelete(*q);
        *q = nullptr;
    }
}

// ---- Portrait to canvas ----------------------------------------------------------------------

// A rectangle of a portrait picture (pw x ph) in the turned picture (ph x pw).
Rect turn(const Rect& r, int pw, int ph) {
    return landscapeRight ? Rect{r.y, pw - r.x - r.w, r.h, r.w} : Rect{ph - r.y - r.h, r.x, r.h, r.w};
}

// A point (continuous coordinates) of the portrait screen on the canvas.
void turnPoint(float x, float y, float& cx, float& cy) {
    if (landscapeRight) { cx = y; cy = W - x; }
    else { cx = H - y; cy = x; }
}

// ---- Easing ------------------------------------------------------------------------------------

float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
float span(float t, float a, float b) { return clamp01((t - a) / (b - a)); }
float easeIn(float u) { return u * u; }
float easeOut(float u) { return 1 - (1 - u) * (1 - u) * (1 - u); }
float easeInOut(float u) { return u < 0.5f ? 4 * u * u * u : 1 - powf(-2 * u + 2, 3) / 2; }
float easeOutBack(float u) {
    const float c1 = 1.70158f, c3 = c1 + 1;
    return 1 + c3 * powf(u - 1, 3) + c1 * powf(u - 1, 2);
}

// ---- Masks (drawn once) ----------------------------------------------------------------------

bool newMask(Mask& m, int w, int h) {
    m.w = w;
    m.h = h;
    m.px = allocPicture(size_t(w) * h);
    return m.px != nullptr;
}

// Signed distance to a rounded rectangle (centre cx, cy; half sizes hw, hh; radius r).
float roundRectDistance(float x, float y, float cx, float cy, float hw, float hh, float r) {
    const float qx = fabsf(x - cx) - (hw - r), qy = fabsf(y - cy) - (hh - r);
    const float ox = fmaxf(qx, 0), oy = fmaxf(qy, 0);
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0) - r;
}

// The open book of the plain boot screen, twice the size, with anti-aliased edges.
bool drawBook() {
    constexpr int BW = 248, BH = 152;
    if (!newMask(book, BW, BH)) return false;
    const float line = 4;
    for (int y = 0; y < BH; y++) {
        for (int x = 0; x < BW; x++) {
            const float px = x + 0.5f, py = y + 0.5f;
            float a = 0;
            // Two pages: outlines of rounded rectangles, inside the edge.
            for (float pageX : {4.0f + 54, 4.0f + 124 + 54}) {
                const float d = roundRectDistance(px, py, pageX, 76, 54, 70, 10);
                a = fmaxf(a, clamp01(line / 2 + 0.5f - fabsf(d + line / 2)));
            }
            // The spine.
            a = fmaxf(a, clamp01(0.5f - roundRectDistance(px, py, 124, 76, 6, 58, 1)));
            // Text lines on each page.
            for (int row : {18, 32, 46}) {
                const float half = row == 46 ? 28 : 34, ly = 6 + row * 2 + line / 2;
                for (float left : {4.0f + 20, 4.0f + 144})
                    a = fmaxf(a, clamp01(0.5f - roundRectDistance(px, py, left + half, ly, half, line / 2, line / 2)));
            }
            book.px[y * BW + x] = uint8_t(a * 255 + 0.5f);
        }
    }
    return true;
}

// The wordmark, pre-rendered anti-aliased (tools/gen_boot_wordmark.py).
bool drawWordmark() {
    if (!newMask(word, BOOT_WORDMARK_W, BOOT_WORDMARK_H)) return false;
    memcpy(word.px, BOOT_WORDMARK, sizeof(BOOT_WORDMARK));  // the accelerator reads RAM, not flash
    return true;
}

// Text in one of the UI's bitmap fonts, as a mask (each pixel ink or not).
bool drawText(const GFXfont& font, const char* text, Mask& m) {
    int width = 0, top = 0, bottom = 0;
    for (const char* c = text; *c; c++) {
        const uint8_t ch = uint8_t(*c);
        if (ch < font.first || ch > font.last) continue;
        const GFXglyph& g = font.glyph[ch - font.first];
        width += g.xAdvance;
        top = min(top, int(g.yOffset));
        bottom = max(bottom, int(g.yOffset) + int(g.height));
    }
    const int pad = 4;
    if (width <= 0 || !newMask(m, width + 2 * pad, bottom - top + 2 * pad)) return false;
    int pen = pad;
    const int baseline = pad - top;
    for (const char* c = text; *c; c++) {
        const uint8_t ch = uint8_t(*c);
        if (ch < font.first || ch > font.last) continue;
        const GFXglyph& g = font.glyph[ch - font.first];
        const uint8_t* bits = font.bitmap + g.bitmapOffset;
        unsigned bit = 0;
        for (int y = 0; y < g.height; y++) {
            for (int x = 0; x < g.width; x++, bit++) {
                if (!(bits[bit >> 3] & (0x80 >> (bit & 7)))) continue;
                const int px = pen + g.xOffset + x, py = baseline + g.yOffset + y;
                if (px >= 0 && px < m.w && py >= 0 && py < m.h) m.px[py * m.w + px] = 255;
            }
        }
        pen += g.xAdvance;
    }
    return true;
}

// Turns a mask to the canvas's orientation (the accelerator).
bool turnMask(Mask& m) {
    size_t bytes = 0;
    m.turned = allocPicture(size_t(m.w) * m.h, &bytes);
    if (!m.turned) return false;
    ppa_srm_oper_config_t c = {};
    c.in.buffer = m.px;
    c.in.pic_w = m.w;
    c.in.pic_h = m.h;
    c.in.block_w = m.w;
    c.in.block_h = m.h;
    c.in.srm_cm = PPA_SRM_COLOR_MODE_GRAY8;
    c.out.buffer = m.turned;
    c.out.buffer_size = bytes;
    c.out.pic_w = m.h;
    c.out.pic_h = m.w;
    c.out.srm_cm = PPA_SRM_COLOR_MODE_GRAY8;
    // Counter-clockwise: rotation 3 draws portrait x along the canvas from the bottom.
    c.rotation_angle = landscapeRight ? PPA_SRM_ROTATION_ANGLE_90 : PPA_SRM_ROTATION_ANGLE_270;
    c.scale_x = 1;
    c.scale_y = 1;
    c.mode = PPA_TRANS_MODE_BLOCKING;
    return ppa_do_scale_rotate_mirror(ppaSrm, &c) == ESP_OK;
}

// ---- Drawing (canvas coordinates) ------------------------------------------------------------

void fillCanvas(Rect r, uint8_t gray) {
    r = clipTo(r, CW, CH);
    if (r.empty()) return;
    ppa_fill_oper_config_t c = {};
    c.out.buffer = frame;
    c.out.buffer_size = frameSize;
    c.out.pic_w = CW;
    c.out.pic_h = CH;
    c.out.block_offset_x = r.x;
    c.out.block_offset_y = r.y;
    c.out.fill_cm = PPA_FILL_COLOR_MODE_GRAY8;
    c.fill_block_w = r.w;
    c.fill_block_h = r.h;
    c.fill_gray8_color.gray = gray;
    c.mode = PPA_TRANS_MODE_BLOCKING;
    ppa_do_fill(ppaFill, &c);
}

// Blends block `src` of an A8 picture (pw x ph) into the canvas at `dst` (same size) in
// black ink, at `alpha` 0..1.
void blendCanvas(const uint8_t* pic, int pw, int ph, Rect src, Rect dst, float alpha) {
    if (alpha <= 0.004f) return;
    const Rect clipped = clipTo(dst, CW, CH);
    if (clipped.empty()) return;
    src.x += clipped.x - dst.x;
    src.y += clipped.y - dst.y;
    src.w = clipped.w;
    src.h = clipped.h;
    dst = clipped;
    ppa_blend_oper_config_t c = {};
    c.in_bg.buffer = frame;
    c.in_bg.pic_w = CW;
    c.in_bg.pic_h = CH;
    c.in_bg.block_w = dst.w;
    c.in_bg.block_h = dst.h;
    c.in_bg.block_offset_x = dst.x;
    c.in_bg.block_offset_y = dst.y;
    c.in_bg.blend_cm = PPA_BLEND_COLOR_MODE_GRAY8;
    c.in_fg.buffer = pic;
    c.in_fg.pic_w = pw;
    c.in_fg.pic_h = ph;
    c.in_fg.block_w = dst.w;
    c.in_fg.block_h = dst.h;
    c.in_fg.block_offset_x = src.x;
    c.in_fg.block_offset_y = src.y;
    c.in_fg.blend_cm = PPA_BLEND_COLOR_MODE_A8;
    c.out.buffer = frame;  // in place: each output pixel reads only its own background pixel
    c.out.buffer_size = frameSize;
    c.out.pic_w = CW;
    c.out.pic_h = CH;
    c.out.block_offset_x = dst.x;
    c.out.block_offset_y = dst.y;
    c.out.blend_cm = PPA_BLEND_COLOR_MODE_GRAY8;
    c.bg_alpha_update_mode = PPA_ALPHA_NO_CHANGE;
    if (alpha >= 0.996f) {
        c.fg_alpha_update_mode = PPA_ALPHA_NO_CHANGE;
    } else {
        c.fg_alpha_update_mode = PPA_ALPHA_SCALE;
        c.fg_alpha_scale_ratio = alpha;
    }
    c.fg_fix_rgb_val = {0, 0, 0};  // black ink
    c.mode = PPA_TRANS_MODE_BLOCKING;
    if (ppa_do_blend(ppaBlend, &c) == ESP_OK) drawn = unite(drawn, dst);
}

// ---- Drawing (portrait coordinates) ----------------------------------------------------------

void fill(int x, int y, int w, int h, uint8_t gray) {
    const Rect r = turn(clipTo({x, y, w, h}, W, H), W, H);
    fillCanvas(r, gray);
    drawn = unite(drawn, clipTo(r, CW, CH));
}

// A mask centred at (cx, cy); `reveal` shows its left part only.
void blendMask(const Mask& m, int cx, int cy, float alpha, float reveal = 1) {
    const int bw = int(m.w * clamp01(reveal) + 0.5f);
    if (bw <= 0) return;
    const Rect src = turn({0, 0, bw, m.h}, m.w, m.h);
    const Rect dst = turn({cx - m.w / 2, cy - m.h / 2, bw, m.h}, W, H);
    blendCanvas(m.turned, m.h, m.w, src, dst, alpha);
}

// A mask scaled by the accelerator (in its 1/16 steps), centred at (cx, cy).
void blendScaled(const Mask& m, float scale, int cx, int cy, float alpha) {
    const float s = roundf(scale * 16) / 16;
    if (s < 1.0f / 16 || alpha <= 0.004f) return;
    const int tw = m.h, th = m.w;  // turned
    const int ow = int(tw * s), oh = int(th * s);
    if (ow < 1 || oh < 1 || ow > SCRATCH || oh > SCRATCH) return;
    ppa_srm_oper_config_t c = {};
    c.in.buffer = m.turned;
    c.in.pic_w = tw;
    c.in.pic_h = th;
    c.in.block_w = tw;
    c.in.block_h = th;
    c.in.srm_cm = PPA_SRM_COLOR_MODE_GRAY8;
    c.out.buffer = scratch;
    c.out.buffer_size = scratchSize;
    c.out.pic_w = SCRATCH;
    c.out.pic_h = SCRATCH;
    c.out.srm_cm = PPA_SRM_COLOR_MODE_GRAY8;
    c.rotation_angle = PPA_SRM_ROTATION_ANGLE_0;
    c.scale_x = s;
    c.scale_y = s;
    c.mode = PPA_TRANS_MODE_BLOCKING;
    if (ppa_do_scale_rotate_mirror(ppaSrm, &c) != ESP_OK) return;
    float px, py;
    turnPoint(cx, cy, px, py);
    blendCanvas(scratch, SCRATCH, SCRATCH, {0, 0, ow, oh}, {int(px) - ow / 2, int(py) - oh / 2, ow, oh}, alpha);
}

// Ink shapes, drawn by the CPU straight into the canvas (anti-aliased edges).
// Writes the CPU's rows out of its cache before the accelerator next works on them.
void flushRows(int y0, int y1) {
    const uintptr_t a = uintptr_t(frame + size_t(y0) * CW) & ~uintptr_t(127);
    const uintptr_t b = (uintptr_t(frame + size_t(y1 + 1) * CW) + 127) & ~uintptr_t(127);
    esp_cache_msync(reinterpret_cast<void*>(a), b - a, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
}

inline void ink(int x, int y, float a) {
    uint8_t& v = frame[y * CW + x];
    v = uint8_t(v - v * a);
}

void inkEllipse(float x, float y, float rx, float ry, float alpha = 1) {
    if (rx < 0.5f || ry < 0.5f || alpha <= 0) return;
    float cx, cy;
    turnPoint(x, y, cx, cy);
    std::swap(rx, ry);  // a quarter turn
    const int x0 = max(0, int(cx - rx - 2)), x1 = min(CW - 1, int(cx + rx + 2));
    const int y0 = max(0, int(cy - ry - 2)), y1 = min(CH - 1, int(cy + ry + 2));
    if (x0 > x1 || y0 > y1) return;
    const float k = fminf(rx, ry);
    for (int yy = y0; yy <= y1; yy++) {
        const float dy = (yy + 0.5f - cy) / ry;
        for (int xx = x0; xx <= x1; xx++) {
            const float dx = (xx + 0.5f - cx) / rx;
            const float a = clamp01(0.5f - (sqrtf(dx * dx + dy * dy) - 1) * k) * alpha;
            if (a > 0) ink(xx, yy, a);
        }
    }
    drawn = unite(drawn, {x0, y0, x1 - x0 + 1, y1 - y0 + 1});
    flushRows(y0, y1);
}

void inkRing(float x, float y, float r, float thickness, float alpha) {
    if (r < 1 || alpha <= 0.01f) return;
    float cx, cy;
    turnPoint(x, y, cx, cy);
    const float outer = r + thickness / 2 + 1;
    const int x0 = max(0, int(cx - outer)), x1 = min(CW - 1, int(cx + outer));
    const int y0 = max(0, int(cy - outer)), y1 = min(CH - 1, int(cy + outer));
    if (x0 > x1 || y0 > y1) return;
    const float inner = fmaxf(0, r - thickness / 2 - 1);
    for (int yy = y0; yy <= y1; yy++) {
        const float dy = yy + 0.5f - cy;
        const float o2 = outer * outer - dy * dy;
        if (o2 <= 0) continue;
        // The ring crosses this row in up to two spans: from the outer edge to the inner one.
        const float xo = sqrtf(o2), i2 = inner * inner - dy * dy, xi = i2 > 0 ? sqrtf(i2) : 0;
        const float spans[2][2] = {{cx - xo, cx - xi}, {cx + xi, cx + xo}};
        for (const auto& sp : spans) {
            const int a0 = max(x0, int(sp[0]) - 1), a1 = min(x1, int(sp[1]) + 1);
            for (int xx = a0; xx <= a1; xx++) {
                const float dx = xx + 0.5f - cx;
                const float a = clamp01(thickness / 2 + 0.5f - fabsf(sqrtf(dx * dx + dy * dy) - r)) * alpha;
                if (a > 0) ink(xx, yy, a);
            }
        }
    }
    drawn = unite(drawn, {x0, y0, x1 - x0 + 1, y1 - y0 + 1});
    flushRows(y0, y1);
}

// ---- The animation -----------------------------------------------------------------------------

float shownProgress = 0, lastT = 0;

void compose(float t) {
    // The drop falls, stretching as it speeds up, then squashes on landing.
    if (t < SQUASH_END) {
        if (t < DROP_END) {
            const float u = easeIn(span(t, 0, DROP_END));
            inkEllipse(CX, -60 + (LOGO_Y + 60) * u, 15, 20 + 9 * u);
        } else {
            const float u = easeOut(span(t, DROP_END, SQUASH_END));
            inkEllipse(CX, LOGO_Y + 8 * u, 15 + 33 * u, 29 - 17 * u);
        }
    }
    // The splash: a spreading pool, droplets thrown out, and ripples.
    if (t >= POOL_START && t < CONTRACT_END) {
        const float grow = easeOut(span(t, POOL_START, POOL_END));
        const float shrink = easeIn(span(t, CONTRACT_START, CONTRACT_END));
        const float r = (46 + 104 * grow) * (1 - shrink);
        inkEllipse(CX, LOGO_Y, r, r * (0.72f + 0.28f * grow));
    }
    if (t >= POOL_START && t < 950) {
        const float u = span(t, POOL_START, 950);
        static const float angles[] = {-2.6f, -2.05f, -1.4f, -0.95f, -0.45f, -2.95f};
        static const float speeds[] = {1.0f, 1.25f, 0.9f, 1.15f, 0.85f, 0.7f};
        for (int i = 0; i < 6; i++) {
            const float d = 200 * speeds[i] * easeOut(u);
            const float x = CX + cosf(angles[i]) * d, y = LOGO_Y + sinf(angles[i]) * d + 260 * u * u;
            inkEllipse(x, y, 7 * (1 - u) + 1, 7 * (1 - u) + 1);
        }
    }
    {
        const float u1 = span(t, 520, 1350), u2 = span(t, 640, 1500);
        if (u1 > 0 && u1 < 1) inkRing(CX, LOGO_Y, 50 + 300 * easeOut(u1), 5, 1 - u1);
        if (u2 > 0 && u2 < 1) inkRing(CX, LOGO_Y, 50 + 220 * easeOut(u2), 3, 0.8f * (1 - u2));
    }

    // The book pops out of the pool (scaled by the accelerator).
    if (t >= BOOK_START) {
        const float u = span(t, BOOK_START, BOOK_END);
        blendScaled(book, 0.25f + 0.75f * easeOutBack(u), CX, LOGO_Y, span(t, BOOK_START, BOOK_START + 160));
    }
    // The wordmark, revealed left to right, and its rule drawing outwards.
    if (t >= WORD_START) {
        const float u = easeInOut(span(t, WORD_START, WORD_END));
        blendMask(word, CX, WORD_Y, clamp01(u * 1.6f), u);
    }
    if (t >= RULE_START) {
        const int half = int(170 * easeOut(span(t, RULE_START, RULE_END)));
        if (half > 0) fill(CX - half, RULE_Y, 2 * half, 3, 0);
    }
    // The device name rises into place; the version fades in.
    if (t >= TEXT_START) {
        const float u = easeOut(span(t, TEXT_START, TEXT_END));
        blendMask(name, CX, NAME_Y + int(14 * (1 - u)), u);
        blendMask(version, CX, VERSION_Y, u);
    }
    // Startup progress: follows startup, no faster than BAR_FILL_MS for the whole bar.
    if (t >= BAR_START) {
        const float target = progressTarget.load() / 100.0f;
        shownProgress = fminf(target, shownProgress + (t - fmaxf(lastT, BAR_START)) / BAR_FILL_MS);
        const float appear = easeOut(span(t, BAR_START, BAR_START + 300));
        const int w = int(BAR_W * appear);
        if (w > 0) {
            fill(CX - w / 2, BAR_Y, w, BAR_H, 200);
            const int done = int(w * shownProgress);
            if (done > 0) fill(CX - w / 2, BAR_Y, done, BAR_H, 0);
        }
    }
    lastT = t;
}

// Dithers part of the frame to 1 bit (8x8 ordered: stable from frame to frame).
void dither(const Rect& r, uint8_t* out) {
    static const uint8_t BAYER[8][8] = {
        {0, 32, 8, 40, 2, 34, 10, 42},   {48, 16, 56, 24, 50, 18, 58, 26},
        {12, 44, 4, 36, 14, 46, 6, 38},  {60, 28, 52, 20, 62, 30, 54, 22},
        {3, 35, 11, 43, 1, 33, 9, 41},   {51, 19, 59, 27, 49, 17, 57, 25},
        {15, 47, 7, 39, 13, 45, 5, 37},  {63, 31, 55, 23, 61, 29, 53, 21}};
    const int b0 = r.x / 8, b1 = (r.x + r.w + 7) / 8;
    for (int y = r.y; y < r.y + r.h; y++) {
        uint8_t th[8];
        for (int i = 0; i < 8; i++) th[i] = BAYER[y & 7][i] * 4 + 2;
        const uint8_t* src = frame + size_t(y) * CW + b0 * 8;
        uint8_t* dst = out + size_t(y) * PITCH;
        for (int bx = b0; bx < b1; bx++, src += 8) {
            // Most of the picture is paper or solid ink: every threshold is 2..254.
            const uint64_t eight = *reinterpret_cast<const uint64_t*>(src);
            if (eight == ~uint64_t(0)) { dst[bx] = 0xFF; continue; }
            if (eight == 0) { dst[bx] = 0; continue; }
            uint8_t b = 0;
            for (int i = 0; i < 8; i++) b = uint8_t((b << 1) | (src[i] > th[i]));
            dst[bx] = b;
        }
    }
}

struct Stats {
    uint32_t frames = 0, drawUs = 0, ditherUs = 0, scanUs = 0, waitUs = 0;
} stats;
uint32_t started = 0;

// Core 1 (idle while startup waits in finish()): composes frames into free buffers.
void composeTask(void*) {
    Rect previous[BUFFERS];  // what each buffer last had drawn, besides paper
    Rect last;               // drawn into the frame last time
    int8_t index;
    for (;;) {
        if (xQueueReceive(free_, &index, pdMS_TO_TICKS(5000)) != pdTRUE) break;  // the scan stopped
        const float t = float(millis() - started);
        const uint32_t c0 = micros();
        fillCanvas(last, 255);  // back to paper
        drawn = Rect();
        compose(t);
        const uint32_t c1 = micros();
        // This buffer still shows the frame of BUFFERS frames ago: redo its marks too.
        dither(unite(drawn, previous[index]), packed[index]);
        previous[index] = drawn;
        last = drawn;
        stats.drawUs += c1 - c0;
        stats.ditherUs += micros() - c1;
        // The end: the animation played, startup finished, and the bar is full.
        const bool end = t >= MAIN_END && finishing.load() && shownProgress >= 1.0f;
        xQueueSend(ready, &index, portMAX_DELAY);
        if (end) break;
    }
    const int8_t stop = -1;
    xQueueSend(ready, &stop, portMAX_DELAY);
    composerDone.store(true);
    vTaskDelete(nullptr);
}

// Core 0: scans each composed frame onto the panel.
void scanTask(void*) {
    auto& display = DisplayMgr::getInstance().getDisplay();
    display.setGameMode(true);
    // Straight after the display's start the panel shows a clean white page, as the
    // first frame does: scan from it. Otherwise a clean refresh first.
    bool clean = !display.beginStreamOnShown(), ok = true;
    if (clean) {
        memset(packed[0], 0xFF, PITCH * CH);
        const uint32_t c0 = millis();
        ok = display.refreshStream(packed[0], true);
        Serial.printf("BootAnimation: clean refresh %lums\n", (unsigned long)(millis() - c0));
    }
    started = millis();
    for (int8_t i = 0; i < BUFFERS; i++) xQueueSend(free_, &i, 0);
    int8_t index;
    uint32_t idleFrom = micros();
    while (ok && xQueueReceive(ready, &index, portMAX_DELAY) == pdTRUE && index >= 0) {
        const uint32_t s0 = micros();
        stats.waitUs += s0 - idleFrom;
        ok = display.refreshStream(packed[index], false);
        idleFrom = micros();
        stats.scanUs += idleFrom - s0;
        stats.frames++;
        xQueueSend(free_, &index, 0);
    }
    // A failed scan: the composer finds no free buffer and stops; wait for it.
    while (!composerDone.load()) {
        if (xQueueReceive(ready, &index, pdMS_TO_TICKS(50)) == pdTRUE && index < 0) continue;
    }
    if (stats.frames) {
        const uint32_t ms = millis() - started;
        const float n = stats.frames;
        Serial.printf("BootAnimation: %lu frames in %lums (%.1f fps); each: draw %.1f, dither %.1f, scan %.1f, "
                      "scan waited %.1f ms%s\n",
                      (unsigned long)stats.frames, (unsigned long)ms, n * 1000 / ms, stats.drawUs / 1000.0f / n,
                      stats.ditherUs / 1000.0f / n, stats.scanUs / 1000.0f / n, stats.waitUs / 1000.0f / n,
                      ok ? "" : " (stopped: display error)");
    }
    display.setGameMode(false, false);
    scannerDone.store(true);
    vTaskDelete(nullptr);
}

}  // namespace

bool start() {
    if (scanner) return true;
    const uint32_t t0 = millis();
    landscapeRight = DisplayMgr::getInstance().getDisplay().getRotation() != 1;
    frame = allocPicture(size_t(CW) * CH, &frameSize);
    scratch = allocPicture(size_t(SCRATCH) * SCRATCH, &scratchSize);
    for (auto& p : packed) p = static_cast<uint8_t*>(heap_caps_malloc(PITCH * CH, MALLOC_CAP_SPIRAM));
    ready = xQueueCreate(BUFFERS + 1, sizeof(int8_t));
    free_ = xQueueCreate(BUFFERS, sizeof(int8_t));
    ppa_client_config_t cfg = {};
    cfg.oper_type = PPA_OPERATION_FILL;
    bool ok = frame && scratch && packed[0] && packed[1] && ready && free_ &&
              ppa_register_client(&cfg, &ppaFill) == ESP_OK;
    cfg.oper_type = PPA_OPERATION_BLEND;
    ok = ok && ppa_register_client(&cfg, &ppaBlend) == ESP_OK;
    cfg.oper_type = PPA_OPERATION_SRM;
    ok = ok && ppa_register_client(&cfg, &ppaSrm) == ESP_OK;
    char versionText[24];
    snprintf(versionText, sizeof(versionText), "v%s", SYSTEM_VERSION);
    ok = ok && drawBook() && drawWordmark() && drawText(OpenSansRegular18pt8b, DEVICE_NAME, name) &&
         drawText(OpenSansRegular12pt8b, versionText, version);
    for (Mask* m : {&book, &word, &name, &version}) ok = ok && turnMask(*m);
    if (ok) {
        fillCanvas({0, 0, CW, CH}, 255);
        for (auto& p : packed) memset(p, 0xFF, PITCH * CH);
    }
    if (!ok) {
        Serial.println("BootAnimation: not available; plain boot screen");
        freeAll();
        return false;
    }
    finishing.store(false);
    composerDone.store(false);
    scannerDone.store(false);
    stats = Stats();
    shownProgress = lastT = 0;
    if (xTaskCreatePinnedToCore(composeTask, "BootAnimDraw", 6144, nullptr, 1, &composer, 1) != pdPASS) {
        composer = nullptr;
        freeAll();
        return false;
    }
    if (xTaskCreatePinnedToCore(scanTask, "BootAnimScan", 6144, nullptr, 2, &scanner, 0) != pdPASS) {
        // The composer waits for buffers the scan never hands out, and stops.
        while (!composerDone.load()) delay(10);
        scanner = composer = nullptr;
        freeAll();
        return false;
    }
    Serial.printf("BootAnimation: started (masks ready in %lums)\n", (unsigned long)(millis() - t0));
    return true;
}

void setProgress(uint8_t percent) { progressTarget.store(percent > 100 ? 100 : percent); }

void finish() {
    if (!scanner) return;
    finishing.store(true);
    const uint32_t waitStarted = millis();
    while (!scannerDone.load() || !composerDone.load()) delay(5);
    Serial.printf("BootAnimation: startup waited %lums for it\n", (unsigned long)(millis() - waitStarted));
    scanner = composer = nullptr;
    freeAll();
}

}  // namespace BootAnimation

#endif
