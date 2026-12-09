#include "ReaderFonts.h"
#include <new>
#include "Config.h"
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSans18pt7b.h>
#include <Fonts/FreeSansBold9pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold24pt7b.h>
#include "fonts/OpenSansGFXFonts.h"

#ifndef BOOK32_READER_TTF
#define BOOK32_READER_TTF 0
#endif

#if BOOK32_READER_TTF
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H

// The bundled TTFs (fonts/OpenSansTtf.S).
extern "C" {
extern const uint8_t reader_ttf_open_sans_regular[];
extern const uint8_t reader_ttf_open_sans_regular_end[];
extern const uint8_t reader_ttf_open_sans_bold[];
extern const uint8_t reader_ttf_open_sans_bold_end[];
}
#endif

namespace ReaderFonts {

namespace {

uint32_t s_generation = 0;

struct BuiltIn {
    int px;
    const GFXfont* regular;
    const GFXfont* bold;
};

// Point sizes rendered at 141 dpi: 9 pt = 18 px, 12 = 24, 18 = 35, 24 = 47.
const BuiltIn OPEN_SANS[] = {
    {18, &OpenSansRegular9pt8b, &OpenSansBold9pt8b},
    {24, &OpenSansRegular12pt8b, &OpenSansBold12pt8b},
    {35, &OpenSansRegular18pt8b, &OpenSansBold18pt8b},
    {47, &OpenSansRegular24pt8b, &OpenSansBold24pt8b},
};
// FreeSans has no 24 pt regular in the firmware: body text stops at 18 pt.
const BuiltIn FREE_SANS[] = {
    {18, &FreeSans9pt7b, &FreeSansBold9pt7b},
    {24, &FreeSans12pt7b, &FreeSansBold12pt7b},
    {35, &FreeSans18pt7b, &FreeSansBold18pt7b},
    {47, &FreeSans18pt7b, &FreeSansBold24pt7b},
};
const int BUILT_IN_COUNT = 4;

const BuiltIn& nearestBuiltIn(const BuiltIn* table, int px, bool bold) {
    // Regular FreeSans tops out at the third entry.
    const int count = (table == FREE_SANS && !bold) ? 3 : BUILT_IN_COUNT;
    int best = 0;
    for (int i = 1; i < count; i++) {
        if (abs(table[i].px - px) < abs(table[best].px - px)) best = i;
    }
    return table[best];
}

const GFXfont* builtInExact(const BuiltIn* table, int px, bool bold) {
    for (int i = 0; i < BUILT_IN_COUNT; i++) {
        if (table[i].px == px) return bold ? table[i].bold : table[i].regular;
    }
    return nullptr;
}

#if BOOK32_READER_TTF

const int FIRST_CHAR = 0x20;
const int LAST_CHAR = 0xFF;
const int GLYPH_COUNT = LAST_CHAR - FIRST_CHAR + 1;
// GFXglyph keeps a 16-bit offset into the bitmap.
const size_t MAX_BITMAP_BYTES = 65535;
// Coverage (0-255) at which a pixel turns black. A little under half keeps
// thin diagonals whole, as the 1-bit rasterizer's drop-out control does.
const uint8_t INK_THRESHOLD = 104;
const size_t MAX_CACHED = 8;
// FreeType keeps its raster pool and bytecode state on the heap. The stack
// must be internal RAM, which is fragmented once the reader is running, so
// keep it small.
const uint32_t BUILD_STACK_BYTES = 8 * 1024;  // a build uses about 2 KB

// Unicode for Windows-1252 bytes 0x80-0x9F (0 = undefined).
const uint16_t CP1252_HIGH[32] = {
    0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0,      0x017D, 0,
    0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178
};

// 0 for the bytes the fonts leave blank (controls, undefined, soft hyphen).
uint32_t codepointOf(int code) {
    if (code == 0x7F || code == 0xAD) return 0;
    if (code >= 0x80 && code <= 0x9F) return CP1252_HIGH[code - 0x80];
    return static_cast<uint32_t>(code);
}

struct Cached {
    bool bold;
    int px;
    uint32_t lastUsed;
    GFXfont font;
    uint8_t* bitmap;
    GFXglyph* glyphs;
};

Cached* s_cache[MAX_CACHED] = {};
uint32_t s_useCounter = 0;

void* allocate(size_t size) {
    void* block = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return block ? block : malloc(size);
}

void* ftAlloc(FT_Memory, long size) { return allocate(static_cast<size_t>(size)); }
void ftFree(FT_Memory, void* block) { free(block); }
void* ftRealloc(FT_Memory, long, long newSize, void* block) {
    void* moved = heap_caps_realloc(block, static_cast<size_t>(newSize), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return moved ? moved : realloc(block, static_cast<size_t>(newSize));
}

void freeCached(Cached* entry) {
    if (!entry) return;
    free(entry->bitmap);
    free(entry->glyphs);
    delete entry;
}

// Rasterizes one face at `px` into GFXfont tables. Runs on its own task: the
// TrueType interpreter wants more stack than the Arduino loop has to spare.
Cached* rasterize(bool bold, int px) {
    const uint8_t* data = bold ? reader_ttf_open_sans_bold : reader_ttf_open_sans_regular;
    const uint8_t* end = bold ? reader_ttf_open_sans_bold_end : reader_ttf_open_sans_regular_end;

    FT_MemoryRec_ memory = {nullptr, ftAlloc, ftFree, ftRealloc};
    FT_Library library = nullptr;
    if (FT_New_Library(&memory, &library)) return nullptr;
    FT_Add_Default_Modules(library);

    Cached* entry = nullptr;
    uint8_t* bitmap = nullptr;
    GFXglyph* glyphs = nullptr;
    FT_Face face = nullptr;
    bool ok = false;

    do {
        if (FT_New_Memory_Face(library, data, static_cast<FT_Long>(end - data), 0, &face)) break;
        if (FT_Set_Pixel_Sizes(face, 0, px)) break;

        // About 9 bytes per square pixel of em for the 224 glyphs; leave room.
        size_t capacity = static_cast<size_t>(px) * px * 14 + 2048;
        if (capacity > MAX_BITMAP_BYTES) capacity = MAX_BITMAP_BYTES;
        bitmap = static_cast<uint8_t*>(allocate(capacity));
        glyphs = static_cast<GFXglyph*>(allocate(sizeof(GFXglyph) * GLYPH_COUNT));
        if (!bitmap || !glyphs) break;

        size_t used = 0;
        for (int code = FIRST_CHAR; code <= LAST_CHAR; code++) {
            GFXglyph& glyph = glyphs[code - FIRST_CHAR];
            glyph = {static_cast<uint16_t>(used), 0, 0, 1, 0, 0};

            const uint32_t codepoint = codepointOf(code);
            const FT_UInt index = codepoint ? FT_Get_Char_Index(face, codepoint) : 0;
            if (!index) continue;
            if (FT_Load_Glyph(face, index, FT_LOAD_TARGET_MONO)) continue;
            FT_GlyphSlot slot = face->glyph;
            const long advance = (slot->advance.x + 32) >> 6;
            glyph.xAdvance = static_cast<uint8_t>(constrain(advance, 1L, 255L));
            if (FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL)) continue;

            const FT_Bitmap& image = slot->bitmap;
            if (image.pixel_mode != FT_PIXEL_MODE_GRAY) continue;
            // Trim to the inked box, as the generator script does.
            int x0 = image.width, y0 = image.rows, x1 = -1, y1 = -1;
            for (int y = 0; y < static_cast<int>(image.rows); y++) {
                const uint8_t* row = image.buffer + y * image.pitch;
                for (int x = 0; x < static_cast<int>(image.width); x++) {
                    if (row[x] < INK_THRESHOLD) continue;
                    if (x < x0) x0 = x;
                    if (x > x1) x1 = x;
                    if (y < y0) y0 = y;
                    y1 = y;
                }
            }
            if (x1 < 0) continue;
            const int width = x1 - x0 + 1;
            const int height = y1 - y0 + 1;
            const size_t bytes = (static_cast<size_t>(width) * height + 7) / 8;
            const int xOffset = slot->bitmap_left + x0;
            const int yOffset = -slot->bitmap_top + y0 + 1;
            if (width > 255 || height > 255 || xOffset < -128 || xOffset > 127 ||
                yOffset < -128 || yOffset > 127 || used + bytes > capacity) {
                continue;  // Left blank: keeps its advance
            }

            uint8_t* out = bitmap + used;
            memset(out, 0, bytes);
            size_t bit = 0;
            for (int y = y0; y <= y1; y++) {
                const uint8_t* row = image.buffer + y * image.pitch;
                for (int x = x0; x <= x1; x++, bit++) {
                    if (row[x] >= INK_THRESHOLD) out[bit >> 3] |= 0x80 >> (bit & 7);
                }
            }
            glyph.width = static_cast<uint8_t>(width);
            glyph.height = static_cast<uint8_t>(height);
            glyph.xOffset = static_cast<int8_t>(xOffset);
            glyph.yOffset = static_cast<int8_t>(yOffset);
            used += bytes;
        }

        // Rounded up from the font's own units, as the built-in tables are
        // (FreeType's size metrics round to nearest, a pixel or two tighter).
        const long units = face->units_per_EM ? face->units_per_EM : 2048;
        const long ascent = (static_cast<long>(face->ascender) * px + units - 1) / units;
        const long descent = (static_cast<long>(-face->descender) * px + units - 1) / units;

        entry = new (std::nothrow) Cached();
        if (!entry) break;
        uint8_t* fitted = static_cast<uint8_t*>(heap_caps_realloc(bitmap, used ? used : 1,
                                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (fitted) bitmap = fitted;
        entry->bold = bold;
        entry->px = px;
        entry->bitmap = bitmap;
        entry->glyphs = glyphs;
        entry->font.bitmap = bitmap;
        entry->font.glyph = glyphs;
        entry->font.first = FIRST_CHAR;
        entry->font.last = LAST_CHAR;
        entry->font.yAdvance = static_cast<uint8_t>(constrain(ascent + descent, 1L, 255L));
        ok = true;
    } while (false);

    if (face) FT_Done_Face(face);
    FT_Done_Library(library);
    if (!ok) {
        free(bitmap);
        free(glyphs);
        delete entry;
        return nullptr;
    }
    return entry;
}

struct BuildJob {
    bool bold;
    int px;
    Cached* result;
    SemaphoreHandle_t done;
    uint32_t stackLeft;
};

void buildTask(void* parameter) {
    BuildJob* job = static_cast<BuildJob*>(parameter);
    job->result = rasterize(job->bold, job->px);
    job->stackLeft = uxTaskGetStackHighWaterMark(nullptr);
    xSemaphoreGive(job->done);
    vTaskDelete(nullptr);
}

Cached* build(bool bold, int px) {
    const unsigned long startedAt = millis();
    BuildJob job = {bold, px, nullptr, xSemaphoreCreateBinary(), 0};
    if (!job.done) return nullptr;
    if (xTaskCreate(buildTask, "readerFont", BUILD_STACK_BYTES, &job, 1, nullptr) != pdPASS) {
        vSemaphoreDelete(job.done);
        Serial.printf("ReaderFonts: no memory for the font task (largest internal block %u)\n",
                      static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
        return nullptr;
    }
    xSemaphoreTake(job.done, portMAX_DELAY);
    vSemaphoreDelete(job.done);
    Serial.printf("ReaderFonts: Open Sans %s %d px %s in %lums (stack unused %u of %u)\n",
                  bold ? "Bold" : "Regular", px, job.result ? "built" : "FAILED", millis() - startedAt,
                  static_cast<unsigned>(job.stackLeft), static_cast<unsigned>(BUILD_STACK_BYTES));
    return job.result;
}

const GFXfont* runtimeFont(bool bold, int px) {
    int freeSlot = -1, oldest = 0;
    for (size_t i = 0; i < MAX_CACHED; i++) {
        Cached* entry = s_cache[i];
        if (!entry) { if (freeSlot < 0) freeSlot = static_cast<int>(i); continue; }
        if (entry->bold == bold && entry->px == px) {
            entry->lastUsed = ++s_useCounter;
            return &entry->font;
        }
        if (!s_cache[oldest] || entry->lastUsed < s_cache[oldest]->lastUsed) oldest = static_cast<int>(i);
    }

    Cached* built = build(bold, px);
    if (!built) return nullptr;
    built->lastUsed = ++s_useCounter;
    s_generation++;
    if (freeSlot < 0) {
        freeCached(s_cache[oldest]);
        freeSlot = oldest;
    }
    s_cache[freeSlot] = built;
    return &built->font;
}

#endif  // BOOK32_READER_TTF

}  // namespace

const GFXfont* get(bool openSans, bool bold, int px) {
    const BuiltIn* table = openSans ? OPEN_SANS : FREE_SANS;
    if (const GFXfont* exact = builtInExact(table, px, bold)) {
        if (openSans || bold || px != 47) return exact;
    }
#if BOOK32_READER_TTF
    if (openSans) {
        if (const GFXfont* font = runtimeFont(bold, px)) return font;
    }
#endif
    const BuiltIn& nearest = nearestBuiltIn(table, px, bold);
    return bold ? nearest.bold : nearest.regular;
}

bool exactSize(bool openSans, int px) {
    if (px == 18 || px == 24 || px == 35) return true;
#if BOOK32_READER_TTF
    return openSans;
#else
    (void)openSans;
    return false;
#endif
}

uint32_t generation() { return s_generation; }

void release() {
    s_generation++;
#if BOOK32_READER_TTF
    for (size_t i = 0; i < MAX_CACHED; i++) {
        freeCached(s_cache[i]);
        s_cache[i] = nullptr;
    }
#endif
}

}  // namespace ReaderFonts
