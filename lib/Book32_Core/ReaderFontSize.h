#pragma once
#include <stdint.h>
#include <string.h>
#include "Config.h"

// The reader's body text size, in pixels (the font's em size). Saved as
// "fontPx" in /reader_config.json. Older configs only have "fontSize", one of
// three point sizes (9/12/18), which were rendered at 141 dpi.
namespace ReaderFontSize {

constexpr int MIN_PX = 18;
constexpr int MAX_PX = 80;

inline int clampPx(int px) {
    return px < MIN_PX ? MIN_PX : (px > MAX_PX ? MAX_PX : px);
}

inline int fromLegacyPt(int pt) {
    return pt >= 18 ? 35 : (pt >= 12 ? 24 : 18);
}

inline int defaultPx() { return fromLegacyPt(READER_FONT_SIZE_DEFAULT); }

// `doc` is a parsed /reader_config.json (or an empty document).
template <typename Doc>
int fromConfig(const Doc& doc) {
    if (doc.containsKey("fontPx")) return clampPx(doc["fontPx"].template as<int>());
    if (doc.containsKey("fontSize")) return fromLegacyPt(doc["fontSize"].template as<int>());
    return defaultPx();
}

// Page-turn styles ("pageTurn" in the config). They only change partial refreshes;
// a full refresh already cleans the page. Flip (an animated turn) only where
// BOOK32_HAS_PAGE_FLIP: elsewhere a saved "flip" reads as standard.
enum PageTurn : uint8_t { TURN_STANDARD = 0, TURN_WIPE = 1, TURN_CLEAR = 2, TURN_FLIP = 3 };
#if BOOK32_HAS_PAGE_FLIP
constexpr int TURN_COUNT = 4;
#else
constexpr int TURN_COUNT = 3;
#endif

inline const char* pageTurnKey(uint8_t style) {
    switch (style) {
        case TURN_WIPE: return "wipe";
        case TURN_CLEAR: return "clear";
        case TURN_FLIP: return TURN_COUNT > TURN_FLIP ? "flip" : "standard";
        default: return "standard";
    }
}

inline uint8_t pageTurnFromKey(const char* key) {
    if (!key) return TURN_STANDARD;
    if (strcmp(key, "wipe") == 0) return TURN_WIPE;
    if (strcmp(key, "clear") == 0) return TURN_CLEAR;
    if (strcmp(key, "flip") == 0 && TURN_COUNT > TURN_FLIP) return TURN_FLIP;
    return TURN_STANDARD;
}

}  // namespace ReaderFontSize
