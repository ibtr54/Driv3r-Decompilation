// The drivers of the traffic's cars (BOOT_TO_MENU.md section 108): which of
// the mission's characters drives (0x412a30 -> 0x418220), the seated pose of
// the vehicle's kind ([0x8ac394], 0x44f080) and the hands that follow the
// steering (0x4c8fe0).
//
// A killed driver stays in the seat, slumped (section 110). Not here: one who
// gets out of a car that is stuck or damaged (0x4ca4d0): that needs civilians
// who walk.
#pragma once

#include <cstdint>
#include <vector>

#include "anim.h"

// The kinds of driver's seat (0x44f080); the bikes and boats sit otherwise.
enum DriveKind { kDriveSports = 1, kDriveSedan = 2, kDriveFwd = 3, kDriveTruck = 4 };
int DriveKindOf(int vehicle);  // 5 boats, 6 sports bikes, 7 cruisers, 8 scooters

struct Driver
{
    int character = -1;    // CharacterFile::characters; -1: nobody
    bool special = false;  // one at a time (0x413e60)
    bool reverse = false;  // the reversing pose
    float steer = 0.5f;    // the steering clip's phase: 0 full left, 1 full right
    int ticks = 0;
    bool dead = false;     // character state 2 (0x4c1d20)
    int deadTicks = 0;     // since then: the slump plays once and stays
    // 0x4c8fe0, every 4th tick. angle: the car's steering in radians (right
    // +); speed along its nose; drive: the control (negative: reverse).
    void Tick(float angle, float speed, float drive, bool grounded);
};

class Drivers
{
public:
    // The files must outlive this. False: nobody can drive.
    bool Init(const CharacterFile& file, const AnimBank& bank, const AnimLookup& lookup);
    void Clear() { file_ = nullptr; }
    bool Ready() const { return file_ != nullptr; }
    // 0x4c6f30 / 0x4c7050: the character for a car, by a random number.
    int Pick(bool heavy, bool special, uint32_t random) const;
    const CharacterData& Character(int i) const { return file_->characters[size_t(i)]; }
    // The World and skinning matrices (as OnFoot::Draw's) of a driver in a
    // car with this matrix and driver's seat point.
    bool Draw(const Driver& d, int kind, const float car[16], const float seat[3], float world[16],
              std::vector<float>& skin) const;

private:
    struct Clips { ClipBinding pose, steer; };
    const CharacterFile* file_ = nullptr;
    std::vector<Clips> clips_[5][2];  // [kind][reverse], per skeleton
    std::vector<ClipBinding> slump_[5];  // [kind], per skeleton
};
