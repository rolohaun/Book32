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

// Page-turn styles ("pageTurn" in the config). The white passes only run on
// partial refreshes; a full refresh already cleans the page.
enum PageTurn : uint8_t { TURN_STANDARD = 0, TURN_WIPE = 1, TURN_CLEAR = 2, TURN_COUNT = 3 };

inline const char* pageTurnKey(uint8_t style) {
    return style == TURN_WIPE ? "wipe" : (style == TURN_CLEAR ? "clear" : "standard");
}

inline uint8_t pageTurnFromKey(const char* key) {
    if (!key) return TURN_STANDARD;
    if (strcmp(key, "wipe") == 0) return TURN_WIPE;
    if (strcmp(key, "clear") == 0) return TURN_CLEAR;
    return TURN_STANDARD;
}

}  // namespace ReaderFontSize
