#pragma once
// The police / felony manager ([0x8ac320], class 0x4313e0, tick 0x431bb0),
// first part: the felony of the player, the crimes that raise it, what the
// police see of him, and when a patrol car is sent (BOOT_TO_MENU section
// 116) and the crimes' sources (section 120). Not here yet: road blocks,
// officers on foot and their guns, the radio reports of unseen crimes
// (0x437540, 0x4a9d70).
#include <cstdint>
#include <functional>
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
    // In: one that may be scored (state not 1 or 3: a dead driver is 3,
    // 0x434292); in the chase of the player (chase vtbl+0x5c, 0x424ea0);
    // a second officer in the car (the car record's +8).
    bool available = true, chasing = false, twoOfficers = false;
    // Section 127, the unit (0x439430: +4 its seat, 0 driver, 1 second
    // officer, 2 on foot; +0xc its car record; +8 set for all but a driver;
    // +0x13 getting in; +0x14 sent out): onFoot (+4 == 2), mayDrive (+8
    // clear: a car's driver), hasCar; of the car: out of action (0x4f6500),
    // slower than 0.1 m/s, stopped on the target (+0x19, 0x4236b0), a
    // second officer in it, alive (+8 and 0x4c1140); gettingIn.
    bool onFoot = false, mayDrive = false, hasCar = false;
    bool carDisabled = false, carSlow = false, arrived = false, passenger = false;
    bool gettingIn = false;
    // Out (section 125): its score for the player this round (+0x2180, 0
    // none) and the allocator's order (0x434dd0: 1 into the chase or on in
    // it, -1 out of it, 0 nothing). Section 127, the tail's: kOut (the
    // driver gets out), kSecondOut, kGetIn (into the car as its driver).
    enum { kNone = 0, kOut = 1, kSecondOut = 2, kGetIn = 3 };
    float score = 0;
    int order = 0, action = kNone;
};

// What the road lookup 0x4172e0 (0x4121a0 -> 0x403010: the nearest lane of
// the road graph's cells around the point) gives for the crimes: the lane's
// road, how far the point is from the lane, where along the road (t, 0..1
// of its length) and whether the lane is driven from its end (back lanes).
struct PoliceRoad
{
    bool found = false;
    float distance = 1e6f, t = 0.5f;
    bool reversed = false;
    float dir[3] = { 0, 0, 1 };      // 0x42f7e0: the road's direction at t
    bool fast = false;               // road +0x1b bit 0
    int light[2] = { -1, -1 };       // road +0x14 / +0x15: the light groups at its start / end
    int lightIndex[2] = { 0, 0 };    // +0x16 / +0x17
};

class Police
{
public:
    void (*log)(const char* fmt, ...) = nullptr;
    // The road lookup (above) and a light's state (0 red, 1 green, 2 amber;
    // -1: none), from the road graph (traffic.h).
    std::function<PoliceRoad(const float p[3])> roadAt;
    std::function<int(int group, int index)> lightState;

    // Level start: cops off in Take A Ride clears group 0's dispatch
    // (0x4313e0: +0x2641).
    void Reset(bool cops);
    // One world tick (120 Hz). gunInHand: on foot with a gun drawn (vtbl
    // +0x8c); inVehicle: the player sits in a car. Returns what 0x435db0
    // sends this tick (section 126): kSendNone, kSendPatrol, kSendChaser (a
    // car for his chase) or kSendRoadBlock (a road block ahead of him, else
    // a car for his chase); policeCars: the police patrol cars in the world.
    // speed: the car's speed (m/s), forward: its forward axis (in a car);
    // viewVel: the view's velocity (x, z; [0x8ac460] +0xf38, here the
    // player's), smoothed every round (+0x2628, 0x433fd0).
    // The units' scores and orders are written in group 0's rounds (every
    // 26 ticks: 0x434230 and 0x434dd0).
    enum { kSendNone = 0, kSendPatrol = 1, kSendChaser = 2, kSendRoadBlock = 3 };
    int Tick(const float player[3], bool inVehicle, bool gunInHand, std::vector<PoliceUnit>& units,
             int policeCars, float speed = 0, const float* forward = nullptr, const float* viewVel = nullptr);
    // +0x2628: the view's velocity, smoothed (x, z)
    const float* ViewDrift() const { return drift_; }
    // Section 127, before Tick: the target's state for the allocator's tail
    // (the entry's target +0x18: 2 on foot; his vehicle, out of action by
    // 0x4f6500).
    void TargetState(bool onFoot, bool carWorks) { targetOnFoot_ = onFoot, targetCar_ = carWorks; }
    // 0x435db0: an officer put at a road block (+0x15 = 1) takes one off his
    // want (+0x217a, a byte, unchecked).
    void OfficerPlaced() { --want_; }

    // The events (main vtbl 0x7804a8). Each counts only while the player is
    // seen or heard (+0x31 / +0x32), as the handlers test.
    // +0xdc (0x433180, from the contact callback 0x44a820): the player's car
    // and another; J the impulse. otherPolice: a police car; chasing: one in
    // the pursuit (no crime then, a wait of (|J| 0.01)^2 x 0.025 ticks).
    // Else the faster car is the culprit: A0 for (|J| 0.01)^2 up to 2000, A1
    // to 10000, A2 above.
    void CarHit(const float J[3], float ownSpeed, float otherSpeed, bool otherPolice, bool chasing);
    // +0xe0 (0x4336b0): the player's car against the world: (|J| 0.01)^2
    // above 1000: A7 up to 10000, A8 above.
    void WorldHit(const float J[3]);
    // +0xe4 (0x4337c0): the player's car runs into a person: A4, an officer A6.
    void PersonHit(bool officer);
    // +0xe8 (0x433a20): a shot fired, B1; +0xec / +0xf0 (0x433a80): a shot
    // hit a car, a prop or a person, B2.
    void ShotFired();
    void ShotHit();
    // +0xf4 (0x433ad0): a person attacked (here: shot). Alive: B3, an officer
    // B4; dead: B5, an officer B6. An officer counts even unseen.
    void Attack(bool officer, bool dead);
    // +0xf8 (0x433c90): the grenade launcher fired, B7.
    void Grenade();
    // 0x434dd0: a car was given to the chase of the player while he has been
    // wanted under 60 ticks (+0x28): A17's limit +0x2a = max(0x140,
    // (2 x int(speed) & 0xffff) x 32), twice his speed (vtbl+0x18).
    void ChaseJoined(float speed);

    float Felony() const { return felony_; }  // +0x18, 0..1 (the HUD's bar)
    bool Chased() const { return chased_; }   // +0x33, a car after him (the watch of kind 9)
    bool Seen() const { return seen_; }       // +0x31
    bool Wanted() const { return wanted_; }   // +0x1350 (vtbl+0xd4), the map's marks flash
    // Section 128: the gun an officer made now gets (0x438850 on the list at
    // +0x16e8: 1 from 0x4317a5; 0x434230 swaps it for 4 while he is seen,
    // +0x2640, and back).
    int OfficerGun() const { return shotgun_ ? 4 : 1; }
    bool Heard() const { return heard_; }     // +0x32

private:
    void Crimes(PoliceCrime* list, int count, bool tableB);
    void Look(const float player[3], const float* forward, std::vector<PoliceUnit>& units);
    void Allocate(std::vector<PoliceUnit>& units, float speed);

    PoliceCrime a_[18], b_[12];
    float felony_ = 0;              // +0x18
    float raiseA_ = 0, raiseB_ = 0; // +0x1c, +0x20: table A, before / after a table B crime
    float raiseC_ = 0;              // +0x24: table B
    bool afterB_ = false;           // +0x35
    bool seen_ = false, heard_ = false;
    bool shotgun_ = false;  // +0x2640
    bool wanted_ = false;           // +0x1350: someone's felony above 0
    int limit_ = 0xc80;             // +0x2a: A17's speed limit x 32
    int wantedTicks_ = 0;           // +0x28: ticks with a felony above 0
    int wait_ = 0;                  // +0x1d2: no contact crimes while above 0
    int lost_ = 0;                  // +0x2e: ticks left since a unit last scored him (2400)
    bool chased_ = false;           // +0x33: a car was given to his chase or kept in it
    bool raised_ = false;           // +0x34: a crime raised the felony this round
    uint8_t want_ = 0;              // +0x217a: the officers still wanted (a byte)
    bool open_ = false;             // +0x2170 != 0: his chase takes more cars
    bool onRoad_ = false;           // +0x1ce: on a road (the last lookup)
    bool fastRoad_ = false;         // +0x1c8: that road's +0x1b bit 0
    bool wrongWay_ = false;         // +0x1d0
    bool cops_ = true;              // !+0x2641
    int every13_ = 12;              // +0x1354
    int group_ = 1;                 // +0x1358: whose round it is (0 first)
    int dispatch_ = 2880;           // group 0 +0x3a4
    float drift_[2] = {};           // +0x2628 / +0x262c
    bool targetOnFoot_ = false, targetCar_ = false;
    float target_[3] = {}, targetSpeed_ = 0;
    void Tail(PoliceUnit& u);
    uint32_t seed_ = 0x1e22b;       // stand-in for the generator +0x25e0 (seeded 0x1e22b, 0x4384a9)
    int tick_ = 0;
    int crimeLog_ = 0;
    float logged_ = -1;
};
