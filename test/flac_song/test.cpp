// Host test for lib/Apps/AppMusic/FlacSong.h: a FLAC's samples against another
// decoder's. Make both files with ffmpeg, then compare:
//   ffmpeg -f lavfi -i "sine=440:r=96000:d=5" -ac 2 song.flac
//   ffmpeg -i song.flac -f s16le song.raw
//   c++ -std=c++17 -O2 -I lib/Apps/AppMusic test/flac_song/test.cpp -o flac_song
//   ./flac_song song.flac song.raw
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_SIMD
#include "dr_flac.h"
#include "FlacSong.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

struct MemoryFile {
    std::vector<uint8_t> data;
    size_t at = 0;
    size_t failFrom = SIZE_MAX;  // the card stops answering here
    int hiccups = 0;             // reads that fail once and then work
    size_t read(uint8_t* out, size_t n) {
        if (at >= failFrom) return 0;
        if (hiccups > 0 && at > 0) { --hiccups; return 0; }
        n = std::min(n, data.size() - at);
        memcpy(out, data.data() + at, n);
        at += n;
        return n;
    }
    bool seek(uint32_t to) { if (to > data.size()) return false; at = to; return true; }
    size_t position() const { return at; }
    size_t size() const { return data.size(); }
};

static std::vector<uint8_t> load(const char* path) {
    std::vector<uint8_t> bytes;
    FILE* f = fopen(path, "rb");
    if (!f) { printf("cannot open %s\n", path); exit(2); }
    uint8_t block[65536];
    for (size_t n; (n = fread(block, 1, sizeof block, f)) > 0;) bytes.insert(bytes.end(), block, block + n);
    fclose(f);
    return bytes;
}

static uint8_t buffer[16384];
static int16_t work[2304], mono[1152];

static std::vector<int16_t> play(FlacSong<MemoryFile>& song) {
    std::vector<int16_t> all;
    while (const size_t n = song.read(mono, 1152, work, 2304)) {
        if (n > 1152) { printf("FAIL: %zu samples\n", n); exit(1); }
        all.insert(all.end(), mono, mono + n);
    }
    return all;
}

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(int argc, char** argv) {
    if (argc != 3) { printf("usage: flac_song <song.flac> <song.raw>\n"); return 2; }
    MemoryFile file;
    file.data = load(argv[1]);
    const std::vector<uint8_t> raw = load(argv[2]);
    FlacSong<MemoryFile> song;
    CHECK(song.open(file, buffer, sizeof buffer, nullptr, nullptr));
    drflac* info = drflac_open_memory(file.data.data(), file.data.size(), nullptr);
    CHECK(info);
    const unsigned channels = info->channels, rate = info->sampleRate, depth = info->bitsPerSample;
    // Halfway through the sound, which can come after a large cover picture.
    const size_t sound = size_t(info->firstFLACFramePosInBytes), middle = sound + (file.data.size() - sound) / 2;
    drflac_close(info);
    const unsigned step = rate / song.rate();
    CHECK(song.rate() <= 48000 && song.rate() * step == rate && song.fileRate() == rate);

    // What it should give: the channels averaged, then every `step` samples.
    const int16_t* reference = reinterpret_cast<const int16_t*>(raw.data());
    const size_t frames = raw.size() / 2 / channels;
    std::vector<int16_t> expected;
    for (size_t i = 0; i + step <= frames; i += step) {
        int32_t sum = 0;
        for (unsigned s = 0; s < step; ++s) {
            int32_t mixed = 0;
            for (unsigned c = 0; c < channels; ++c) mixed += reference[(i + s) * channels + c];
            sum += mixed / int32_t(channels);
        }
        expected.push_back(int16_t(sum / int32_t(step)));
    }
    const auto from = std::chrono::steady_clock::now();
    const std::vector<int16_t> got = play(song);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
    CHECK(!song.readFailed());
    CHECK(got.size() == expected.size());
    int worst = 0;
    for (size_t i = 0; i < got.size(); ++i) worst = std::max(worst, abs(got[i] - expected[i]));
    CHECK(worst <= (depth > 16 ? 2 : 0));  // above 16 bits the decoders round differently

    // A card that hiccups loses nothing; one that stops is not "the end".
    file.hiccups = 5;
    CHECK(song.open(file, buffer, sizeof buffer, nullptr, nullptr));
    CHECK(play(song) == got && !song.readFailed());
    file.hiccups = 0;
    file.failFrom = middle;
    CHECK(song.open(file, buffer, sizeof buffer, nullptr, nullptr));
    CHECK(play(song).size() < got.size() && song.readFailed());
    file.failFrom = SIZE_MAX;

    // Damaged in the middle, and cut short: it plays what it can and ends.
    MemoryFile bad = file;
    for (size_t i = middle; i < middle + 3000 && i < bad.data.size(); ++i) bad.data[i] = uint8_t(i * 37);
    CHECK(song.open(bad, buffer, sizeof buffer, nullptr, nullptr));
    CHECK(play(song).size() <= got.size() + 65536);
    bad = file;
    bad.data.resize(middle);
    CHECK(song.open(bad, buffer, sizeof buffer, nullptr, nullptr));
    const size_t half = play(song).size();
    CHECK(half > 0 && half < got.size() && !song.readFailed());
    // Not a FLAC at all.
    bad.data.assign(100000, 0x55);
    CHECK(!song.open(bad, buffer, sizeof buffer, nullptr, nullptr));
    CHECK(!song.isOpen());

    printf("ok: %u Hz, %u bit, %u ch -> %u Hz, %zu samples, worst difference %d, %u kbps, %.0fx real time\n", rate,
           depth, channels, rate / step, got.size(), worst, (song.open(file, buffer, sizeof buffer, nullptr, nullptr), song.kbps()),
           frames / double(rate) / took);
    return 0;
}
