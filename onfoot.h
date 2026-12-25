// The player on foot (BOOT_TO_MENU.md section 106): the character's actions
// and their animations, the movement, the guns.
//
// From the game's code:
//   0x4c6420  the player's controls -> the locomotion 0x449ff0, the weapon
//             handler 0x444b80, jump and crouch / roll
//   0x449ff0  locomotion: both axes smoothed by 0.1 per tick, eight sectors
//             (0x449e20) with a walking action (0.01..0.5) and a running one
//             (0.5..4); it asks for the velocity (-x, 0, y) (7 - 3 |x| / 120)
//             / 120 per tick; the turn 0x44a310 x 0.00488692 per tick
//   0x4c4310  takes that velocity when no jump runs (swimming: x 0.1, x 0.4
//             forwards); 0x4c2a90 clears it while crouched or rolling
//   0x4c39e0  play an action: refused while a running one has at least its
//             priority (table 0x7a1688)
//   0x4c4c40  movement: the asked velocity, or without one the clip's root
//             motion, turned by the heading; in the air the vertical speed
//             loses 0.125 m/s per tick, above 5 m/s x 0.995 per tick
//   0x4c2400 / 0x4c2520 / 0x4c0670  the jumps and their states
//   0x4c2a90  crouch and roll
//   0x4c55e0  the ground under the feet, steps down and falling
//   0x4c0ae0  the damage of a fall
//   0x4d4f70  the weapon table; 0x4d5950 / 0x4d5980 fire and reload
// Stand-ins are marked where they are.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "anim.h"
#include "camera.h"
#include "collision.h"

// The weapon table (0x4d4f70: 11 records of 0x2c bytes and the damage by
// distance, 5 floats each; 0x4d5770 picks the first band whose limit is
// beyond the distance: 10, 50, 100, 150, 200 m, none further). Types 0..8
// are the guns; their model in Guns\Guns.Cpr has the same number.
struct GunType
{
    int clip;          // +0x04
    int rate;          // +0x0c, rounds a minute (the gun's +0xc, 0x4d56e0; the officers' fire, 0x41c17a)
    int carry;         // +0x18: 3 single right, 5 two-hander, 6 rifle, 8 grenade launcher
    int model;         // +0x1c
    float range;       // +0x20, metres
    float interval;    // +0x24, seconds between shots
    bool automatic;    // +0x28
    float damage[5];   // share of the full health per bullet
    int pellets;       // 0x5277a0: 5 for type 4, else 1
};
constexpr int kGuns = 9;
const GunType& GunInfo(int type);
float GunDamage(int type, float distance);

// The eAct_ numbers used here (the table at 0x7a1688 is indexed by them).
enum FootAction
{
    kActIdle = 2, kActWalk = 4, kActWalkBack = 5, kActRun = 6, kActRunBack = 7,
    kActTurnLeft = 8, kActTurnRight = 9, kActStepRight = 10, kActStepLeft = 11,
    kActRunJump = 12, kActRunLand = 13, kActRunAir = 14, kActJumpStart = 15, kActJumpAir = 17, kActJumpLand = 18,
    kActCrouch = 0x24, kActStandUp = 0x25, kActRollStart = 0x26, kActRollContinue = 0x27,
    kActRollEnd = 0x28, kActRollAbort = 0x29,
    kActDieFall = 0x34, kActDieFallGetUp = 0x35, kActHitByCar = 0x36,
    kActEnterReach = 0x39, kActEnterOpen = 0x3a, kActEnterReady = 0x3b, kActEnterStart = 0x3c, kActEnterSeated = 0x3d,
    kActPassReach = 0x3e, kActPassOpen = 0x3f, kActPassStart = 0x40, kActPassSeated = 0x41, kActPassShuffle = 0x42,
    kActHijack = 0x4f, kActHijackDead = 0x50,
    kActExitStart = 0x43, kActExitSlam = 0x45,
    kActForced1 = 0x46, kActForced4 = 0x49,  // Exit_Vehicle_Forced_One .. _Four (section 140)
    kActBale1 = 0x59, kActBale2 = 0x5a, kActBale3 = 0x5b, kActBale4 = 0x5c,
    kActExitRoof1 = 0x61, kActExitRoof3 = 0x63,  // ExitVehicleUpsideDown1..3
    kActReachIn = 0x84, kActPullOut = 0x85, kActReachIn2 = 0x86, kActPullOut2 = 0x87,
    kActReload = 0x8a, kActExitNoDoor = 0x9e,
};
const char* FootActionName(int action);  // the lookup's name, "" when not listed

struct FootInput
{
    float strafe = 0, move = 0;    // controls 0x2a, 0x29 (-1..1; right, forward)
    float lookX = 0, lookY = 0;    // controls 0x2c, 0x2d (right, up)
    float mouseX = 0, mouseY = 0;  // controls 0x2e, 0x2f: counts since the last tick
    bool jump = false, crouch = false, draw = false, shoot = false, toggle = false, reload = false;
};

// A box the character cannot enter (the player's car): row-vector matrix.
struct FootObstacle
{
    float matrix[16];
    float half[3];
    float vel[3];
};

struct FootShot
{
    int gun;
    float from[3], dir[3];
};

class OnFoot
{
public:
    // dam: the mission's model file, for "tanner"; the clip bank and lookup.
    bool Init(const std::vector<uint8_t>& dam, const std::vector<uint8_t>& bank, const std::vector<uint8_t>& lookup,
              const CollisionWorld* world, const CityGround* ground, float waterHeight);
    bool Ready() const { return ready_; }
    const CharacterData& Character() const { return character_; }
    // The files, for the other characters (drivers.h).
    const CharacterFile& File() const { return file_; }
    const AnimBank& Bank() const { return bank_; }
    const AnimLookup& Lookup() const { return lookup_; }

    void Place(const float feet[3], float heading);
    // One 1/120 s tick on foot.
    void Tick(const FootInput& in, const std::vector<FootObstacle>& obstacles);

    // In a vehicle. seat: the car's axes (rows) and the point on the car's
    // y axis kSeatRoot below the driver's seat point (part type 3, id 10:
    // 0x4ccd70), the frame of the sedan clips' root tracks.
    // Section 139. kind: how one sits in this vehicle (drivers.h DriveKind,
    // 0x44f310), for every clip below. right: by the passenger's side, then
    // over to the driver's seat. victim: who sits there: 1 somebody alive, 2
    // somebody dead. (0x46ce70 decides, 0x4cf720 makes the list.)
    struct EnterWay { int kind = 2; bool right = false, open = false; int victim = 0; };
    void SetKind(int kind);
    int Kind() const { return way_.kind; }
    const EnterWay& Way() const { return way_; }
    // Getting in by the right: the seat frame is the passenger's.
    bool ByTheRight() const { return where_ == Where::Entering && way_.right; }
    // The height of the seated clip's root: the frame is this far below the seat.
    float SeatRoot() const { return seatRoot_; }
    void SitIn();                                              // seated at once
    // way.open: the door is missing or already open. across: from the
    // passenger's seat to the driver's, metres (the shuffle's way).
    void BeginEnter(const float seat[16], const EnterWay& way, float across = 0);
    // 0x43..0x45, open 0x43, 0x9e; or out of a moving car 0x59..0x5c; roof:
    // crawling out of a car on its roof, 0x61..0x63 (0x4d2180; the caller
    // then gives a level seat frame on the ground, 0x4d2b00)
    void BeginExit(const float seat[16], const float vel[3], bool open, bool roof = false);
    // Pulled out by another (section 140): 0x46..0x49, 0x4d2180 with 1.
    void BeginForced(const float seat[16]);
    bool Forced() const { return forced_; }
    bool Crawling() const { return roof_; }
    int VehicleStep() const { return step_; }  // the clip of getting in or out that runs, or the last one that did
    // right: the frame at the passenger's seat, for ByTheRight.
    void TickVehicle(const float seat[16], const float right[16] = nullptr);
    enum class Where { Foot, Entering, Seated, Leaving };
    Where State() const { return where_; }
    // Where the entering clips start, in the world.
    void DoorPoint(const float seat[16], float out[3], const EnterWay& way);
    static constexpr float kSeatRoot = 0.57f;  // the seated clips' root height

    // Plays the clips of the character's lookup lines one after the other
    // (program addition); nullptr: not possible now.
    const char* ShowNext();

    // The frame's draw: between the last two ticks by f.
    void Draw(float f, float world[16], std::vector<float>& skin, int& gunModel, float gunWorld[16]) const;
    // Section 153: the game's camera on foot (camera.h) or, with nearView
    // (program addition, a key switches), the nearer one over his shoulder.
    void Camera(float f, float eye[3], float& yaw, float& pitch) const;
    static inline bool nearView = false;
    void StartCamera();
    void TickCamera(const std::vector<FootCamera::Box>& boxes);
    // How far the aim is above level.
    float AimPitch() const;
    // Section 152: the aim, which the crosshair shows and the shots follow
    // (0x5379c0, 0x4be0b0, 0x4c13e0): the camera's direction 0.1 rad up, from
    // the camera's line level with him. point: 20 m along it (0x4c1a70).
    void Aim(float from[3], float dir[3], float point[3] = nullptr) const;

    std::vector<FootShot> shots;     // fired since the last clear
    float pos[3] = {}, heading = 0;
    float pitch = 0;                 // up from the start's look angle: 0.2 - (+0x1568)
    float velocity[3] = {};          // m/s, world
    float health = 1.0f;
    float sensitivity = 0.5f;        // the profile's look sensitivity (+0x17c) x 0.01
    bool dead = false;

    struct Gun
    {
        int loaded = 0, ammo = 0, cooldown = 0;
        bool owned = false, endless = false;  // endless: +0x24, the spare rounds stay (999)
    };
    Gun guns[kGuns];
    int gun = -1;                    // in the hand
    // 0x4c4470 (case 0) and 0x4c5f80, a level's start: only gun 0, endless,
    // and five spare clips with every other type in `found`; then the one to
    // choose. endless: the ammunition cheat.
    void StartGuns(const bool found[kGuns], bool endless);
    // 0x4cdcc0: clips for a gun he has, or the gun with a full clip and the
    // clips. True: he had it.
    bool Give(int type, int clips, bool endless);
    // 0x4ce020: the best gun is chosen; one in the hand gives way to it
    // (0x4c12f0).
    void ChooseBest();
    // The gun chosen (the character's +0x1638): in the hand, on its way there,
    // or the one a draw would take. -1: none.
    int Chosen() const;
    // 0x41c320's arrest (section 131): the action GetArrested (0xac, queued
    // by 0x41a960 for the target; eAct_GetArrested = male_arrested,
    // eAnimFlag_Overlay; priority 0 in 0x7a1688) over the body; a draw or
    // a reload under way gives way to it. False: not on foot, or no clip.
    bool Arrested();
    int Action() const { return body_.action; }
    int JumpState() const { return jump_; }
    int CrouchState() const { return crouch_; }
    bool Swimming() const { return swim_; }
    bool Reloading() const { return reloading_; }
    // 0x4c1d20's last part: health - amount; at none he dies (section 128:
    // public for the officers' bullets).
    void Hurt(float amount);
    std::string lastClip;

private:
    struct Play
    {
        ClipBinding clip;
        uint32_t flags = 0;
        float t = 0;
        int action = 0;
        bool Done() const;
        float Time() const;
        void Advance(float dt);
    };
    bool MakePlay(int act, Play& out) const;
    bool PlayBody(int act, bool force = false);
    bool PlayOver(int act);
    void Start(const Play& p);
    bool SeatClip(ClipBinding& clip) const;
    void BodyPose(Pose& out) const;
    void FullPose(Pose& out) const;
    void RootStep(float out[3]);
    void Locomotion(const FootInput& in);
    void JumpTick(const FootInput& in);
    void CrouchTick(bool held);
    void GunTick(const FootInput& in);
    void Fall();
    void Collide(const std::vector<FootObstacle>& obstacles);
    bool Ground(float& height) const;
    void Commit();
    const char* Carry() const;
    void BarrelPitch(const char* set, bool crouched, float out[5]) const;
    void DropGun();
    bool Usable(int type) const;  // 0x4ce120

    bool ready_ = false;
    CharacterFile file_;
    CharacterData character_;
    const Skeleton* skeleton_ = nullptr;
    AnimBank bank_;
    AnimLookup lookup_;
    const CollisionWorld* world_ = nullptr;
    const CityGround* ground_ = nullptr;
    float water_ = -1000;

    Where where_ = Where::Foot;
    Play body_;
    Pose from_ = {};              // the pose the running clip fades in from
    float fade_ = 1;
    Play over_;                   // draw, reload
    bool overOn_ = false;
    float overWeight_ = 0;
    float axis_[2] = {};          // controller +0x4a0 / +0x498: smoothed strafe, move
    float ramp_[2] = { 1, 1 };    // +0x4a8 / +0x4ac
    float want_[2] = {};          // +0x14e4 / +0x14ec: the asked velocity x / z, metres per tick

    int jump_ = 0, jumpKind_ = 0, air_ = 0, land_ = 0;  // +0x1660, +0x1664, +0x166c, +0x1670
    float drop_ = 0;              // +0x169c
    bool jumpHeld_ = false, swim_ = false;
    // +0x170c, +0x171c, +0x1720, +0x1724, +0x1728
    int crouch_ = 0, rollStart_ = kActRollStart, rollEnd_ = kActRollEnd, rollAbort_ = kActRollAbort, rollWait_ = 0;

    int switch_ = 0, target_ = -1, lastGun_ = 0;  // 0 none, 1 reaching in, 2 pulling out
    int change_ = -1;             // chosen by ChooseBest with another in the hand
    bool reloading_ = false, toggleHeld_ = false, drawHeld_ = false, shootHeld_ = false, reloadHeld_ = false;
    int aimTicks_ = 0;            // +0x1738: 1..240 after a shot
    float aimWeight_ = 0, recoil_ = 1;
    float barrel_[2][2][5] = {};  // [two-handed][crouched]: the barrel's pitch at -1, -0.5, 0, 0.5, 1

    float seat_[16] = {};
    int step_ = 0;
    EnterWay way_;
    std::vector<int> steps_;   // the clips of getting in
    size_t stepAt_ = 0;
    float seatRoot_ = kSeatRoot, across_ = 0;
    static std::vector<int> EnterSteps(const EnterWay& way);  // 0x4cf720
    bool NextStep();           // the next one that has a clip; false: none left
    bool open_ = false;  // the door, while getting out
    bool bale_ = false;
    bool roof_ = false;  // 0x61..0x63
    bool forced_ = false;  // 0x46..0x49
    bool NextForced();
    float offset_[4] = {}, offsetLeft_ = 0;  // getting in: from where the player stood to the door (stand-in)
    float baleVel_[3] = {};
    size_t show_ = 0;
    bool showing_ = false;

    float swimLine_ = 1.25f;  // the surface above the feet while swimming
    struct Shown { float world[16]; std::vector<float> skin; float gunWorld[16]; float pos[3]; float pitch, heading; float hip[3]; };
    Shown now_ = {}, before_ = {};
    FootCamera camera_;
    float rise_ = 1.0625f, sink_ = 0;  // his place above his feet; how fast it comes down
    void CameraPlace(float place[3]) const { place[0] = pos[0], place[1] = pos[1] + rise_, place[2] = pos[2]; }

public:
    // The character's own place (+0x3b0, vtbl+4): his pelvis; also seated.
    const float* Hip() const { return now_.hip; }
};
