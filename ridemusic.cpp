#define NOMINMAX
#include <windows.h>

#include "ridemusic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{
const int kStep[89] = {  // 0x7a2a18
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
    118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
    6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767
};
const int kIndex[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };  // 0x7a29d8 (its second half is the same)

uint32_t U32(const std::vector<uint8_t>& f, size_t o)
{
    uint32_t v;
    memcpy(&v, f.data() + o, 4);
    return v;
}
}  // namespace

bool RideMusic::Decode(const std::vector<uint8_t>& f, int song, std::vector<int16_t>& pcm, uint32_t& rate, int& channels)
{
    pcm.clear();
    if (f.size() < 0x800 || U32(f, 0) != 0x92783465u || song < 0 || song > 1) return false;
    channels = int(U32(f, 4));
    rate = U32(f, 8);
    const bool adpcm = U32(f, 0xc) == 1;
    const size_t start = U32(f, 0x10 + size_t(song) * 4), size = U32(f, 0x18 + size_t(song) * 4), block = U32(f, 0x24);
    if (channels != 2 || !rate || !size || start > f.size() || size > f.size() - start) return false;
    const uint8_t* p = f.data() + start;
    if (!adpcm) {
        pcm.resize(size / 4 * 2);
        memcpy(pcm.data(), p, pcm.size() * 2);
        return true;
    }
    if (block <= 8) return false;
    const size_t half = (block - 8) / 2, frames = 1 + half * 2;
    pcm.resize(size / block * frames * 2);
    int16_t* out = pcm.data();
    for (size_t b = 0; b + block <= size; b += block, p += block, out += frames * 2)
        for (size_t c = 0; c < 2; ++c) {  // 0x598370
            int16_t first;
            uint16_t at;
            memcpy(&first, p + c * 4, 2);
            memcpy(&at, p + c * 4 + 2, 2);
            int v = first, index = std::min<int>(at, 88);
            int16_t* o = out + c;
            *o = first, o += 2;
            const uint8_t* s = p + 8 + c * half;
            for (size_t i = 0; i < half * 2; ++i) {
                const int n = (s[i / 2] >> (i & 1 ? 4 : 0)) & 15, step = kStep[index];
                int d = step >> 3;
                if (n & 4) d += step;
                if (n & 2) d += step >> 1;
                if (n & 1) d += step >> 2;
                v = std::clamp(n & 8 ? v - d : v + d, -32768, 32767);
                *o = int16_t(v), o += 2;
                index = std::clamp(index + kIndex[n & 7], 0, 88);
            }
        }
    return true;
}

void RideMusic::Release()
{
    for (IDirectSoundBuffer*& b : song_)
        if (b) b->Stop(), b->Release(), b = nullptr;
}

void RideMusic::SetDevice(IDirectSound8* ds)
{
    if (ds == ds_) return;
    const bool was = open_, on = started_ && !held_;
    const int track = playing_;
    Release();
    if (ds_) ds_->Release();
    ds_ = ds;
    if (!ds_) return;
    ds_->AddRef();
    if (!was) return;
    Open();  // another sound card during the music: the song from its start
    playing_ = track;
    if (on) Play();
}

void RideMusic::Load(const std::string& path)
{
    Reset();
    path_ = path;
}

// 0x4abf50 -> 0x598710. Both songs are decoded here, once per level.
void RideMusic::Open()
{
    open_ = false;
    lastVolume_ = 1;
    if (!ds_) return;
    if (!song_[0] || !song_[1]) {
        Release();
        std::vector<uint8_t> file;
        if (FILE* f = fopen(path_.c_str(), "rb")) {
            fseek(f, 0, SEEK_END);
            file.resize(size_t(std::max(0L, ftell(f))));
            fseek(f, 0, SEEK_SET);
            if (fread(file.data(), 1, file.size(), f) != file.size()) file.clear();
            fclose(f);
        }
        for (int i = 0; i < 2; ++i) {
            std::vector<int16_t> pcm;
            uint32_t rate = 0;
            int channels = 0;
            if (!Decode(file, i, pcm, rate, channels)) {
                if (log) log("Ride music: %s, song %d not read", path_.c_str(), i);
                Release();
                return;
            }
            WAVEFORMATEX wf = {};
            wf.wFormatTag = WAVE_FORMAT_PCM;
            wf.nChannels = WORD(channels);
            wf.nSamplesPerSec = rate;
            wf.wBitsPerSample = 16;
            wf.nBlockAlign = WORD(channels * 2);
            wf.nAvgBytesPerSec = rate * wf.nBlockAlign;
            DSBUFFERDESC desc = {};
            desc.dwSize = sizeof(desc);
            desc.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_LOCSOFTWARE;  // 0x188 without the notifications
            desc.dwBufferBytes = DWORD(pcm.size() * 2);
            desc.lpwfxFormat = &wf;
            void *a = nullptr, *b = nullptr;
            DWORD na = 0, nb = 0;
            if (FAILED(ds_->CreateSoundBuffer(&desc, &song_[i], nullptr)) ||
                FAILED(song_[i]->Lock(0, 0, &a, &na, &b, &nb, DSBLOCK_ENTIREBUFFER))) {
                if (log) log("Ride music: no buffer for song %d", i);
                Release();
                return;
            }
            memcpy(a, pcm.data(), std::min<size_t>(na, pcm.size() * 2));
            song_[i]->Unlock(a, na, b, nb);
            if (log)
                log("Ride music: %s, song %d (%s): %u Hz, %.1f s", path_.c_str(), i, i ? "chase" : "usual", rate,
                    double(pcm.size()) / channels / rate);
        }
    }
    open_ = true;
}

void RideMusic::StopStream()
{
    for (IDirectSoundBuffer* b : song_)
        if (b) b->Stop(), b->SetCurrentPosition(0);
    track_ = playing_ = 0;
    started_ = held_ = change_ = restart_ = false;
    lastVolume_ = 1;
}

void RideMusic::Reset()
{
    StopStream();
    Release();
    open_ = asked_ = cutscene_ = false;
    now_ = want_ = wait_ = 0;
    level_ = target_ = 0, up_ = 1, down_ = 1.0f / 480;
    paused_ = false;
}

void RideMusic::Pause(bool on)
{
    if (on) {
        if (!open_ || !started_ || held_) return;
        Hold();
        paused_ = true;
    } else if (paused_) {
        paused_ = false;
        held_ = false;
        Play();
    }
}

void RideMusic::Request(int type)
{
    if (type < 0 || type > 3) return;
    asked_ = true;
    if (type == 3) {
        cutscene_ = true;
        now_ = want_, fadeTicks_ = 0;
        StopStream();
        open_ = false;  // the cutscene's file: not in the PC game
        return;
    }
    want_ = type;
    if (cutscene_) open_ = cutscene_ = false, now_ = type;
    if (!open_) {
        StopStream();
        Open();
    }
}

void RideMusic::Play()
{
    IDirectSoundBuffer* b = song_[playing_];
    if (!b) return;
    Volume();
    b->Play(0, 0, DSBPLAY_LOOPING);
}

void RideMusic::Start(int track)
{
    if (!open_) return;
    if (track_ != track) track_ = track, change_ = true, restart_ = false;
    if (!started_) started_ = true, Play();  // 0x5989f0
    if (held_) held_ = false, Play();        // 0x598a80
}

void RideMusic::Hold()
{
    if (!open_ || !started_ || held_) return;
    if (song_[playing_]) song_[playing_]->Stop();
    held_ = true;
}

void RideMusic::Service()
{
    if (change_) {
        if (song_[playing_]) song_[playing_]->Stop();
        playing_ = track_;
        if (song_[playing_]) song_[playing_]->SetCurrentPosition(0);
        lastVolume_ = 1;  // the other buffer's own volume
        change_ = false, restart_ = true;
    } else if (restart_) {
        if (started_ && !held_) Play();
        restart_ = false;
    }
}

void RideMusic::Volume()
{
    // 0x595150: hundredths of a dB, cut; -10000 below 1e-5
    const float v = std::clamp(overall_ * (music_ * level_), 0.0f, 1.0f);
    const long db = v < 1e-5f ? -10000 : long(std::log10(double(v)) * 2000.0);
    if (db == lastVolume_ || !song_[playing_]) return;
    lastVolume_ = db;
    song_[playing_]->SetVolume(db);
}

void RideMusic::Tick()
{
    if (++service_ >= 8) service_ = 0, Service();  // 15 a second
    if (!asked_ || cutscene_) return;
    auto full = [this] { level_ = target_ = 1; };
    auto fade = [this](int ticks) { up_ = 1, down_ = 1.0f / float(ticks), target_ = 0, fadeTicks_ = ticks; };
    if (wait_ > 0) {
        --wait_;
        if (now_ != next_ && wait_ < 600 - fadeTicks_) {  // the fade is over
            if (next_ == 0) Hold();
            else if (next_ == 1 && now_ == 2) full(), Start(0);
            now_ = next_;
            if (log && fadeTicks_) log("Ride music: %s", now_ ? "the usual music" : "silent");
        }
    } else if (now_ != want_) {
        if (want_ == 0) fade(480);
        else if (now_ == 2) fade(120);  // to the usual music
        else full(), fadeTicks_ = 0, Start(want_ == 2);
        if (log)
            log("Ride music: %s", want_ == 0 ? "fades out (4 s)" : now_ == 2 ? "the chase's fades out (1 s)" :
                                  want_ == 2 ? "the chase's" : "the usual music");
        wait_ = 600, next_ = want_;
    }
    // 0x4a7af0
    if (level_ < target_) level_ = std::min(target_, level_ + up_);
    else if (level_ > target_) level_ = std::max(target_, level_ - down_);
    Volume();
}
