#pragma once
// Reads a FLAC file as mono 16-bit samples for the Music app, with dr_flac.
// Include dr_flac.h first. No Arduino types, so test/flac_song runs it on a PC.
//
// FileT has read(uint8_t*, size_t), seek(uint32_t), position() and size(), as
// Arduino's File does. `wait` is called before a failed read is tried again.
#include <algorithm>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

template <class FileT>
class FlacSong {
public:
    ~FlacSong() { close(); }

    // `buffer` (at least 4 KB) holds data read ahead; it must outlive the song.
    bool open(FileT& file, uint8_t* buffer, size_t bufferSize, const drflac_allocation_callbacks* memory,
              void (*wait)()) {
        close();
        _file = &file;
        _buffer = buffer;
        _bufferSize = bufferSize;
        _wait = wait;
        _used = _length = 0;
        _readFailed = false;
        _sum = _count = 0;
        _at = 0;
        if (!file.seek(0)) return false;
        _flac = drflac_open(onRead, onSeek, onTell, this, memory);
        if (!_flac) return false;
        if (!_flac->sampleRate || !_flac->channels) { close(); return false; }
        // 88.2 to 192 kHz: averaged down to 48 kHz or less first. The player's
        // low-pass is too short to do all of it from those rates.
        _step = (_flac->sampleRate + 47999) / 48000;
        return true;
    }
    void close() {
        if (_flac) drflac_close(_flac);
        _flac = nullptr;
    }
    bool isOpen() const { return _flac != nullptr; }
    bool readFailed() const { return _readFailed; }  // the card, not the end of the song

    unsigned fileRate() const { return _flac->sampleRate; }
    // The rate of the samples read() gives.
    unsigned rate() const { return _flac->sampleRate / _step; }
    // The average for the whole song, 0 if its length is not known.
    unsigned kbps() const {
        const uint64_t frames = _flac->totalPCMFrameCount;
        const uint64_t audio = _file->size() - std::min<uint64_t>(_file->size(), _flac->firstFLACFramePosInBytes);
        return frames ? unsigned(audio * 8 * _flac->sampleRate / frames / 1000) : 0;
    }

    // Up to `max` mono samples; 0 at the end. `work` holds `workSize` samples
    // (at least 8, one for each channel FLAC can have).
    size_t read(int16_t* out, size_t max, int16_t* work, size_t workSize) {
        const unsigned channels = _flac->channels;
        size_t made = 0;
        while (!made && max) {
            const size_t want = std::min(workSize / channels, max * _step - _count);
            const size_t got = size_t(drflac_read_pcm_frames_s16(_flac, want, work));
            if (!got) break;
            for (size_t i = 0; i < got; ++i) {
                int32_t mixed = 0;
                for (unsigned c = 0; c < channels; ++c) mixed += work[i * channels + c];
                _sum += mixed / int32_t(channels);
                if (++_count == _step) {
                    out[made++] = int16_t(_sum / int32_t(_step));
                    _sum = 0;
                    _count = 0;
                }
            }
        }
        return made;
    }

private:
    static size_t onRead(void* self, void* out, size_t bytes) {
        return static_cast<FlacSong*>(self)->readBytes(static_cast<uint8_t*>(out), bytes);
    }
    static drflac_bool32 onSeek(void* self, int offset, drflac_seek_origin origin) {
        auto* s = static_cast<FlacSong*>(self);
        const int64_t from = origin == DRFLAC_SEEK_SET ? 0 : origin == DRFLAC_SEEK_CUR ? int64_t(s->_at) : int64_t(s->_file->size());
        const int64_t to = from + offset;
        if (to < 0 || to > int64_t(s->_file->size())) return DRFLAC_FALSE;
        if (!s->_file->seek(uint32_t(to))) return DRFLAC_FALSE;
        s->_at = uint32_t(to);
        s->_used = s->_length = 0;
        return DRFLAC_TRUE;
    }
    static drflac_bool32 onTell(void* self, drflac_int64* cursor) {
        *cursor = static_cast<FlacSong*>(self)->_at;
        return DRFLAC_TRUE;
    }
    size_t readBytes(uint8_t* out, size_t bytes) {
        size_t done = 0;
        while (done < bytes) {
            if (_used == _length && !fill()) break;
            const size_t take = std::min(bytes - done, _length - _used);
            memcpy(out + done, _buffer + _used, take);
            _used += take;
            done += take;
            _at += uint32_t(take);
        }
        return done;
    }
    // False at the end of the file, or when the card does not answer: after
    // some tries the song stops, rather than seem to have ended.
    bool fill() {
        _used = _length = 0;
        if (_readFailed) return false;
        for (int tries = 0; _file->position() < _file->size(); ++tries) {
            const size_t got = _file->read(_buffer, _bufferSize);
            if (got > 0 && got <= _bufferSize) { _length = got; return true; }
            if (tries == 20) { _readFailed = true; return false; }
            if (_wait) _wait();
        }
        return false;
    }

    FileT* _file = nullptr;
    drflac* _flac = nullptr;
    uint8_t* _buffer = nullptr;
    size_t _bufferSize = 0, _used = 0, _length = 0;
    uint32_t _at = 0;  // where the decoder is in the file
    void (*_wait)() = nullptr;
    bool _readFailed = false;
    unsigned _step = 1, _count = 0;  // file samples averaged into each one given
    int32_t _sum = 0;
};
