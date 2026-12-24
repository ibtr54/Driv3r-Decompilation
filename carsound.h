// The cars' sounds (BOOT_TO_MENU.md sections 115, 119): the doors and the
// police siren; and the pickups' (section 145).
//
// Data: SOUNDS\<city>.VSB (loaded by 0x4aa100 into [0x8ac494], vtbl
// 0x7850ac, parser 0x4af000): "81SV", u32 records offset, u32 count, u32
// bank list offset; records of 0x120 bytes, +0 u32 vehicle id (0x4aef80
// looks the id up; no record: the car has no sounds). The bank list is
// u8 count, u8 bank[] of SOUND.GSD, reserved with the file.
// A car's sound object (pool of 12 at [0x8afa24]+0x64, vtbl 0x788900, set by
// 0x511780 into the car +0x1028) returns pointers into its record; a sound
// is 3 bytes {i8 bank, i8 sample, i8 volume in %}: vtbl+0x1c the door opening
// (+0xda), vtbl+0x20 the slam (+0xdd). Bank -1: none.
//
// Slots ([0x8ac468], 8 of 0x6c8 bytes, 0x4ae7d0): every 20 world ticks
// (0x4ae890, counter +0x3644) the 8 cars nearest the listener within 150 m
// (0x50e470, in x and z) keep or take a slot; a car not among them keeps
// it for 20 more rounds (+0x6c0). Taking a slot (0x4acea0) fails without a
// record. Door sounds go into one handle per slot (+0x4c8): 0x4aec90 (open)
// and 0x4aed20 (slam) start a sound only while that handle is empty
// (0x4ac2f0), so a slam while the opening still sounds is not heard.
//
// The siren (section 119): the slot update 0x4adae0 reads the car's sound
// state (vtbl+0x48, 0x4f6870 for a car): +0x7e is set while the light bar
// is on (car +0x24a4) and +0x1f63 is clear. Then it starts, once, the
// record's +0xb4 sound (vtbl+8, 0x510c80; 4 bytes {bank, sample, volume %,
// 1 = looping}) on the slot's handle +0x1fc at volume x 1.0, and stops it
// when the flag goes off. For other cars +0xb4 is the horn (bank 12); for
// the police cars 9 and 89 it is bank 63 sample 0 looping (24 % / 75 %).
//
// The sound (0x5971a0 / 0x594da0): volume = the percent x 0.01 x the
// categories 3 (overall) and 0 (effects); DirectSound 3D with min distance
// 5, max distance 100 (0x595d00), at the car's place and velocity (slot
// +0x698 / +0x6a8). One that is farther than 100 m from the listener is
// stopped (0x594da0 -> 0x594cc0). The listener (0x596740 every 5 ticks,
// 0x596a60): the camera's matrix, front = -row 2, top = -row 1, velocity =
// its motion per tick x 120 (0x539fc0). Rolloff, distance and Doppler
// factors are never set: DirectSound's defaults (1).
//
// The pickups' sounds (section 145): SOUNDS\GAMEDATA.DAT ("32SG", loaded at
// 0x4aa9f1), 3 bytes {i8 bank, i8 sample, i8 volume in %} each. A gun: the
// file's +0x28 (0x4ab150 -> [0x8ac478]+4), 0x4ab8c0 on the handle +0x51c,
// only while that is empty. Health: the block at the file's +0x4c, its +4
// (0x4a7f80 -> [0x8ac46c]+0xc), 0x4a81d0 on the handle +0x64, which is
// stopped first (0x4ac3a0). Neither has a place: flag 0x10 is not set, and
// a sample with the flag 0x81 gets a buffer without 3D (0x597b7b: 0x400e0).
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct CarSoundCar
{
    const void* key = nullptr;  // the car, as the caller knows it
    int id = 0;                 // vehicle id (VehicleData::id)
    float pos[3] = {}, vel[3] = {};
    bool siren = false;         // the sound state's +0x7e: the light bar is on
};

class CarSounds
{
public:
    // A sample of SOUND.GSD: 16-bit mono PCM and its rate. False: none.
    std::function<bool(int bank, int sample, std::vector<uint8_t>& pcm, uint32_t& rate)> sample;
    void (*log)(const char* fmt, ...) = nullptr;

    bool Load(const std::string& vsb);  // false: no such file
    void Clear();
    // The game's DirectSound object (nullptr: no sound), and the volumes
    // of categories 3 and 0, 0..1.
    void SetDevice(IDirectSound8* ds);
    void SetVolume(float overall, float effects) { overall_ = overall, effects_ = effects; }
    // One world tick (0x4aabd0): camera = the listener's matrix (row 3 the
    // place); cars = every car there is.
    void Tick(const float camera[16], const std::vector<CarSoundCar>& cars);
    // 0x4aec90 / 0x4aed20
    void DoorOpen(const void* key) { Door(key, 0xda, "open"); }
    void DoorSlam(const void* key) { Door(key, 0xdd, "slam"); }

    // Section 145: GAMEDATA.DAT; false: missing. The two pickup sounds.
    bool LoadGameData(const std::string& dat);
    void PickupGun();     // 0x4ab8c0
    void PickupHealth();  // 0x4a81d0

    // The pause (section 147): 0x596b90 holds every sound, 0x596ca0 lets
    // them go on where they were.
    void Hold(bool on);
    // The game's slow motion (0x54de10: the manager's +0x98, 0x596670): the
    // pitch of every sound but the music.
    void SetPace(float pace);

    int started = 0, dropped = 0;  // for the log

    ~CarSounds() { Clear(); SetDevice(nullptr); }

private:
    struct Record { int id; uint8_t bytes[0x120]; };
    struct Voice
    {
        IDirectSoundBuffer* buffer = nullptr;
        IDirectSound3DBuffer* spatial = nullptr;
        DWORD rate = 0;  // the sample's own
        DWORD held = 0;  // Hold: 1 + the flags to play it with again
        void Stop();
    };
    struct Slot
    {
        const void* key = nullptr;
        const Record* record = nullptr;
        int keep = 0;        // +0x6c0
        float pos[3] = {}, vel[3] = {};
        Voice door;          // +0x4c8
        Voice siren;         // +0x1fc
        float volume = 0;    // the record's share
    };
    struct Sample { int bank, index; bool flat; uint32_t rate; std::vector<uint8_t> pcm; IDirectSoundBuffer* master = nullptr; };
    struct Flat { int8_t bank = -1, index = -1, percent = 0; Voice voice; };  // a sound without a place

    void Door(const void* key, int at, const char* what);
    // 0x5971a0 + 0x496410: the record's sound at +at on a voice; false: none
    bool Start(Slot& slot, Voice& voice, int at, const char* what);
    void Refresh(const std::vector<CarSoundCar>& cars);
    void Listener();
    void StartFlat(Flat& f, const char* what);
    IDirectSoundBuffer* MasterOf(int bank, int index, bool flat, uint32_t& rate);
    void ReleaseSamples();

    std::vector<Record> records_;
    Slot slots_[8];
    int refresh_ = 1;     // +0x3644
    int phase_ = 0;       // root +0x94
    float camera_[16] = {}, listen_[16] = {}, camPrev_[3] = {}, camVel_[3] = {}, listenVel_[3] = {};
    bool haveCamera_ = false;
    std::vector<Sample> samples_;
    Flat gun_, health_;  // [0x8ac478] +0x51c, [0x8ac46c] +0x64
    IDirectSound8* ds_ = nullptr;
    IDirectSoundBuffer* primary_ = nullptr;
    IDirectSound3DListener* listener_ = nullptr;
    float overall_ = 1, effects_ = 1;
    float pace_ = 1;
};
