// The player on foot, see onfoot.h.
#include "onfoot.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
const float kTick = 1.0f / 120.0f;
const float kPi = 3.14159265f;
const float kLookDown = 0.2f;  // the look angle at the start, positive down (0x4c4470: +0x1568)
const float kAimUp = 0.1f;     // the aim above the camera's direction (0x5379c0)
// The lookup's name of the model files' first skeleton.
const char* const kSkeleton = "male";
// Stand-ins: how long a clip fades in and an overlay comes and goes (the
// game's blend times are not decoded).
const float kFade = 0.15f, kOverFade = 0.1f;
const float kRadius = 0.4f;  // the character's shape, standing (0x4c3bc0: +0x1524; crouched 0.45)

const float kThird = 1.0f / 3.0f;
const GunType kGunTable[kGuns] = {
    { 17, 200, 3, 0, 60.0f, 0.1f, false, { kThird, kThird, kThird, kThird, kThird }, 1 },
    { 10, 200, 3, 1, 70.0f, 0.1f, false, { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f }, 1 },
    { 10, 200, 3, 2, 50.0f, 0.1f, false, { kThird, kThird, kThird, kThird, kThird }, 1 },
    { 30, 800, 6, 3, 90.0f, 0.05f, true, { kThird, kThird, kThird, kThird, kThird }, 1 },
    { 8, 60, 5, 4, 20.0f, 0.4f, false, { 2 * kThird, kThird, kThird, kThird, kThird }, 5 },
    { 32, 600, 3, 5, 80.0f, 0.1f, true, { kThird, kThird, kThird, kThird, kThird }, 1 },
    { 60, 1100, 3, 6, 30.0f, 0.05f, true, { 0.266667f, 0.266667f, 0.266667f, 0.266667f, 0.266667f }, 1 },
    { 60, 550, 6, 7, 130.0f, 0.1f, true, { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f }, 1 },
    { 1, 30, 8, 8, 1234.5f, 0.5f, false, { kThird, kThird, kThird, kThird, kThird }, 1 },
};

struct ActionName { int id; const char* name; };
const ActionName kNames[] = {
    { 2, "Idle" }, { 4, "Walk" }, { 5, "WalkBack" }, { 6, "Run" }, { 7, "RunBack" }, { 8, "Turn_Left" },
    { 9, "Turn_Right" }, { 10, "Step_Right" }, { 11, "Step_Left" }, { 12, "Run_Jump" }, { 13, "Run_Land" },
    { 14, "Run_Air" }, { 15, "JumpOnSpot_Start" }, { 16, "JumpShort_Start" }, { 17, "JumpOnSpot_Air" },
    { 18, "JumpOnSpot_Land" }, { 0x13, "JumpRunStart_Left45" }, { 0x14, "JumpRunStart_Right45" },
    { 0x15, "JumpRunAir_Left45" }, { 0x16, "JumpRunAir_Right45" }, { 0x17, "JumpRunEnd_Left45" },
    { 0x18, "JumpRunEnd_Right45" }, { 0x19, "Run_Back_Strafe_Left" }, { 0x1a, "Run_Back_Strafe_Right" },
    { 0x1b, "Run_Forward_Right" }, { 0x1c, "Run_Forward_Left" }, { 0x1d, "Run_Strafe_Left" },
    { 0x1e, "Run_Strafe_Right" }, { 0x1f, "Walk_Forward_Right" }, { 0x20, "Walk_Forward_Left" },
    { 0x21, "Walk_Back_Right" }, { 0x22, "Walk_Back_Left" }, { 0x24, "Crouch" }, { 0x25, "StandUp" },
    { 0x26, "RollStart" }, { 0x27, "RollContinue" }, { 0x28, "RollEnd" }, { 0x29, "RollAbort" },
    { 0x2a, "RollStart_Left" }, { 0x2b, "RollEnd_Left" }, { 0x2c, "RollAbort_Left" }, { 0x2d, "RollStart_Right" },
    { 0x2e, "RollEnd_Right" }, { 0x2f, "RollAbort_Right" }, { 0x34, "Die_Fall" }, { 0x35, "Die_Fall_Get_Up" },
    { 0x36, "Hit_By_Car" }, { 0x39, "Enter_Vehicle_ReachForDoor" }, { 0x3a, "Enter_Vehicle_OpenDoor" },
    { 0x3b, "Enter_Vehicle_ReadyToEnter" }, { 0x3c, "Enter_Vehicle_StartGettingIn" },
    { 0x3d, "Enter_Vehicle_EndGettingIn" }, { 0x3e, "Enter_Vehicle_Pass_ReachForDoor" },
    { 0x3f, "Enter_Vehicle_Pass_OpenDoor" }, { 0x40, "Enter_Vehicle_Pass_StartGettingIn" },
    { 0x41, "Enter_Vehicle_Pass_EndGettingIn" }, { 0x42, "Enter_Vehicle_Pass_Shuffle" }, { 0x4f, "Hijack" },
    { 0x50, "Hijack_Dead" }, { 0x43, "Exit_Vehicle_StartExit" }, { 0x44, "Exit_Vehicle_ReachForDoor" },
    { 0x9e, "Exit_Vehicle_NoDoor" }, { 0x46, "Exit_Vehicle_Forced_One" }, { 0x47, "Exit_Vehicle_Forced_Two" },
    { 0x48, "Exit_Vehicle_Forced_Three" }, { 0x49, "Exit_Vehicle_Forced_Four" },
    { 0x45, "Exit_Vehicle_SlamDoorShut" }, { 0x59, "ExitVehicleBale1" }, { 0x5a, "ExitVehicleBale2" },
    { 0x5b, "ExitVehicleBale3" }, { 0x5c, "ExitVehicleBale4" }, { 0x61, "ExitVehicleUpsideDown1" },
    { 0x62, "ExitVehicleUpsideDown2" }, { 0x63, "ExitVehicleUpsideDown3" }, { 0x84, "ReachIn" }, { 0x85, "PullOut" },
    { 0x86, "ReachIn_TwoHander" }, { 0x87, "PullOut_TwoHander" }, { 0x8a, "Reload" }, { 0xac, "GetArrested" },
};

// 0x7a1688 (the actions not listed have 0).
int Priority(int a)
{
    if (a >= 0x8e && a <= 0x91) return 4;
    if (a == 0x34) return 3;
    if (a == 0x36 || a == 0x8d) return 2;
    if (a == 0x24 || a == 0x25 || (a >= 0x29 && a <= 0x2f)) return 1;
    return 0;
}

void Mul(const float* a, const float* b, float* out)
{
    float r[16];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            r[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
    memcpy(out, r, sizeof(r));
}

// The character's World: facing +z turned by the heading, forward =
// (sin h, 0, cos h) as for the car; left is +x, so turning right lowers it.
void HeadingMatrix(float h, const float p[3], float m[16])
{
    const float c = std::cos(h), s = std::sin(h);
    const float r[16] = { c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, p[0], p[1], p[2], 1 };
    memcpy(m, r, sizeof(r));
}

float Wrap(float a)
{
    while (a > kPi) a -= 2 * kPi;
    while (a < -kPi) a += 2 * kPi;
    return a;
}

float Length(const float v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

bool Locomotive(int a) { return (a >= 4 && a <= 7) || a == 10 || a == 11 || (a >= 0x19 && a <= 0x22); }

// 0x44a310: the turn control's curve.
float TurnCurve(float x, float sensitivity)
{
    const float u = std::fabs(x), p = 0.3f * u, q = 0.3f - 0.3f * u;
    const float lo = (q - p) * u + p;
    const float hi = ((sensitivity * 1.2f + 0.6f) * u - q) * u + q;
    const float r = (hi - lo) * u + lo;
    return x > 0 ? r : -r;
}
}  // namespace

const GunType& GunInfo(int type) { return kGunTable[type]; }

float GunDamage(int type, float distance)
{
    static const float kBand[5] = { 10, 50, 100, 150, 200 };
    for (int i = 0; i < 5; ++i)
        if (kBand[i] > distance) return kGunTable[type].damage[i];
    return 0;
}

const char* FootActionName(int action)
{
    for (const ActionName& n : kNames)
        if (n.id == action) return n.name;
    return "";
}

// ------------------------------------------------------------- the clips --

// t runs from 0 to the clip's length (twice it with ping-pong).
float OnFoot::Play::Time() const
{
    const float d = clip.clip ? clip.clip->duration : 0;
    const float at = t > d ? 2 * d - t : t;
    return flags & kAnimReverse ? d - at : at;
}

bool OnFoot::Play::Done() const { return !clip.clip || (!(flags & kAnimRepeat) && t >= clip.clip->duration); }

void OnFoot::Play::Advance(float dt)
{
    if (!clip.clip) return;
    const float d = clip.clip->duration;
    t += dt;
    if (!(flags & kAnimRepeat)) {
        t = std::min(t, d);
        return;
    }
    const float loop = flags & kAnimPingPong ? 2 * d : d;
    if (t >= loop) t = loop > 0 ? std::fmod(t, loop) : 0;
}

const char* OnFoot::Carry() const
{
    switch (gun >= 0 ? kGunTable[gun].carry : 0) {
    case 3: return "Single_Right";
    case 5: return "TwoHander";
    case 6: return "Rifle";
    case 8: return "GLauncher";
    default: return "Default";
    }
}

static const char* KindName(int kind)  // 0x44f310, as drivers.cpp's
{
    static const char* const kKindNames[5] = { "Sedan", "SportsCar", "Sedan", "FWD", "Truck" };
    return kKindNames[kind >= 1 && kind <= 4 ? kind : 0];
}

bool OnFoot::MakePlay(int act, Play& out) const
{
    const bool vehicle = (act >= 0x39 && act <= 0x5c) || (act >= kActExitRoof1 && act <= kActExitRoof3) || act == kActExitNoDoor;
    const char* condition = vehicle ? "Default" : swim_ ? "Swimming" : jump_ ? "Jumping" : crouch_ ? "Crouch" : "Default";
    // By the vehicle's seat kind (section 139). What a kind has not: jumping
    // out and the roof as the sedan's (stand-in); the tumble after a jump
    // out is under Default.
    const AnimLookup::Entry* e = nullptr;
    if (vehicle) {
        e = lookup_.Find(kSkeleton, condition, KindName(way_.kind), "Default", FootActionName(act));
        if (!e && act >= kActBale1) e = lookup_.Find(kSkeleton, condition, "Sedan", "Default", FootActionName(act));
    }
    if (!e) e = lookup_.Find(kSkeleton, condition, "Default", vehicle ? "Default" : Carry(), FootActionName(act));
    if (!e) return false;
    Play p;
    if (!p.clip.Bind(bank_.Find(e->clip), *skeleton_)) return false;
    p.flags = e->flags;
    p.action = act;
    out = p;
    return true;
}

// The clip becomes the body's, fading in from the shown pose.
void OnFoot::Start(const Play& p)
{
    Pose now;
    BodyPose(now);
    from_ = now;
    fade_ = body_.clip.clip ? 0.0f : 1.0f;
    body_ = p;
    lastClip = p.clip.clip->name;
}

// 0x4c39e0 -> 0x445e40: false when the running action's priority refuses it
// or it has no clip.
bool OnFoot::PlayBody(int act, bool force)
{
    if (!force && !body_.Done() && Priority(body_.action) != 0 && Priority(act) <= Priority(body_.action)) return false;
    Play p;
    if (!MakePlay(act, p)) return false;
    // Stand-in: walking and running clips keep their phase.
    if (Locomotive(act) && Locomotive(body_.action) && body_.clip.clip && body_.clip.clip->duration > 0) {
        float phase = body_.t / body_.clip.clip->duration;
        if ((p.flags ^ body_.flags) & kAnimReverse) phase = 1.0f - phase;
        p.t = std::max(0.0f, std::min(phase, 0.999f)) * p.clip.clip->duration;
    }
    Start(p);
    return true;
}

bool OnFoot::Arrested()
{
    if (!ready_ || where_ != Where::Foot || dead) return false;
    switch_ = 0;
    reloading_ = false;
    if (!PlayOver(0xac)) return false;
    lastClip = over_.clip.clip->name;
    return true;
}

bool OnFoot::PlayOver(int act)
{
    Play p;
    overOn_ = MakePlay(act, p);
    if (overOn_) over_ = p;
    return overOn_;
}

void OnFoot::BodyPose(Pose& out) const
{
    RestPose(*skeleton_, out);
    if (!body_.clip.clip) return;
    SamplePose(body_.clip, body_.Time(), out);
    if (fade_ < 1.0f) {
        Pose p = from_;
        BlendPose(*skeleton_, p, out, fade_ * fade_ * (3.0f - 2.0f * fade_));
        out = p;
    }
}

// The body, the draw / reload overlay and the aim.
void OnFoot::FullPose(Pose& out) const
{
    BodyPose(out);
    if (where_ != Where::Foot || dead || showing_) return;
    if (over_.clip.clip && overWeight_ > 0) {
        Pose p = out;
        SamplePose(over_.clip, over_.Time(), p);
        BlendPose(*skeleton_, out, p, overWeight_, &over_.clip, false);
    }
    if (gun < 0 || aimWeight_ <= 0) return;
    // The shoot action's clips: ahead, up and down blended so that the
    // barrel has the view's pitch (barrel_), and the additive up_a / down_a;
    // all carry the shot's kick. How the game weighs them is not decoded.
    const bool two = kGunTable[gun].carry != 3;
    const std::string set = std::string(two ? "male_two_handed_shoot_" : "male_pistol_shoot_") +
                            (crouch_ ? "crouching" : "forwards");
    const float* k = barrel_[two][crouch_ != 0];
    const float up = AimPitch();
    float w = up <= k[0] ? -1.0f : 1.0f;
    for (int i = 0; i < 4; ++i)
        if (up > k[i] && up <= k[i + 1]) w = -1.0f + 0.5f * (float(i) + (up - k[i]) / (k[i + 1] - k[i]));
    ClipBinding ahead, side, add;
    if (!ahead.Bind(bank_.Find(set + "_ahead"), *skeleton_)) return;
    const float t = std::min(recoil_, 1.0f) * ahead.clip->duration;
    Pose p = out;
    SamplePose(ahead, t, p);
    if (side.Bind(bank_.Find(set + (w > 0 ? "_up" : "_down")), *skeleton_)) {
        Pose q = out;
        SamplePose(side, t, q);
        BlendPose(*skeleton_, p, q, std::fabs(w), &side, false);
    }
    if (add.Bind(bank_.Find(set + (w > 0 ? "_up_a" : "_down_a")), *skeleton_))
        AddPose(add, std::fabs(w) * add.clip->duration, 1.0f, p);
    BlendPose(*skeleton_, out, p, aimWeight_, &ahead, false);
}

// The barrel's pitch over the aim's range: the gun models point along -z
// and the hand matrix puts them in the hand.
void OnFoot::BarrelPitch(const char* set, bool crouched, float out[5]) const
{
    const CharacterData::Hand& hand = character_.hands[1];
    for (int i = 0; i < 5; ++i) {
        const float w = -1.0f + 0.5f * float(i);
        out[i] = w;
        Pose p;
        RestPose(*skeleton_, p);
        ClipBinding b;
        if (b.Bind(bank_.Find(crouched ? "male_tanner_crouching_pose" : "male_tanner_wider_stance_pose"), *skeleton_))
            SamplePose(b, 0, p);
        const std::string s = std::string(set) + (crouched ? "crouching" : "forwards");
        if (!b.Bind(bank_.Find(s + "_ahead"), *skeleton_)) continue;
        SamplePose(b, 0, p);
        if (b.Bind(bank_.Find(s + (w > 0 ? "_up" : "_down")), *skeleton_)) {
            Pose q = p;
            SamplePose(b, 0, q);
            BlendPose(*skeleton_, p, q, std::fabs(w), &b, false);
        }
        if (b.Bind(bank_.Find(s + (w > 0 ? "_up_a" : "_down_a")), *skeleton_))
            AddPose(b, std::fabs(w) * b.clip->duration, 1.0f, p);
        float bones[kMaxBones * 16], g[16];
        PoseMatrices(*skeleton_, p, bones);
        Mul(hand.matrix, &skeleton_->bindInverse[size_t(hand.bone) * 16], g);
        Mul(g, bones + hand.bone * 16, g);
        out[i] = std::asin(std::max(-1.0f, std::min(1.0f, -g[9])));
    }
}

// ---------------------------------------------------------------- set-up --

bool OnFoot::Init(const std::vector<uint8_t>& dam, const std::vector<uint8_t>& bank, const std::vector<uint8_t>& lookup,
                  const CollisionWorld* world, const CityGround* ground, float waterHeight)
{
    ready_ = false;
    body_ = over_ = Play();
    file_ = CharacterFile();
    if (!file_.Load(dam) || !bank_.Load(bank) || !lookup_.Load(lookup)) return false;
    const CharacterData* c = file_.Find("tanner");
    if (!c || file_.skeletons.empty() || file_.skeletons[0].bones.size() > size_t(kMaxBones)) return false;
    character_ = *c;
    skeleton_ = &file_.skeletons[0];
    for (const CharacterData::Hand& h : character_.hands)
        if (h.bone < 0 || size_t(h.bone) >= skeleton_->bones.size()) return false;
    world_ = world;
    ground_ = ground;
    water_ = waterHeight;
    for (int crouched = 0; crouched < 2; ++crouched) {
        BarrelPitch("male_pistol_shoot_", crouched != 0, barrel_[0][crouched]);
        BarrelPitch("male_two_handed_shoot_", crouched != 0, barrel_[1][crouched]);
    }
    health = 1;
    dead = false;
    lastGun_ = 0;
    show_ = 0;
    shots.clear();
    ready_ = true;
    const float zero[3] = {};
    Place(zero, 0);
    return true;
}

void OnFoot::StartGuns(const bool found[kGuns], bool endless)
{
    for (Gun& g : guns) g = Gun();
    gun = change_ = -1;
    lastGun_ = 0;
    Give(0, 999, true);
    for (int i = 1; i < kGuns; ++i)
        if (found[i]) Give(i, 5, endless);
    ChooseBest();
}

bool OnFoot::Give(int type, int clips, bool endless)
{
    if (type < 0 || type >= kGuns) return false;
    Gun& g = guns[type];
    const int clip = kGunTable[type].clip;
    const bool had = g.owned;
    // 0x4d5830; type 0 is endless there, but 0x4d58e0 then sets the flag asked
    // for (its 999 rounds stay)
    if (!had) g = { clip, type ? 0 : 999, 0, true, type == 0 };
    if (!g.endless) g.ammo += clips * clip;  // 0x4d58b0
    if (!had) {
        g.endless = endless;
        if (endless) g.ammo = 999;
    }
    return had;
}

// From the list's end (it is in the order of the types) the first gun that can
// be used and is not the grenade launcher.
void OnFoot::ChooseBest()
{
    for (int i = kGuns - 1; i >= 0; --i)
        if (i != 8 && Usable(i)) {
            if (gun < 0) lastGun_ = i;
            else change_ = i;
            return;
        }
}

// 0x4ce120 with the character's flags 6: it can fire (0x4d5900) or be
// reloaded (0x4d5930).
bool OnFoot::Usable(int type) const
{
    const Gun& g = guns[type];
    return g.owned && ((g.loaded && !g.cooldown) || (g.ammo && g.loaded != kGunTable[type].clip));
}

int OnFoot::Chosen() const
{
    const int type = change_ >= 0 ? change_ : switch_ == 1 && target_ >= 0 ? target_ : gun >= 0 ? gun : lastGun_;
    return type >= 0 && guns[type].owned ? type : -1;
}

void OnFoot::DropGun()
{
    if (Chosen() >= 0) lastGun_ = Chosen();
    gun = change_ = -1;
    switch_ = 0;
    aimTicks_ = 0;
    aimWeight_ = overWeight_ = 0;
    overOn_ = reloading_ = false;
}

void OnFoot::Place(const float feet[3], float h)
{
    if (!ready_) return;
    memcpy(pos, feet, sizeof(pos));
    heading = Wrap(h);
    pitch = 0;
    where_ = Where::Foot;
    memset(velocity, 0, sizeof(velocity));
    memset(axis_, 0, sizeof(axis_));
    jump_ = crouch_ = rollWait_ = 0;
    swim_ = showing_ = false;
    drop_ = 0;
    DropGun();
    body_ = Play();
    PlayBody(kActIdle, true);
    Commit();
    before_ = now_;
}

// ------------------------------------------------------------- movement --

// The clip's root motion over one tick, in the character's space.
void OnFoot::RootStep(float out[3])
{
    out[0] = out[1] = out[2] = 0;
    if (!body_.clip.clip) return;
    const float d = body_.clip.clip->duration;
    Pose a, b;
    RestPose(*skeleton_, a);
    b = a;
    SamplePose(body_.clip, body_.Time(), a);
    const float before = body_.t;
    body_.Advance(kTick);
    SamplePose(body_.clip, body_.Time(), b);
    for (int k = 0; k < 3; ++k) out[k] = b.rootPos[k] - a.rootPos[k];
    if (body_.t < before && d > 0 && !(body_.flags & kAnimPingPong)) {  // the clip started again
        Pose s = a, e = a;
        SamplePose(body_.clip, 0, s);
        SamplePose(body_.clip, d, e);
        const float sign = body_.flags & kAnimReverse ? -1.0f : 1.0f;
        for (int k = 0; k < 3; ++k) out[k] += sign * (e.rootPos[k] - s.rootPos[k]);
    }
    fade_ = std::min(1.0f, fade_ + kTick / kFade);
}

// 0x449ff0.
void OnFoot::Locomotion(const FootInput& in)
{
    const float target[2] = { in.strafe, in.move };
    for (int k = 0; k < 2; ++k) {
        axis_[k] += (target[k] - axis_[k]) * 0.1f;
        if (std::fabs(target[k] - axis_[k]) < 1e-4f) axis_[k] = target[k];
    }
    // The turn: held at full deflection its gain grows from 1 to 1.5.
    const bool full = in.lookX * in.lookX + in.lookY * in.lookY >= 0.9f;
    for (float& r : ramp_) r = full ? std::min(1.5f, r + 0.005f) : std::max(1.0f, r - 0.01f);
    const float keyTurn = TurnCurve(in.lookX * ramp_[0], sensitivity) * 0.00488692f;
    const float keyPitch = TurnCurve(in.lookY * ramp_[1], sensitivity) * 0.00488692f;  // stand-in: the turn's rate
    // The mouse: 0x4c5360 (-0.0025 per count), 0x4c9930 (0.8 / 512 per count).
    heading = Wrap(heading - keyTurn - in.mouseX * 0.0025f);
    // The angle is kept as 0x4c9930 has it, -0.7 (up) .. 0.8 (down).
    pitch = std::max(kLookDown - 0.8f, std::min(kLookDown + 0.7f, pitch + keyPitch - in.mouseY * 0.8f * 0.001953125f));

    // The velocity asked for.
    const float speed = (7.0f - 3.0f * std::fabs(axis_[0]) * kTick) * kTick;
    want_[0] = -axis_[0] * speed;
    want_[1] = axis_[1] * speed;

    if (jump_ || (crouch_ && crouch_ != 2)) return;
    int act = 0;
    const float size = std::sqrt(axis_[0] * axis_[0] + axis_[1] * axis_[1]);
    if (size >= 0.01f) {
        static const float kEdge[8] = { 5.5f, 67.5f, 112.5f, 157.5f, 202.5f, 247.5f, 292.5f, 355.5f };
        static const int kWalkOf[8] = { kActWalk, 0x1f, kActStepRight, 0x21, kActWalkBack, 0x22, kActStepLeft, 0x20 };
        static const int kRunOf[8] = { kActRun, 0x1b, 0x1e, 0x1a, kActRunBack, 0x19, 0x1d, 0x1c };
        float angle = std::atan2(axis_[0], axis_[1]) * 180.0f / kPi;
        if (angle < 0) angle += 360.0f;
        int sector = 0;
        while (sector < 8 && angle >= kEdge[sector]) ++sector;
        act = size < 0.5f ? kWalkOf[sector & 7] : kRunOf[sector & 7];
    }
    if (!act) act = keyTurn > 1e-5f ? kActTurnRight : keyTurn < -1e-5f ? kActTurnLeft : kActIdle;
    if (crouch_ == 2 && act != kActTurnLeft && act != kActTurnRight) act = kActIdle;
    if (act != body_.action || body_.Done()) PlayBody(act);
}

void OnFoot::JumpTick(const FootInput& in)
{
    if (in.jump && !jumpHeld_ && !jump_ && !crouch_ && !swim_) {
        if (in.move > 0) {  // 0x4c2400 (the walk control held)
            const float half = want_[1] * 0.5f;
            int start = kActRunJump;
            air_ = kActRunAir, land_ = kActRunLand;
            if (want_[0] > half) start = 0x13, air_ = 0x15, land_ = 0x17;
            else if (want_[0] < -half) start = 0x14, air_ = 0x16, land_ = 0x18;
            if (PlayBody(start)) jump_ = 1, jumpKind_ = 0;
        } else if (PlayBody(kActJumpStart)) {  // 0x4c2520
            jump_ = 1, jumpKind_ = 1;
            air_ = kActJumpAir, land_ = kActJumpLand;
        }
    }
    jumpHeld_ = in.jump;
    switch (jump_) {
    case 1:
        if (!body_.Done()) break;
        // In the air with the take-off clip's last speed times (2.47,
        // 10.715, 2.47), on the spot (1, 1.395, 1). Not settled: the running
        // clip's last keys would give 16 m/s upwards; 5 m/s is the limit
        // 0x4c4c40 keeps on the ground, used here as a stand-in.
        jump_ = 2;
        drop_ = 0;
        if (jumpKind_ == 0) velocity[0] *= 2.47f, velocity[1] *= 10.715f, velocity[2] *= 2.47f;
        else velocity[1] *= 1.395f;
        velocity[1] = std::min(velocity[1], 5.0f);
        PlayBody(air_);
        break;
    case 2:
        if (jumpKind_ == 0 && want_[1] < 0.01f) {  // forwards let go
            jumpKind_ = 1;
            air_ = kActJumpAir, land_ = kActJumpLand;
            PlayBody(air_);
        }
        break;
    case 3:
        if (!body_.Done()) break;
        if (jumpKind_ == 3 && PlayBody(kActBale4, true)) jump_ = 4;
        else if (jumpKind_ == 5 && PlayBody(kActDieFallGetUp, true)) jump_ = 4;
        else jump_ = 0, PlayBody(kActIdle, true);
        break;
    case 4:
        if (body_.Done()) jump_ = crouch_ = 0, PlayBody(kActIdle, true);
        break;
    default: break;
    }
}

// 0x4c2a90: 0 standing, 1 going down, 2 crouched, 3 standing up, 4 and 6
// rolling, 5 a roll ending crouched, 7 a roll ending on the feet. (The
// headroom test before standing up, 0x4bc480, is left out.)
void OnFoot::CrouchTick(bool held)
{
    if (jump_ || swim_) return;
    const bool done = body_.Done();
    switch (crouch_) {
    case 0:
        if (rollWait_) --rollWait_;
        if (!held) return;
        if (want_[1] <= 0.02f) {
            if (PlayBody(kActCrouch)) crouch_ = 1;
            break;
        }
        if (rollWait_) return;
        rollStart_ = kActRollStart, rollEnd_ = kActRollEnd, rollAbort_ = kActRollAbort;
        if (want_[0] > want_[1] * 0.5f) rollStart_ = 0x2a, rollEnd_ = 0x2b, rollAbort_ = 0x2c;
        else if (want_[0] < want_[1] * -0.5f) rollStart_ = 0x2d, rollEnd_ = 0x2e, rollAbort_ = 0x2f;
        if (PlayBody(rollStart_)) crouch_ = 4;
        break;
    case 1:
    case 5:
        if (done && PlayBody(kActIdle)) crouch_ = 2;
        break;
    case 2:
        if (!held && PlayBody(kActStandUp)) crouch_ = 3;
        else if (held && want_[1] > 0.01f && PlayBody(kActRollContinue)) crouch_ = 6;
        break;
    case 3:
        if (done) crouch_ = 0;
        break;
    case 4:
    case 6:
        if (!done) break;
        if (want_[1] < 0.02f) {
            if (PlayBody(rollEnd_)) crouch_ = 5;
        } else if (PlayBody(rollAbort_)) {
            crouch_ = 7;
        }
        break;
    case 7:
        if (done) crouch_ = 0, rollWait_ = 0x3c;
        break;
    default: break;
    }
    if (crouch_) want_[0] = want_[1] = 0;
}

// 0x4c55e0: nothing below the feet.
void OnFoot::Fall()
{
    const float speed = std::sqrt(velocity[0] * velocity[0] + velocity[2] * velocity[2]);
    velocity[1] = std::min(velocity[1], 5.0f) + 1.0f;
    const bool rolling = crouch_ == 1 || crouch_ == 3 || crouch_ == 4 || crouch_ == 6;
    jump_ = 2;
    if (rolling) {
        jumpKind_ = 1;
        crouch_ = 2;  // lands crouched, the running roll goes on
        land_ = rollEnd_;
    } else {
        jumpKind_ = speed >= 5.0f ? 0 : 1;
        air_ = speed >= 5.0f ? kActRunAir : kActJumpAir;
        land_ = speed >= 5.0f ? kActRunLand : kActJumpLand;
        crouch_ = 0;
        PlayBody(air_, true);
    }
}

// The ray 0x4c53e0 asks for: down from the pelvis (1.0625) to 0.5 below the
// feet, the ground or an object.
bool OnFoot::Ground(float& height) const
{
    const float start[3] = { pos[0], pos[1] + 1.0625f, pos[2] }, dir[3] = { 0, -1, 0 };
    CollisionWorld::Hit h;
    if (!world_ || !world_->Cast(ground_, start, dir, 1.5625f, h)) return false;
    height = start[1] - h.distance;
    return true;
}

// Stand-in for the game's capsule: rays of the radius' length around the
// character at three heights push it out of walls; boxes push it sideways.
void OnFoot::Collide(const std::vector<FootObstacle>& obstacles)
{
    const bool low = crouch_ != 0;
    const float radius = low ? 0.45f : kRadius;
    const float heights[3] = { low ? 0.35f : 0.5f, low ? 0.5f : 1.0f, low ? 0.7f : 1.5f };
    for (int i = 0; world_ && i < 8; ++i) {
        const float a = float(i) * kPi / 4.0f, dir[3] = { std::sin(a), 0, std::cos(a) };
        float push = 0;
        for (float y : heights) {
            const float start[3] = { pos[0], pos[1] + y, pos[2] };
            CollisionWorld::Hit h;
            if (world_->Ray(start, dir, radius, h) && std::fabs(h.normal[1]) < 0.7f)
                push = std::max(push, radius - h.distance);
        }
        pos[0] -= dir[0] * push;
        pos[2] -= dir[2] * push;
    }
    for (const FootObstacle& o : obstacles) {
        const float* m = o.matrix;
        const float p[3] = { pos[0] - m[12], pos[1] + (low ? 0.4f : 0.9f) - m[13], pos[2] - m[14] };
        float l[3];
        for (int k = 0; k < 3; ++k) l[k] = p[0] * m[4 * k] + p[1] * m[4 * k + 1] + p[2] * m[4 * k + 2];
        const float hx = o.half[0] + radius, hz = o.half[2] + radius;
        if (std::fabs(l[1]) > o.half[1] + (low ? 0.4f : 0.8f) || std::fabs(l[0]) >= hx || std::fabs(l[2]) >= hz) continue;
        const float dx = hx - std::fabs(l[0]), dz = hz - std::fabs(l[2]);
        const int axis = dx < dz ? 0 : 2;
        const float push = (axis == 0 ? dx : dz) * (l[axis] < 0 ? -1.0f : 1.0f);
        pos[0] += m[4 * axis] * push;
        pos[2] += m[4 * axis + 2] * push;
        // 0x4c5d50: hit by a vehicle faster than 15 m/s (how far it throws
        // the character is a stand-in).
        const float speed = Length(o.vel);
        if (speed < 15.0f || jump_ || dead) continue;
        DropGun();
        crouch_ = 0;
        if (PlayBody(kActHitByCar, true)) {
            jump_ = 2, jumpKind_ = 5, air_ = kActHitByCar, land_ = kActDieFall;
            velocity[0] = o.vel[0] * 0.6f, velocity[1] = speed * 0.18f + 1.0f, velocity[2] = o.vel[2] * 0.6f;
        }
    }
}

void OnFoot::Hurt(float amount)
{
    if (dead || amount <= 0) return;
    health -= amount;
    if (health > 1e-5f) return;
    DropGun();
    health = 0;
    dead = true;
    jump_ = crouch_ = 0;
    PlayBody(kActDieFall, true);
}

void OnFoot::Tick(const FootInput& in, const std::vector<FootObstacle>& obstacles)
{
    if (!ready_ || where_ != Where::Foot) return;
    if (showing_) {  // ShowNext: the clip where the character stands
        float d[3];
        RootStep(d);
        if (in.move != 0 || in.strafe != 0) showing_ = false, PlayBody(kActIdle, true);
        Commit();
        return;
    }
    want_[0] = want_[1] = 0;
    if (!dead) {
        Locomotion(in);
        CrouchTick(in.crouch);
        JumpTick(in);
        GunTick(in);
    }
    float step[3];
    RootStep(step);
    if (jump_ == 2) {
        velocity[1] -= 0.125f;
        if (Length(velocity) > 5.0f)
            for (float& v : velocity) v *= 0.995f;
        for (int k = 0; k < 3; ++k) pos[k] += velocity[k] * kTick;
    } else {
        if (swim_) want_[0] *= 0.1f, want_[1] *= want_[1] < 0 ? 0.1f : 0.4f;
        if (!jump_ && want_[0] * want_[0] + want_[1] * want_[1] >= 1e-10f) step[0] = want_[0], step[1] = 0, step[2] = want_[1];
        const float c = std::cos(heading), s = std::sin(heading);
        const float v[3] = { step[0] * c + step[2] * s, step[1], step[2] * c - step[0] * s };
        pos[0] += v[0];
        pos[2] += v[2];  // the vertical motion is in the pose (the pelvis' height)
        for (int k = 0; k < 3; ++k) velocity[k] = v[k] * 120.0f;
    }
    Collide(obstacles);

    float height = 0;
    const bool found = Ground(height);
    // Stand-in for the game's water test: swimming where the water stands
    // more than 1.3 m above the ground, the body held at the surface (the
    // shown pose's mean joint height 0.15 m under it).
    if (pos[1] < water_ - 1.1f && (!found || water_ - height > 1.3f)) {
        if (!swim_) {
            swim_ = true;
            jump_ = crouch_ = 0;
            DropGun();
            if (!dead) PlayBody(kActIdle, true);
        }
        pos[1] += (water_ - swimLine_ - pos[1]) * 0.05f;
        velocity[1] = 0;
    } else if (swim_ && found) {
        swim_ = false;
        pos[1] = std::max(pos[1], height);
        if (!dead) PlayBody(kActIdle, true);
    } else if (jump_ == 2) {
        if (found && pos[1] <= height && velocity[1] <= 0) {
            // 0x4c0ae0: the share of the health a landing costs.
            const float hurt = (velocity[1] * velocity[1] / 30.0f - 2.42f) * 0.34965f;
            pos[1] = height;
            velocity[1] = 0;
            drop_ = 0;
            jump_ = 3;
            PlayBody(land_, true);
            Hurt(std::min(1.0f, hurt));
        }
    } else if (found) {
        // Down a step with a speed growing by 0.006 per tick.
        if (pos[1] > height + 1e-4f) {
            drop_ += 0.006f;
            pos[1] = std::max(height, pos[1] - drop_);
        } else {
            pos[1] = height;
            drop_ = 0;
        }
    } else if (!dead && !jump_ && !swim_) {
        Fall();
    }
    Commit();
}

// -------------------------------------------------------------- the guns --

// 0x444b80 (the weapon handler), 0x4d5950.. (the gun) and the change of gun
// (reaching in, then pulling out with the new gun's actions).
void OnFoot::GunTick(const FootInput& in)
{
    for (Gun& g : guns)
        if (g.cooldown > 0) --g.cooldown;
    const bool toggle = in.toggle && !toggleHeld_, draw = in.draw && !drawHeld_;
    const bool first = in.shoot && !shootHeld_, reload = in.reload && !reloadHeld_;
    toggleHeld_ = in.toggle, drawHeld_ = in.draw, shootHeld_ = in.shoot, reloadHeld_ = in.reload;
    const bool busy = swim_ || jump_ || crouch_ >= 4;

    auto twoHanded = [](int type) { return type >= 0 && kGunTable[type].carry != 3; };
    auto reachIn = [&](int wanted) {
        target_ = wanted;
        switch_ = 1;
        aimTicks_ = 0;
        reloading_ = false;
        PlayOver(twoHanded(gun >= 0 ? gun : wanted) ? kActReachIn2 : kActReachIn);
    };
    auto startReload = [&]() {
        const Gun& g = guns[gun];
        if (reloading_ || g.loaded >= kGunTable[gun].clip || g.ammo <= 0) return;
        if (PlayOver(kActReload)) reloading_ = true, aimTicks_ = 0;
    };

    if (switch_ && (!overOn_ || over_.Done())) {
        if (switch_ == 1) {
            const int old = gun;
            if (gun >= 0) lastGun_ = gun;
            gun = target_;
            if (gun >= 0) lastGun_ = gun;
            switch_ = 2;
            PlayOver(twoHanded(gun >= 0 ? gun : old) ? kActPullOut2 : kActPullOut);
        } else {
            switch_ = 0;
            overOn_ = false;
            if (!jump_ && !crouch_ && body_.action == kActIdle) PlayBody(kActIdle);  // the stance with / without a gun
        }
    }
    if (reloading_ && (!overOn_ || over_.Done())) {
        // 0x4d5980: filled from the spare rounds; an endless gun keeps
        // them (+0x24).
        Gun& g = guns[gun];
        const int need = kGunTable[gun].clip - g.loaded, got = g.endless ? need : std::min(need, g.ammo);
        g.loaded += got;
        if (!g.endless) g.ammo -= got;
        reloading_ = overOn_ = false;
    }
    if (!switch_ && !busy) {
        const int change = change_;
        change_ = -1;
        if (change >= 0 && gun >= 0 && change != gun) reachIn(change);
        else if (change >= 0 && gun < 0) lastGun_ = change;
        else if (draw || (first && gun < 0)) {  // 0x444c21: the shoot control draws the gun first
            if (gun >= 0) reachIn(-1);
            else if (guns[lastGun_].owned) reachIn(lastGun_);
        } else if (toggle) {
            for (int i = 1; i <= kGuns; ++i) {
                const int next = ((gun >= 0 ? gun : lastGun_) + i) % kGuns;
                if (!Usable(next) || next == gun) continue;  // 0x4cdf90
                reachIn(next);
                break;
            }
        } else if (gun >= 0 && reload) {
            startReload();
        } else if (gun >= 0 && in.shoot && !reloading_) {
            Gun& g = guns[gun];
            if (g.loaded <= 0) {
                if (first) startReload();
            } else if (g.cooldown <= 0 && (first || kGunTable[gun].automatic)) {
                --g.loaded;
                g.cooldown = int(kGunTable[gun].interval * 120.0f + 0.001f);
                aimTicks_ = 1;
                recoil_ = 0;
                FootShot s;
                s.gun = gun;
                Aim(s.from, s.dir);
                shots.push_back(s);
            }
        }
    }
    // 0x4be4b0: the arm stays up for 240 ticks after the last shot.
    if (aimTicks_ && ++aimTicks_ > 0xf0) aimTicks_ = 0;
    if (busy || switch_ || reloading_) aimTicks_ = 0;
    aimWeight_ += std::max(-kTick / kOverFade, std::min(kTick / 0.05f, (aimTicks_ ? 1.0f : 0.0f) - aimWeight_));
    recoil_ += kTick / (twoHanded(gun) ? 0.5f : 0.297f);  // the shoot clips' lengths
    if (overOn_) over_.Advance(kTick);
    overWeight_ += std::max(-kTick / kOverFade, std::min(kTick / kOverFade, (overOn_ ? 1.0f : 0.0f) - overWeight_));
}

// The aim is the game's for any camera but 0x14e, which looks along the aim
// itself (0x5379e5). A grenade starts at the gun (0x4c1665: near him, not on the camera's line; the place is a stand-in).
void OnFoot::Aim(float from[3], float dir[3], float point[3]) const
{
    float eye[3], yaw, look;
    Camera(1.0f, eye, yaw, look);
    look += kAimUp;
    dir[0] = std::sin(yaw) * std::cos(look), dir[1] = std::sin(look), dir[2] = std::cos(yaw) * std::cos(look);
    float level = 0;
    for (int k = 0; k < 3; ++k) level += dir[k] * (now_.hip[k] - eye[k]);
    for (int k = 0; k < 3; ++k) from[k] = eye[k] + dir[k] * level;
    if (point)
        for (int k = 0; k < 3; ++k) point[k] = eye[k] + dir[k] * 20.0f;
    if (gun == 8) {
        from[0] = pos[0] - std::cos(heading) * (crouch_ ? 0.27f : 0.16f) + std::sin(heading) * 0.3f;
        from[1] = pos[1] + (crouch_ ? 0.72f : 1.25f);
        from[2] = pos[2] + std::sin(heading) * (crouch_ ? 0.27f : 0.16f) + std::cos(heading) * 0.3f;
    }
}

// ---------------------------------------------------------- the vehicle --

void OnFoot::SitIn()
{
    if (!ready_) return;
    DropGun();
    where_ = Where::Seated;
    jump_ = crouch_ = 0;
    swim_ = showing_ = false;
    Play p;
    if (SeatClip(p.clip)) Start(p);
}

// The kind's eAct_Drive, the pose of who sits in it.
bool OnFoot::SeatClip(ClipBinding& clip) const
{
    const AnimLookup::Entry* e = lookup_.Find(kSkeleton, "Default", KindName(way_.kind), "Default", "Drive");
    return (e && clip.Bind(bank_.Find(e->clip), *skeleton_)) || clip.Bind(bank_.Find("male_sedan_standard_pose"), *skeleton_);
}

void OnFoot::SetKind(int kind)
{
    way_ = EnterWay();
    way_.kind = kind;
    seatRoot_ = kSeatRoot;
    ClipBinding clip;
    if (!ready_ || !SeatClip(clip)) return;
    Pose q;
    RestPose(*skeleton_, q);
    SamplePose(clip, 0, q);
    seatRoot_ = q.rootPos[1];
}

// 0x4cf720 (seats 0 and 1).
std::vector<int> OnFoot::EnterSteps(const EnterWay& way)
{
    if (way.right) {
        if (way.open) return { kActPassStart, kActPassSeated, kActPassShuffle };
        return { kActPassReach, kActPassOpen, kActPassStart, kActPassSeated, kActPassShuffle };
    }
    if (way.victim == 1) return { kActEnterReach, kActEnterOpen, kActHijack, kActEnterReady, kActEnterStart, kActEnterSeated };
    if (way.victim == 2) return { kActEnterReach, kActEnterOpen, kActHijackDead, kActEnterStart, kActEnterSeated };
    if (way.open) return { kActEnterStart, kActEnterSeated };
    return { kActEnterReach, kActEnterOpen, kActEnterReady, kActEnterStart, kActEnterSeated };
}

bool OnFoot::NextStep()
{
    while (stepAt_ < steps_.size()) {
        step_ = steps_[stepAt_++];
        if (PlayBody(step_, true)) return true;  // else a BLOCK: passed over
    }
    return false;
}

void OnFoot::DoorPoint(const float seat[16], float out[3], const EnterWay& way)
{
    float local[2] = { way.right ? -0.97f : 0.77f, -0.66f };
    const EnterWay kept = way_;
    way_.kind = way.kind;
    Play p;
    for (int act : EnterSteps(way)) {
        if (!ready_ || !MakePlay(act, p)) continue;
        Pose q;
        RestPose(*skeleton_, q);
        SamplePose(p.clip, 0, q);
        local[0] = q.rootPos[0], local[1] = q.rootPos[2];
        break;
    }
    way_ = kept;
    for (int k = 0; k < 3; ++k) out[k] = seat[12 + k] + local[0] * seat[k] + local[1] * seat[8 + k];
}

void OnFoot::BeginEnter(const float seat[16], const EnterWay& way, float across)
{
    if (!ready_ || dead || jump_ || crouch_ || where_ != Where::Foot) return;
    DropGun();
    showing_ = swim_ = false;
    where_ = Where::Entering;
    memcpy(seat_, seat, sizeof(seat_));
    // What is left of the way to the door (main.cpp leads him there) is
    // blended over the first 0.3 s.
    SetKind(way.kind);
    way_ = way;
    across_ = across;
    steps_ = EnterSteps(way);
    stepAt_ = 0;
    float door[3];
    DoorPoint(seat, door, way);
    for (int k = 0; k < 3; ++k) offset_[k] = pos[k] - door[k];
    offset_[3] = Wrap(heading - std::atan2(seat[8], seat[10]));
    offsetLeft_ = 1;
    if (!NextStep()) SitIn();
}

void OnFoot::BeginExit(const float seat[16], const float vel[3], bool open, bool roof)
{
    if (!ready_ || where_ != Where::Seated) return;
    where_ = Where::Leaving;
    roof_ = roof;  // 0x4d2180 asks this before jumping out
    bale_ = !roof && Length(vel) > 4.0f;  // stand-in for the game's test
    memcpy(baleVel_, vel, sizeof(baleVel_));
    memcpy(seat_, seat, sizeof(seat_));
    open_ = open;
    step_ = roof ? kActExitRoof1 : bale_ ? kActBale1 : kActExitStart;
    PlayBody(step_, true);
}

void OnFoot::BeginForced(const float seat[16])
{
    if (!ready_ || where_ != Where::Seated) return;
    where_ = Where::Leaving;
    forced_ = true;
    roof_ = bale_ = open_ = false;
    memcpy(seat_, seat, sizeof(seat_));
    step_ = kActForced1 - 1;
    NextForced();
}

bool OnFoot::NextForced()
{
    while (step_ < kActForced4)
        if (PlayBody(++step_, true)) return true;  // else a BLOCK: passed over
    return false;
}

// The clips' root track moves the character in the seat's frame.
void OnFoot::TickVehicle(const float seat[16], const float right[16])
{
    if (!ready_ || where_ == Where::Foot) return;
    auto frame = [&]() { memcpy(seat_, right && ByTheRight() ? right : seat, sizeof(seat_)); };
    frame();
    if (where_ == Where::Seated) {
        fade_ = 1;
        Commit();
        return;
    }
    body_.Advance(kTick);
    fade_ = std::min(1.0f, fade_ + kTick / kFade);
    offsetLeft_ = where_ == Where::Entering ? std::max(0.0f, offsetLeft_ - kTick / 0.3f) : 0.0f;
    if (body_.Done()) {
        if (where_ == Where::Entering) {
            if (!NextStep()) SitIn(), frame();
        } else if (forced_ ? !NextForced() : roof_ ? step_ >= kActExitRoof3 || !PlayBody(++step_, true)
                         : bale_ || step_ >= kActExitSlam || !PlayBody(step_ = open_ ? kActExitNoDoor : step_ + 1, true)) {
            Pose p;
            RestPose(*skeleton_, p);
            SamplePose(body_.clip, body_.Time(), p);
            for (int k = 0; k < 3; ++k) pos[k] = seat[12 + k] + p.rootPos[0] * seat[k] + p.rootPos[2] * seat[8 + k];
            heading = std::atan2(seat[8], seat[10]);
            Play idle;
            if (forced_ && MakePlay(kActIdle, idle)) {  // the last clip turns him round
                auto facing = [](const Pose& q) {
                    float m[16];
                    ClipQuatMatrix(q.rot[0], q.pos[0], m);
                    return std::atan2(m[8], m[10]);
                };
                Pose q;
                RestPose(*skeleton_, q);
                SamplePose(idle.clip, 0, q);
                heading = Wrap(heading + facing(p) - facing(q));
            }
            pitch = 0;
            drop_ = 0;
            where_ = Where::Foot;
            memset(axis_, 0, sizeof(axis_));
            if (bale_) {
                // Thrown out with the car's speed, the tumble, getting up.
                jump_ = 2, jumpKind_ = 3, air_ = kActBale2, land_ = kActBale3;
                memcpy(velocity, baleVel_, sizeof(velocity));
                velocity[1] = std::max(velocity[1], 1.0f);
                PlayBody(kActBale2, true);
            } else {
                PlayBody(kActIdle, true);
                float height;
                if (Ground(height)) pos[1] = height;
            }
            bale_ = false;
            roof_ = false;
            forced_ = false;
        }
    }
    Commit();
}

// ----------------------------------------------------------- the display --

const char* OnFoot::ShowNext()
{
    if (!ready_ || where_ != Where::Foot || dead || jump_ || crouch_ || swim_) return nullptr;
    const std::string own = std::string(kSkeleton) + "|";
    std::vector<std::pair<const AnimClip*, uint32_t>> list;
    for (const auto& e : lookup_.All()) {
        const AnimClip* c = e.first.compare(0, own.size(), own) == 0 ? bank_.Find(e.second.clip) : nullptr;
        if (!c) continue;
        bool known = false;
        for (const auto& l : list) known = known || l.first == c;
        if (!known) list.push_back({ c, e.second.flags });
    }
    if (list.empty()) return nullptr;
    const auto& pick = list[show_++ % list.size()];
    Play p;
    p.clip.Bind(pick.first, *skeleton_);
    p.flags = pick.second & ~uint32_t(kAnimReverse);
    DropGun();
    Start(p);
    showing_ = true;
    return lastClip.c_str();
}

void OnFoot::Commit()
{
    before_ = now_;
    Pose p;
    FullPose(p);
    if (where_ == Where::Entering && step_ == kActPassShuffle && across_ > 0 && body_.clip.clip) {
        // the clip's own way is 0.95 m; here to where the seat is
        Pose end;
        RestPose(*skeleton_, end);
        SamplePose(body_.clip, body_.clip.clip->duration, end);
        if (end.rootPos[0] > 0.1f) p.rootPos[0] *= across_ / end.rootPos[0];
    }
    float bones[kMaxBones * 16];
    PoseMatrices(*skeleton_, p, bones);
    if (swim_) {
        float mean = 0;
        for (size_t b = 0; b < skeleton_->bones.size(); ++b) mean += bones[b * 16 + 13];
        swimLine_ = std::max(1.2f, mean / float(skeleton_->bones.size()) + 0.15f);
    }
    if (where_ == Where::Foot) {
        HeadingMatrix(heading, pos, now_.world);
    } else {
        memcpy(now_.world, seat_, sizeof(seat_));
        for (int k = 0; k < 3; ++k) now_.world[12 + k] += p.rootPos[0] * seat_[k] + p.rootPos[2] * seat_[8 + k];
        if (where_ == Where::Entering && offsetLeft_ > 0) {
            const float none[3] = {};
            float turn[16], place[3];
            for (int k = 0; k < 3; ++k) place[k] = now_.world[12 + k] + offset_[k] * offsetLeft_, now_.world[12 + k] = 0;
            HeadingMatrix(offset_[3] * offsetLeft_, none, turn);
            Mul(now_.world, turn, now_.world);
            memcpy(now_.world + 12, place, sizeof(place));
        }
        for (int k = 0; k < 3; ++k) pos[k] = now_.world[12 + k];
        heading = std::atan2(seat_[8], seat_[10]);
    }
    const size_t n = skeleton_->bones.size();
    now_.skin.resize(n * 16);
    for (size_t b = 0; b < n; ++b) Mul(&skeleton_->bindInverse[b * 16], bones + b * 16, &now_.skin[b * 16]);
    const CharacterData::Hand& hand = character_.hands[1];
    Mul(hand.matrix, &now_.skin[size_t(hand.bone) * 16], now_.gunWorld);
    Mul(now_.gunWorld, now_.world, now_.gunWorld);
    memcpy(now_.pos, pos, sizeof(now_.pos));
    now_.pitch = pitch, now_.heading = heading;
    for (int k = 0; k < 3; ++k)  // bone 0, the pelvis, in the world
        now_.hip[k] = bones[12] * now_.world[k] + bones[13] * now_.world[4 + k] + bones[14] * now_.world[8 + k] + now_.world[12 + k];
    if (before_.skin.size() != now_.skin.size()) before_ = now_;
}

void OnFoot::Draw(float f, float world[16], std::vector<float>& skin, int& gunModel, float gunWorld[16]) const
{
    auto mix = [f](const float* a, const float* b, size_t n, float* out) {
        for (size_t i = 0; i < n; ++i) out[i] = a[i] + (b[i] - a[i]) * f;
    };
    mix(before_.world, now_.world, 16, world);
    mix(before_.gunWorld, now_.gunWorld, 16, gunWorld);
    skin.resize(now_.skin.size());
    mix(before_.skin.data(), now_.skin.data(), skin.size(), skin.data());
    gunModel = gun >= 0 ? kGunTable[gun].model : -1;
}

// The place the camera follows is the clip's root above the ground
// (0x4c55e0): up at once, down 0.006 m per tick faster every tick.
void OnFoot::StartCamera()
{
    rise_ = now_.hip[1] - pos[1], sink_ = 0;
    float place[3];
    CameraPlace(place);
    camera_.Init(place, heading, kLookDown - pitch, world_, ground_);
}

void OnFoot::TickCamera(const std::vector<FootCamera::Box>& boxes)
{
    const float want = now_.hip[1] - pos[1];
    sink_ = want < rise_ && where_ == Where::Foot ? sink_ + 0.006f : 0;
    rise_ = sink_ > 0 ? std::max(want, rise_ - sink_) : want;
    float place[3];
    CameraPlace(place);
    camera_.Tick(place, heading, kLookDown - pitch, boxes);
}

float OnFoot::AimPitch() const
{
    float eye[3], yaw, look;
    Camera(1.0f, eye, yaw, look);
    return look + kAimUp;
}

// nearView is the program's own camera from before section 153: over the
// right shoulder, along the heading, and as far below the look pitch as the
// aim is above the camera.
void OnFoot::Camera(float f, float eye[3], float& yaw, float& look) const
{
    if (!nearView) {
        float m[16];
        camera_.Matrix(f, m);
        for (int k = 0; k < 3; ++k) eye[k] = m[12 + k];
        yaw = std::atan2(-m[8], -m[10]);
        look = std::asin(std::max(-1.0f, std::min(1.0f, -m[9])));
        return;
    }
    yaw = before_.heading + Wrap(now_.heading - before_.heading) * f;
    look = before_.pitch + (now_.pitch - before_.pitch) * f - kAimUp;
    const float dir[3] = { std::sin(yaw) * std::cos(look), std::sin(look), std::cos(yaw) * std::cos(look) };
    float pivot[3];
    for (int k = 0; k < 3; ++k) pivot[k] = before_.pos[k] + (now_.pos[k] - before_.pos[k]) * f;
    pivot[0] -= std::cos(yaw) * 0.45f;
    pivot[2] += std::sin(yaw) * 0.45f;
    pivot[1] += crouch_ ? 1.15f : 1.65f;
    const float away[3] = { -dir[0], -dir[1], -dir[2] };
    float back = 2.8f;
    CollisionWorld::Hit hit;
    if (world_ && world_->Cast(ground_, pivot, away, back + 0.2f, hit)) back = std::max(0.3f, hit.distance - 0.2f);
    for (int k = 0; k < 3; ++k) eye[k] = pivot[k] + away[k] * back;
}
