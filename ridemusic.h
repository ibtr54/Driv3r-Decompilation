// The ride's music (section 143): Driv3r.exe's in-game music object
// ([0x8ac48c]; reset 0x4abe90, update 0x4abc20, request 0x4abd90) and the
// stream it plays ([0x8ac2b4], vtable 0x78d718; open 0x598710). The script's
// music node (type 0x76, mpc.h) is the only caller of the request.
//
// Music\NN.XA, named by the level's mood (MUSIC_NAME, mood.h): two songs, 0
// the usual one and 1 the chase's. Header, 0x800 bytes:
//   +0x00 u32 0x92783465     +0x04 u32 channels (2)   +0x08 u32 rate
//   +0x0c u32 1 IMA ADPCM, 0 16-bit PCM
//   +0x10 u32 start[2]       +0x18 u32 size[2]        (bytes of the file)
//   +0x20 u32 bytes per read (2 seconds)   +0x24 u32 ADPCM block size
// An ADPCM block (0x598370): per channel {s16 sample, u16 step index}, the
// first frame; then the left channel's nibbles and the right one's, half of
// the rest each, low nibble first.
// The original reads 2 seconds at a time into a DirectSound buffer of 8, on
// a thread; here every song has a buffer of its own, whole and looped. Both
// loop at the song's end, which is always the end of a read.
//
// States: 0 silent, 1 the usual music, 2 the chase's; a request (0..2) is
// only noted, and the update (1/120 s) acts on it:
//   0 -> 1, 0 -> 2, 1 -> 2  the song at once, at full volume
//   2 -> 1                  the chase's fades out in 1 s, then the usual one
//   1 -> 0, 2 -> 0          a fade of 4 s, then the stream is held
// and after each change the next one waits until 5 s have passed. A song
// that was not the last one starts at its beginning; the same one goes on.
// Request 3 (a cutscene's own sound, AUDIO:MUSIC\IGCSnn.XA) stops the music;
// those files are not in the PC game, so nothing is heard.
// Not here: the user's own music (setting "juke", [0x8ac490]): its data
// pointer is only ever set to 0.
// The pause (section 147): 0x550800 holds the stream, 0x5506d0 lets it go on.
#pragma once

#include <mmsystem.h>
#include <dsound.h>

#include <cstdint>
#include <string>
#include <vector>

class RideMusic
{
public:
    void (*log)(const char*, ...) = nullptr;

    ~RideMusic() { SetDevice(nullptr); }
    void SetDevice(IDirectSound8* ds);     // the sound system's (+0x75c); null: none
    void SetVolume(float overall, float music) { overall_ = overall, music_ = music; }
    void Load(const std::string& path);    // the level's file; the state is reset
    void Reset();                          // 0x4abe90: silent, nothing asked
    void Request(int type);                // 0x4abd90
    void Pause(bool on);                   // 0x550800 / 0x5506d0
    void Tick();                           // 0x4abc20 and the stream's service

    // Decodes one song of a file (whole, 16-bit interleaved).
    static bool Decode(const std::vector<uint8_t>& file, int song, std::vector<int16_t>& pcm, uint32_t& rate, int& channels);

private:
    IDirectSound8* ds_ = nullptr;
    IDirectSoundBuffer* song_[2] = {};
    std::string path_;
    float overall_ = 1, music_ = 1;
    long lastVolume_ = 1;

    // The music object.
    bool open_ = false;     // +0x3d
    bool asked_ = false;    // +0x3e
    bool cutscene_ = false; // +0x3f
    int now_ = 0;           // +0x28
    int want_ = 0;          // +0x2c
    int next_ = 0;          // +0x30
    int wait_ = 0;          // +0x34
    int fadeTicks_ = 0;     // +0x38
    float level_ = 0, target_ = 0, up_ = 1, down_ = 1.0f / 480;  // +0x14..+0x20
    // The stream.
    int track_ = 0;         // +0x85c
    bool started_ = false;  // +0x85d
    bool held_ = false;     // +0x85e
    bool paused_ = false;   // held by the pause
    bool change_ = false;   // +0x85f: another song
    bool restart_ = false;  // +0x860
    int playing_ = 0;       // the buffer in use
    int service_ = 0;       // the 15 Hz service (0x598ab0), in updates

    void Open();
    void Release();
    void StopStream();      // 0x598bd0
    void Start(int track);  // 0x4ac020
    void Hold();            // 0x598a50
    void Service();         // 0x598ab0
    void Volume();          // 0x5986c0
    void Play();
};
