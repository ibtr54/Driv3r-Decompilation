// The drivers of the traffic's cars (BOOT_TO_MENU.md section 108): which of
// the mission's characters drives (0x412a30 -> 0x418220), the seated pose of
// the vehicle's kind ([0x8ac394], 0x44f080) and the hands that follow the
// steering (0x4c8fe0).
//
// A killed driver stays in the seat, slumped (section 110). One who gets out
// (section 112; when and where: traffic.cpp) plays the clips of 0x4d2180:
// start, reach for the door, slam it shut, or start and one without a door;
// by the right side after moving over to the other seat.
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
    bool safe = false;     // vulnerability 0 (+0x1838): cannot be killed
    int deadTicks = 0;     // since then: the slump plays once and stays
    int exit = -1;         // getting out: which clip of the sequence; -1: not
    bool right = false, door = true;  // by the right side; there is a door to shut
    bool roof = false;     // crawls out of a car on its roof (0x61, 0x62, 0x63)
    // already in the seat of its side (0x4d2180's param_4: the seat is the
    // one sat in, +0x10 == +0x12c): no shuffle. A police car's second
    // officer (section 129), whose clips are eADrive_Passenger_Sedan's.
    bool own = false;
    // Pulled out by the player (section 139; 0x4d2180 with 1): 0x46..0x49,
    // eAct_Exit_Vehicle_Forced_One .. _Four; dead only the first.
    bool forced = false;
    float exitTime = 0;    // in that clip, seconds
    // Getting in (0x4cf720, section 129): which clip of 0x39..0x3d (0
    // Enter_Vehicle_ReachForDoor .. 4 EndGettingIn; an open door starts at
    // 3, 0x3c); -1: not. enterFrom: where he stood and his heading less the
    // seat's, blended away in the first 0.3 s (as onfoot.cpp's).
    int enter = -1;
    bool open = false;
    float enterTime = 0, enterFrom[4] = {}, enterLeft = 0;
    // Section 140. thrown: put out by the player (0x41a240's reason 2);
    // tried: this one has gone back to a car once (behaviour +0x420);
    // victim: somebody sits there, whom he pulls out with 0x4f (Hijack)
    // between the second and the third clip (0x4cf720).
    bool thrown = false, tried = false, victim = false;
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
    int PickOfficer(uint32_t random) const;  // 0x4385d0: a police officer
    const CharacterData& Character(int i) const { return file_->characters[size_t(i)]; }
    // The World and skinning matrices (as OnFoot::Draw's) of a driver in a
    // car with this matrix and driver's seat point.
    bool Draw(const Driver& d, int kind, const float car[16], const float seat[3], float world[16],
              std::vector<float>& skin) const;

    // A police car's second officer (DRIVE 10, eADrive_Passenger_Sedan): the
    // seated passenger's pose at the passenger seat point. False: no clip.
    int PassengerPoses() const { int n = 0; for (const ClipBinding& b : passenger_) n += b.clip != nullptr; return n; }
    bool DrawPassenger(const Driver& d, const float car[16], const float seat[3], float world[16],
                       std::vector<float>& skin) const;

    // Getting out (0x4d2180). The clip at a place of the sequence (eAct_: 0
    // Shuffle, 1 Start, 2 Reach_Door, 3 Close_Door, 4 No_Door; on the roof
    // 5, 6, 7 = ExitVehicleUpsideDown1..3; pulled out 8..11 =
    // Exit_Vehicle_Forced_One.._Four, a dead one 12), -1: the end.
    static int ExitClip(const Driver& d, int at);
    float ExitLength(const Driver& d, int kind, int at) const;  // seconds; < 0: no such clip
    // How far the hips have come since the seat, to the left, up and ahead:
    // the clips' root tracks one after the other; the move to the other seat
    // is across, the way between the two (0x4d2ba0).
    void ExitPath(const Driver& d, int kind, const float across[3], int at, float t, float out[3]) const;
    float ExitHeight(const Driver& d, int kind) const;  // of the hips above the feet, at the end
    // A dead one pulled out ends lying: the clip whose end that is; else nullptr.
    const AnimClip* Lying(const Driver& d, int kind) const;
    // frame: the axes, and the place of the hips.
    bool DrawExit(const Driver& d, int kind, const float frame[16], float world[16], std::vector<float>& skin) const;

    // Getting in (0x4cf720; the player's too, onfoot.cpp BeginEnter): the
    // clip at a place of the sequence (0x39 + it), -1: the end. Clips the
    // seat kind lacks (BLOCK) are passed over.
    int EnterClip(const Driver& d, int kind, int at) const;
    float EnterLength(const Driver& d, int kind, int at) const;  // seconds; < 0: none
    // Where the first clip starts, in the seat's frame (x, z), as
    // OnFoot::DoorPoint, and the way the root faces then less the way it
    // faces seated at the end (radians, about up). False: no clip.
    bool EnterStart(int kind, bool open, float local[2], float* yaw = nullptr) const;
    // seat: the seat's frame (the car's axes, at the seat point less
    // OnFoot::kSeatRoot); the clips' root moves the person in it.
    bool DrawEnter(const Driver& d, int kind, const float seat[16], float world[16], std::vector<float>& skin) const;

private:
    int PickFlags(uint32_t mask, uint32_t random) const;  // 0x4c6f30 / 0x4c7050
    struct ExitPart { ClipBinding clip; bool reverse = false; };
    const ExitPart* PartOf(const Driver& d, int kind, int at) const;
    size_t SkeletonOf(const Driver& d) const;
    std::vector<ExitPart> exit_[5][2][13];  // [kind][right][clip], per skeleton
    std::vector<ClipBinding> enter_[5][6];  // [kind][0x39 + clip; 5: 0x4f, Hijack], per skeleton
    struct Clips { ClipBinding pose, steer; };
    const CharacterFile* file_ = nullptr;
    std::vector<Clips> clips_[5][2];  // [kind][reverse], per skeleton
    std::vector<ClipBinding> slump_[5];  // [kind], per skeleton
    std::vector<ClipBinding> passenger_, passengerSlump_;  // per skeleton
};
