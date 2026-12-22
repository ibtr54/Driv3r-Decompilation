// The civilians on foot (BOOT_TO_MENU.md section 111): the people manager's
// own part of the tick (0x4c9d60 -> 0x4caa80), their behaviours (personality
// 5 of Missions\Personalities\Default.acp, 0x418c80) and how a wish becomes
// a movement (0x4d40e0).
//
// Every 61 ticks one more is put on a footpath (RoadNetwork::Entry::walk)
// where it crosses the 58.4 m circle around the camera, up to 8; farther than
// 68 m they go. A behaviour answers with an acceleration; four groups are
// asked in turn and the first with an answer wins:
//   2        walls and posts in the way: three rays, the posts by distance
//   9 + 11   cars about to pass within 3 m: aside; people with a gun in
//            hand, explosions: away, and they never calm down
//   8        people closer than 4 m: apart
//   4        along the footpath
//
// Not here: the people who stand or sit at the city's attractors (0x4cae10,
// 0x4cb030), the head that looks at cars and at the player (+0x190), voices,
// the police. Stand-ins are marked in peds.cpp.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "anim.h"
#include "collision.h"
#include "drivers.h"
#include "onfoot.h"
#include "props.h"
#include "roads.h"
#include "traffic.h"

// A vehicle as the people meet it.
struct PedVehicle
{
    float pos[3] = {}, dir[3] = {};  // dir: its nose
    float speed = 0;                 // along the nose
    bool driven = false;             // somebody sits in it
    bool player = false;             // the player's car (the police's crimes)
    std::vector<FootObstacle> boxes;
};

struct PedPlayer
{
    bool onFoot = false, armed = false, dead = false;
    float pos[3] = {};  // the feet
    float felony = 0;   // the police's (0x8ac320 vtbl+0x54), section 127
    // Section 128: where the officers aim and how wide he is to a bullet
    // (on foot the program's body, 0.3 m; in a car the car's half width,
    // a stand-in for its box); arrested (character +0x184f, vtbl+0x134).
    float target[3] = {};
    float body[3] = {}, radius = 0.3f, halfHeight = 0.9f;  // his shape to a bullet
    bool busted = false;
};

// An officer's shot (0x41a990 -> character vtbl+0x1f4 = 0x4c13e0): from his
// eye along his facing with the gun's spread; real: a bullet ([0x8ac49c]
// vtbl+4), else only the gesture (section 128).
struct PedShot
{
    float from[3], dir[3];
    int gun = 1, shooter = -1;
    bool real = false;
};

// A mission's character (section 137, characters.h): what his actor and
// his personality say.
struct ScriptPerson
{
    int actor = -1, character = -1, category = 12;
    float pos[3] = {}, heading = 0;  // the feet
    float health = 1, vulnerability = 1;
    bool tough = false;              // +0x183c
    int gun = -1;
    bool fights = false, seeks = false;     // behaviours 6 and 0
    bool crouch = false, dive = false;
    float burst = 0, pause = 0;
    float stop = 0, slow = 1;
    bool face = false;
};

struct Pedestrian
{
    // A behaviour's clock in 0x418c80: asked when timer reaches interval.
    struct Clock { float interval = 60, timer = 120, most = 60, least = 1, step = 60; };
    enum class State { Walk, Thrown, Down, GetUp, Dead };
    struct Play { ClipBinding clip; uint32_t flags = 0; float t = 0; int action = -1; };

    int character = -1;
    State state = State::Walk;
    float pos[3] = {}, heading = 0, before[4] = {};  // feet; before: the last tick's x y z heading
    float health = 1;
    int ticks = 0;              // in this state

    // 0x4d4060, the mover at character +0x1774
    float accel[2] = {};        // x, z: the smoothed acceleration
    float speed = 0;
    bool contact = false;       // +0x1740: ran into something in the last tick
    float maxSpeed = 2, maxAccel = 2;    // +0x24, +0x28
    float ownSpeed = 2, ownAccel = 2;    // what they go back to: 5 and 1 for who left a car
    bool driver = false;        // left a car: does not count among the 8
    float askSpeed = 0, askAccel = 0;    // +0x2c, +0x30: the largest of a tick

    Clock clock[4];             // 2, 11, 8; 9 and 4 are asked every tick
    std::vector<int> seen;      // 0x41a300: Pedestrian indices, -1 the player
    bool alert = false;         // sees all around, not only ahead (+0xc = -1)
    bool look = false;          // look round at once, not at the next 21st tick

    // 4: the footpath
    int ref = -1, entered = 0;  // the lane; the end it came in by (+0x38)
    int count = 0;
    bool correcting = true;
    // 2
    bool probed = false;
    float normal[3][2] = {};
    bool struck[3] = {};
    int postTicks = 0;
    float postAt[2] = {};
    std::vector<int> posts;     // into Pedestrians::posts_
    // 9
    int dodge = -1;
    float dodgeDir[2] = {}, dodgeForce = 0;
    // 11
    bool flees = false;
    float fleeDir[2] = {};

    // A police officer (section 127): his personality (3 a car's driver, 4
    // the second officer or one at a road block), his car (Traffic serial,
    // -1 none); the target the choice gave him (0x41a510: the player, +0x3e8
    // / +0x3ec); type 5's errand back to the driver's door (0x41ec70).
    int officer = 0, car = -1;
    // Section 137: the category (character +0x1c: 1 the police, 12 the
    // civilians) and a mission's character (script.actor; -1 none).
    int category = 12;
    ScriptPerson script;
    bool hasTarget = false;
    bool entering = false;
    // Section 140: the armed special driver, out of his car (category 8,
    // personality 7); at the door he waits while somebody gets in or out.
    bool special = false, waits = false;
    float door[3] = {}, doorHeading = 0;
    float face = 0;
    bool facing = false;        // type 0 / 5 turn him this tick (0x41c890 param_2)

    // Section 128: the gun fight (type 6, class 0x6d, 0x41bd40) and the aim
    // controller (character +0x318, 0x526450). gun: the type 0x438850 gave
    // him (1, or 4 while the player is seen); drawn at the first look at a
    // wanted target (0x41a990 0 -> 0x4c1290).
    int gun = -1, gunType = -1; // +0x24: the type the wait was counted for
    bool gunOut = false;        // +0x1634
    // Section 130, as the player's (onfoot.cpp GunTick / FullPose): the
    // gun handler +0x1644 (0x4cd850 from vtbl+0x1dc) reaches in and pulls
    // out (the overlay, drawn = 2 when the gun is in hand); the shoot layer
    // (eAct_Shoot 0x8b, Aiming) with the kick from each shot, up 240 ticks
    // after the last (0x4be4b0).
    Play over;
    int drawStep = 0;           // 1 reaching in, 2 pulling out, 0 none
    float overWeight = 0, aimWeight = 0, recoil = 1;
    int armTicks = 0;
    bool crouchOnHit = false, dive = false;  // +0x3c, +0x3e
    float burstLength = 0, pauseLength = 0;  // +0x54, +0x58
    float burst = 0, pause = 0; // +0x4c, +0x50
    int shotWait = 0;           // +0x28, ticks
    int crouchTicks = 0;        // +0x5c
    bool crouched = false;      // +0x1708 (0x4c2a90 holds him still)
    float lastHealth = 1;       // +0x60
    int shout = 0, arrest = 0;  // +0x44, +0x68
    int aimTicks = 0;           // controller +0xbc
    bool aimFresh = true;       // controller +0xb8
    bool aimKept = false;       // controller +0xb4: the player is its target
    bool aimHas = false;        // +0x364: in the cone this tick
    int answer = 0;             // type 6's last answer (7: hit; 1: firing near)
    int busy = 0;               // ticks a whole-body action (dive, crouch) holds him

    float velocity[3] = {};     // thrown or falling
    Play body, from, hit;       // from: the clip it fades out of
    float fade = 1;
    int logged = -1;
};

class Pedestrians
{
public:
    const CollisionWorld* collision = nullptr;
    const CityGround* ground = nullptr;
    const Props* props = nullptr;
    void (*log)(const char* fmt, ...) = nullptr;
    // 0x4c5d50 -> 0x4c5f44: a vehicle threw somebody (police vtbl+0xe4).
    std::function<void(const PedVehicle& by)> onStruck;

    // The files must outlive this. False: no footpaths or nobody to walk.
    bool Init(const RoadNetwork& roads, const CharacterFile& file, const AnimBank& bank, const AnimLookup& lookup,
              const Drivers& who, uint32_t seed);
    void Clear() { active_ = false, people.clear(); }
    bool Active() const { return active_; }

    // One 1/120 s tick. push: how far the people move the player aside
    // (0x4c9d60's last part: x, z).
    void Step(const float eye[3], const std::vector<PedVehicle>& cars, const PedPlayer& player, float push[2]);
    // 0x41a240, 0x4ca9f0: a driver who has got out runs along the nearest
    // footpath.
    // lying: dead already, in this clip's last pose (section 139).
    void Add(int character, const float feet[3], float heading, bool dead, const AnimClip* lying = nullptr);
    // 0x439790 / 0x4396c0 (section 127): a police officer on foot, from his
    // car or at a road block.
    void AddOfficer(const TrafficLeaver& l, int gun);
    void Lie(Pedestrian& p, const AnimClip* clip);
    // Section 140: the special driver. One the player threw out goes back
    // to his car once, by chance 1/2 (0x418c80 -> 0x419370).
    void AddSpecial(const TrafficLeaver& l);
    // Section 137: a mission's character; one with no health lies dead.
    bool AddScripted(const ScriptPerson& s);
    void RemoveScripted(int actor);
    int FindScripted(int actor) const;  // into people; -1: none
    // Section 141 (0x415af0): the traffic's drivers who are out of their
    // cars go, the dead too. How many.
    int RemoveDrivers();
    void SetScriptedHealth(int actor, float health);
    // The allocator's order back into the car (0x434dd0's tail): to the door.
    void Enter(size_t i, const float door[3], float heading);
    // Officers who reached their door this tick: the caller starts their
    // getting in (Traffic::CrewIn); they are gone from people.
    struct Entered { int car, character; float pos[3], heading; bool special; };
    std::vector<Entered> entered;
    // Somebody (not dead) within this distance.
    bool Near(const float at[3], float distance) const;
    // 0x41a820: a shot from here: all within 32 m look around.
    void Shot(const float from[3]);
    // 0x7e98d4: an explosion: for 3 s people within 20 m run from it.
    void Alarm(const float at[3]);
    // The nearest living one on a bullet's way (dir of length 1); -1: none.
    int OnRay(const float from[3], const float dir[3], float& distance) const;
    // 0x4c1d20: damage 1 is a full health (an officer takes half).
    void Hurt(int i, float damage, const float from[3]);
    // Section 128. An officer on a bullet's way from shooter (excluded); as
    // OnRay.
    int OnRayBut(const float from[3], const float dir[3], float& distance, int shooter) const;
    // 0x41a8f0 from 0x527ad0: the player hurt somebody of category 1 (an
    // officer): 0x7e989c[1] up to 3; the police attack (+0x3ec) from then.
    void PlayerHurtOfficer();
    int Hostility() const { return hostile_; }
    // The officers' shots of this tick (section 128): the caller fires them.
    std::vector<PedShot> shots;
    // 0x41c320: an officer held the player 320 ticks (section 128).
    bool busted = false;

    // As Drivers::Draw.
    bool Draw(const Pedestrian& p, float f, float world[16], std::vector<float>& skin) const;
    // His gun in his right hand (section 130): a model of the guns' package
    // (GunType::model) and its World; -1: none.
    int GunModel(const Pedestrian& p) const;
    void GunWorld(const Pedestrian& p, const float world[16], const std::vector<float>& skin, float out[16]) const;
    const CharacterData& Character(const Pedestrian& p) const { return file_->characters[size_t(p.character)]; }

    std::vector<Pedestrian> people;
    int made = 0, removed = 0;

private:
    struct Spot { int road; float t; float dir[2]; };
    void Place(const float eye[3], const std::vector<PedVehicle>& cars, const PedPlayer& player);
    void Spots(const float eye[3], bool anywhere, std::vector<Spot>& out) const;
    float Nearest(int ref, const float p[2], float out[3]) const;
    void Neighbours(const PedPlayer& player, bool fresh);
    void Wish(Pedestrian& p, const std::vector<PedVehicle>& cars, const PedPlayer& player, float out[2]);
    int Walls(Pedestrian& p, float out[2]);
    void Probe(Pedestrian& p, const std::vector<PedVehicle>& cars);
    bool Dodge(Pedestrian& p, const std::vector<PedVehicle>& cars, float out[2]);
    bool Flee(Pedestrian& p, const PedPlayer& player, float out[2]);
    bool Apart(const Pedestrian& p, const PedPlayer& player, float out[2]) const;
    void Follow(Pedestrian& p, float out[2]);
    bool NearestPath(Pedestrian& p, float& distance);
    void OfficerWish(Pedestrian& p, const std::vector<PedVehicle>& cars, const PedPlayer& player, float out[2]);
    void ScriptedWish(Pedestrian& p, const std::vector<PedVehicle>& cars, const PedPlayer& player, float out[2]);
    bool Seek(Pedestrian& p, const float at[3], float stop, float slow, bool face, float out[2]);
    bool ToDoor(Pedestrian& p, float out[2]);
    void Choose(const PedPlayer& player);
    int Fight(Pedestrian& p, const PedPlayer& player);
    void Aim(Pedestrian& p, const PedPlayer& player);
    bool Sight(const float from[3], const float to[3]) const;
    bool ArrestOrShoot(Pedestrian& p, float d2, const PedPlayer& player);
    bool LineOfFire(const Pedestrian& p, const PedPlayer& player) const;
    int DiveAction(Pedestrian& p);
    void Shoot(Pedestrian& p, bool real);
    void Move(Pedestrian& p, const float wish[2]);
    void Collide(Pedestrian& p, const std::vector<PedVehicle>& cars);
    bool Ground(const Pedestrian& p, float& height) const;
    bool Play(Pedestrian& p, int action, const char* name, const char* condition = "Default");
    static const char* Carry(const Pedestrian& p);    // section 130
    bool PlayOver(Pedestrian& p, const char* name);
    void GunTick(Pedestrian& p);
    void Die(Pedestrian& p, int action);
    void Say(Pedestrian& p, int what, const char* text);
    bool Sample(const Pedestrian::Play& p, const Skeleton& s, Pose& pose) const;
    size_t SkeletonOf(const Pedestrian& p) const;

    const RoadNetwork* roads_ = nullptr;
    const CharacterFile* file_ = nullptr;
    const AnimBank* bank_ = nullptr;
    const AnimLookup* lookup_ = nullptr;
    const Drivers* who_ = nullptr;
    struct Bound { float centre[2], radius; };
    std::vector<Bound> bounds_;
    struct Post { float at[2], y, radius; int instance; };
    std::vector<Post> posts_;
    TrafficRandom random_;
    bool active_ = false, later_ = false;
    int tick_ = 0, wait_ = 60, logged_ = 0;
    float lastEye_[2] = {}, motion_[2] = {}, eyeSpeed_ = 0;
    bool haveEye_ = false;
    int alarm_ = 0;
    float alarmAt_[3] = {};
    int hostile_ = 0;  // 0x7e989c[1]
};
