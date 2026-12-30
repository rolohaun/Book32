#pragma once

#include <Arduino.h>
#include <vector>
#include "EpubLoader.h"

struct PagePointer {
    int nodeIndex;
    int charOffset;
};

namespace ReaderPosition {

uint32_t toVisibleOffset(const std::vector<ContentNode>& content, const PagePointer& pointer);
// Where a search stopped. Passed back in, the next one goes on from there
// instead of the chapter's start: the offsets must not descend.
struct Scan {
    int node = 0;
    uint32_t cursor = 0;
    bool sawContent = false;
    PagePointer previousEnd = {0, 0};
    Scan() = default;
    Scan(int n, uint32_t c, bool s, PagePointer p) : node(n), cursor(c), sawContent(s), previousEnd(p) {}
};
PagePointer fromVisibleOffset(const std::vector<ContentNode>& content, uint32_t visibleOffset, Scan* scan = nullptr);
uint32_t totalVisibleLength(const std::vector<ContentNode>& content);

}  // namespace ReaderPosition
