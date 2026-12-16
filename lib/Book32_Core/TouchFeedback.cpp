#include "TouchFeedback.h"
#if BOOK32_HAS_TOUCH
#include <Arduino.h>
#include <GxEPD2.h>  // GxEPD_BLACK / GxEPD_WHITE
#include "DisplayMgr.h"
#include "UiScale.h"

namespace TouchFeedback {
namespace {
struct Target { int16_t x, y, w, h, r; };
constexpr size_t MAX_TARGETS = 128;
Target s_targets[MAX_TARGETS];
size_t s_count = 0;
// A tap this far outside a button still counts as on it (touch areas are
// usually a little larger than what is drawn).
constexpr int SLOP = Ui::s(10);
// The inverted button stays up at least this long when nothing else redraws.
constexpr uint32_t SHOWN_MS = 180;

bool s_pending = false;       // the panel shows an inverted button
uint32_t s_pendingAt = 0;
uint32_t s_pendingRefreshes = 0;

// Inverts the target's pixels in the canvas (twice puts them back). Straight
// on the canvas's bits (GFXcanvas1: rows of the unrotated picture, most
// significant bit first): a button is tens of thousands of pixels, and
// getPixel/drawPixel for each took 140 ms on a settings row.
void invert(Book32Display& d, const Target& t) {
    uint8_t* bits = d.getBuffer();
    if (!bits) return;
    const int rotation = d.getRotation();
    const int rawW = (rotation & 1) ? d.height() : d.width(), rawH = (rotation & 1) ? d.width() : d.height();
    const int pitch = (rawW + 7) / 8;
    const int x0 = max<int>(t.x, 0), y0 = max<int>(t.y, 0);
    const int x1 = min<int>(t.x + t.w, d.width()), y1 = min<int>(t.y + t.h, d.height());
    const int r = min<int>(t.r, min(t.w, t.h) / 2);
    for (int y = y0; y < y1; ++y) {
        // Rounded corners: how far in this row starts and ends.
        int inset = 0;
        const int fromEdge = min(y - t.y, t.y + t.h - 1 - y);
        if (fromEdge < r) {
            const int dy = r - fromEdge;
            inset = r - int(sqrtf(float(r * r - dy * dy)));
        }
        for (int x = max(x0, t.x + inset); x < min(x1, t.x + t.w - inset); ++x) {
            int nx = x, ny = y;
            switch (rotation) {
                case 1: nx = rawW - 1 - y; ny = x; break;
                case 2: nx = rawW - 1 - x; ny = rawH - 1 - y; break;
                case 3: nx = y; ny = rawH - 1 - x; break;
            }
            bits[(nx >> 3) + ny * pitch] ^= 0x80 >> (nx & 7);
        }
    }
}

Target s_shown;
}  // namespace

void clear() { s_count = 0; }

void add(int x, int y, int w, int h, int radius) {
    if (w <= 0 || h <= 0) return;
    const Target t{int16_t(x), int16_t(y), int16_t(w), int16_t(h), int16_t(max(radius, 0))};
    for (size_t i = 0; i < s_count; ++i) {
        const Target& o = s_targets[i];
        if (o.x == t.x && o.y == t.y && o.w == t.w && o.h == t.h) return;  // drawn again
    }
    if (s_count < MAX_TARGETS) s_targets[s_count++] = t;
}

namespace {
// The button at the point: the smallest one that holds it, else the nearest
// within the slop.
const Target* targetAt(int x, int y) {
    const Target* best = nullptr;
    long bestScore = 0;
    for (size_t i = 0; i < s_count; ++i) {
        const Target& t = s_targets[i];
        const int dx = x < t.x ? t.x - x : x >= t.x + t.w ? x - (t.x + t.w - 1) : 0;
        const int dy = y < t.y ? t.y - y : y >= t.y + t.h ? y - (t.y + t.h - 1) : 0;
        const int outside = max(dx, dy);
        if (outside > SLOP) continue;
        const long score = long(outside) * 4000000L + long(t.w) * t.h;
        if (!best || score < bestScore) { best = &t; bestScore = score; }
    }
    return best;
}
}  // namespace

bool buttonAt(int x, int y) { return targetAt(x, y) != nullptr; }

bool press(int x, int y) {
    const Target* best = targetAt(x, y);
    if (!best) return false;
    Book32Display& d = DisplayMgr::getInstance().getDisplay();
    if (!d.quickRefreshOk()) return false;
    s_shown = *best;
    const uint32_t started = millis();
    invert(d, s_shown);
    d.quickRefresh();
    Serial.printf("Touch feedback: %dx%d at %d,%d in %lu ms\n", s_shown.w, s_shown.h, s_shown.x, s_shown.y,
                  (unsigned long)(millis() - started));
    invert(d, s_shown);  // the drawing is as it was; the next refresh shows it
    s_pending = true;
    s_pendingAt = millis();
    s_pendingRefreshes = d.refreshCount();
    return true;
}

bool mark(int x, int y) {
    const Target* target = targetAt(x, y);
    if (target) invert(DisplayMgr::getInstance().getDisplay(), *target);
    return target != nullptr;
}

void tick() {
    if (!s_pending) return;
    Book32Display& d = DisplayMgr::getInstance().getDisplay();
    // Something was shown since: it put the button back (every refresh
    // carries the whole drawing).
    if (d.refreshCount() != s_pendingRefreshes) { s_pending = false; return; }
    if (millis() - s_pendingAt < SHOWN_MS) return;
    s_pending = false;
    if (d.quickRefreshOk()) d.refresh(true);
}
}  // namespace TouchFeedback
#endif
