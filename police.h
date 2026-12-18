#pragma once
// The police / felony manager ([0x8ac320], class 0x4313e0, tick 0x431bb0),
// first part: the felony of the player, the crimes that raise it, what the
// police see of him, and when a patrol car is sent (BOOT_TO_MENU section
// 116). Not here yet: the pursuit (0x434dd0), road blocks, officers on foot
// and their guns, the other crimes' sources.
#include <cstdint>
#include <vector>

// One crime of an entry (+0x60 + 0xc i for table A, +0x138 + 0xc i for B):
// "now" is set by its source during the tick and cleared after it.
struct PoliceCrime
{
    bool now = false, on = false;  // +0, +1
    int timer = 0, repeat = 0;     // +4, +8
};

// A police car or officer that looks out (the lists of group 0, +0x13e8 and
// +0x1474): where it is and which way it faces.
struct PoliceUnit
{
    float pos[3] = {}, front[3] = { 0, 0, 1 };
};

class Police
{
public:
    void (*log)(const char* fmt, ...) = nullptr;

    // Level start: cops off in Take A Ride clears group 0's dispatch
    // (0x4313e0: +0x2641).
    void Reset(bool cops);
    // One world tick (120 Hz). gunInHand: on foot with a gun drawn (vtbl
    // +0x8c); inVehicle: the player sits in a car. Returns true when a patrol
    // car is to be sent this tick (0x435db0); policeCars: those in the world.
    bool Tick(const float player[3], bool inVehicle, bool gunInHand, const std::vector<PoliceUnit>& units,
              int policeCars);

    float Felony() const { return felony_; }  // +0x18, 0..1 (the HUD's bar)
    bool Seen() const { return seen_; }       // +0x31
    bool Heard() const { return heard_; }     // +0x32

private:
    void Crimes(PoliceCrime* list, int count, bool tableB);
    void Look(const float player[3], const std::vector<PoliceUnit>& units);

    PoliceCrime a_[18], b_[12];
    float felony_ = 0;              // +0x18
    float raiseA_ = 0, raiseB_ = 0; // +0x1c, +0x20: table A, before / after a table B crime
    float raiseC_ = 0;              // +0x24: table B
    bool afterB_ = false;           // +0x35
    bool seen_ = false, heard_ = false;
    bool wanted_ = false;           // +0x1350: someone's felony above 0
    bool cops_ = true;              // !+0x2641
    int every13_ = 12;              // +0x1354
    int group_ = 1;                 // +0x1358: whose round it is (0 first)
    int dispatch_ = 2880;           // group 0 +0x3a4
    int tick_ = 0;
    float logged_ = -1;
};
