#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Resizing 8-bit gray one axis at a time: area average to shrink, linear to
// enlarge. An Axis works out where every target pixel falls once; the passes
// then need only 32-bit arithmetic, and the vertical one walks whole rows
// instead of striding down columns of PSRAM. test/image_resample.cpp checks
// the result against the plain formula, pixel for pixel.
namespace ImageResample {

class Axis {
public:
    Axis() = default;
    Axis(const Axis&) = delete;
    Axis& operator=(const Axis&) = delete;
    ~Axis() { free(_at); }

    // False when there is no memory for it, or the sizes are out of its range.
    bool begin(int source, int target) {
        free(_at);
        _at = nullptr;
        // Positions are 16.16, and a target pixel's weighted sum has to fit 32 bits.
        if (source <= 0 || target <= 0 || source >= 65536 || source / target >= 255) return false;
        _source = source;
        _target = target;
        _shrink = target < source;
        const int count = _shrink ? target + 1 : target;
        _at = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * count));
        if (!_at) return false;
        for (int i = 0; i < count; i++) {
            _at[i] = _shrink ? static_cast<uint32_t>((static_cast<uint64_t>(i) * source << 16) / target)
                     : target > 1 ? static_cast<uint32_t>((static_cast<uint64_t>(i) * (source - 1) << 16) / (target - 1))
                                  : 0;
        }
        return true;
    }

    // One row of `source` pixels to one of `target` pixels.
    void row(const uint8_t* in, uint8_t* out) const {
        if (!_shrink) {
            for (int i = 0; i < _target; i++) {
                const int a = _at[i] >> 16, b = a + 1 < _source ? a + 1 : _source - 1;
                const uint32_t f = _at[i] & 0xFFFF;
                out[i] = static_cast<uint8_t>((in[a] * (65536U - f) + in[b] * f) >> 16);
            }
            return;
        }
        for (int i = 0; i < _target; i++) {
            const uint32_t start = _at[i], end = _at[i + 1];
            uint32_t sum = 0;
            for (uint32_t p = start; p < end;) {
                const uint32_t index = p >> 16;
                const uint32_t next = nextEdge(index, end);
                sum += in[index] * (next - p);
                p = next;
            }
            out[i] = static_cast<uint8_t>((sum + (end - start) / 2) / (end - start));
        }
    }

    // `source` rows of `width` pixels to `target` rows. False without memory.
    bool columns(const uint8_t* in, uint8_t* out, int width) const {
        if (!_shrink) {
            for (int i = 0; i < _target; i++, out += width) {
                const int a = _at[i] >> 16, b = a + 1 < _source ? a + 1 : _source - 1;
                const uint32_t f = _at[i] & 0xFFFF;
                const uint8_t* upper = in + static_cast<size_t>(a) * width;
                const uint8_t* lower = in + static_cast<size_t>(b) * width;
                for (int x = 0; x < width; x++)
                    out[x] = static_cast<uint8_t>((upper[x] * (65536U - f) + lower[x] * f) >> 16);
            }
            return true;
        }
        uint32_t* sums = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * width));
        if (!sums) return false;
        for (int i = 0; i < _target; i++, out += width) {
            const uint32_t start = _at[i], end = _at[i + 1], total = end - start, half = total / 2;
            for (int x = 0; x < width; x++) sums[x] = half;
            for (uint32_t p = start; p < end;) {
                const uint32_t index = p >> 16;
                const uint32_t next = nextEdge(index, end);
                const uint32_t weight = next - p;
                const uint8_t* line = in + static_cast<size_t>(index) * width;
                for (int x = 0; x < width; x++) sums[x] += line[x] * weight;
                p = next;
            }
            for (int x = 0; x < width; x++) out[x] = static_cast<uint8_t>(sums[x] / total);
        }
        free(sums);
        return true;
    }

private:
    static uint32_t nextEdge(uint32_t index, uint32_t end) {
        const uint32_t edge = (index + 1) << 16;
        return edge < end ? edge : end;
    }
    uint32_t* _at = nullptr;  // shrinking: target + 1 edges; enlarging: positions
    int _source = 0, _target = 0;
    bool _shrink = false;
};

}  // namespace ImageResample
