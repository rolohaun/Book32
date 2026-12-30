// The fast resampler against the formula it replaced (EpubImage.cpp's
// resampleLine, still the fallback there): every pixel must be the same.
//   g++ -std=c++17 -O2 test/image_resample.cpp -o image_resample && ./image_resample
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>
#include "../lib/Apps/AppReader/ImageResample.h"
using std::min;

static void line(const uint8_t* source, int sourceLength, int sourceStep, uint8_t* target, int targetLength, int targetStep) {
    if (targetLength >= sourceLength) {
        for (int i = 0; i < targetLength; i++) {
            uint32_t position = targetLength > 1 ? uint32_t((uint64_t(i) * (sourceLength - 1) << 16) / (targetLength - 1)) : 0;
            int index0 = position >> 16, index1 = min(index0 + 1, sourceLength - 1);
            uint32_t fraction = position & 0xFFFF;
            target[i * targetStep] = uint8_t((source[index0 * sourceStep] * (65536U - fraction) + source[index1 * sourceStep] * fraction) >> 16);
        }
        return;
    }
    for (int i = 0; i < targetLength; i++) {
        uint64_t start = (uint64_t(i) * sourceLength << 16) / targetLength, end = (uint64_t(i + 1) * sourceLength << 16) / targetLength;
        uint64_t sum = 0, position = start;
        int index = int(start >> 16);
        while (position < end && index < sourceLength) {
            uint64_t next = min(uint64_t(index + 1) << 16, end);
            sum += uint64_t(source[index * sourceStep]) * (next - position);
            position = next;
            index++;
        }
        target[i * targetStep] = uint8_t((sum + (end - start) / 2) / (end - start));
    }
}

int main() {
    const int sizes[][4] = {{600, 800, 480, 640}, {1200, 1700, 480, 680}, {333, 517, 118, 138}, {97, 61, 480, 300},
                            {1, 1, 9, 7}, {9, 7, 1, 1}, {2, 3, 2, 5}, {480, 800, 479, 799}, {250, 254, 1, 1},
                            {50, 900, 300, 200}, {4096, 40, 17, 39}, {640, 480, 640, 100}, {8191, 3, 33, 3}};
    unsigned seed = 1;
    for (int fill = 0; fill < 3; fill++)
        for (auto& s : sizes) {
            const int sw = s[0], sh = s[1], tw = s[2], th = s[3];
            std::vector<uint8_t> in(size_t(sw) * sh), rowsA(size_t(tw) * sh), rowsB(rowsA), a(size_t(tw) * th), b(a);
            for (auto& v : in) v = fill == 0 ? 255 : fill == 1 ? uint8_t((seed = seed * 1103515245u + 12345u) >> 16) : ((&v - &in[0]) & 1 ? 255 : 0);
            for (int y = 0; y < sh; y++) line(&in[size_t(y) * sw], sw, 1, &rowsA[size_t(y) * tw], tw, 1);
            for (int x = 0; x < tw; x++) line(&rowsA[x], sh, tw, &a[x], th, tw);
            ImageResample::Axis across, down;
            if (!across.begin(sw, tw) || !down.begin(sh, th)) { printf("no axis %dx%d\n", sw, sh); return 1; }
            for (int y = 0; y < sh; y++) across.row(&in[size_t(y) * sw], &rowsB[size_t(y) * tw]);
            if (!down.columns(rowsB.data(), b.data(), tw) || rowsA != rowsB || a != b) {
                printf("MISMATCH %dx%d -> %dx%d\n", sw, sh, tw, th);
                return 1;
            }
        }
    ImageResample::Axis axis;
    if (axis.begin(70000, 100) || axis.begin(5000, 10) || axis.begin(0, 5)) { puts("range not refused"); return 1; }
    puts("image resample: identical");
}
