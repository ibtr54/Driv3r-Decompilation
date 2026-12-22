// The civilian traffic (BOOT_TO_MENU.md section 107): the traffic manager
// [0x8ac318] (ctor 0x410290, tick 0x410e10). It keeps a number of moving
// and parked cars (the mission's EMMS chunk) within a ring around the
// camera, gives each moving car a route of lanes and junction curves
// (roads.h) and drives it with the same controls the player's car has: the
// cars are complete ones (carworld.h), with their contacts, damage and
// loose parts.
//
// Not here: the motorbikes, the parked cars at attractors (kinds 2..8 of 0x412a30: garages,
// car parks), horns and lamps, articulated trucks and the police.
//
// What crashes and guns do to the drivers (sections 109 and 110): the hardest
// hit a car has taken kills its driver, stops the car for good or makes it
// flee; a person with a gun in hand slows those who come and drives off those
// who are past.
//
// Who gets out (section 112): the driver of a car that stands off its way or
// is broken, when the patience runs out, and one who sees a gun ahead. The car
// stays where it is, nobody's; the driver goes on as a civilian (peds.h).
#pragma once

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "carworld.h"
#include "route.h"
#include "doors.h"
#include "drivers.h"
#include "mdpc.h"
#include "roads.h"
#include "vehicle.h"

// The mission's EMMS chunk (0x28 bytes, setup +0xc).
struct TrafficDensity
{
    bool active = false;   // +0x14
    int moving = 0;        // +0x18
    int parked = 0;        // +0x1c
    float in = 120, out = 125;  // +0x20 / +0x24: cars appear at / go beyond (0x410d10)
    void Range(float in, float out);  // 0x410d10: out at most 180, in at least 9.6 less
    bool Load(const std::vector<uint8_t>& mpc);
};

// The additive lagged generator every system of the game has its own of.
struct TrafficRandom
{
    uint32_t v[17] = {};
    int at = 0;
    void Seed(uint32_t s);
    uint32_t Next();
    float Float() { return float(double(Next()) * 2.3283064365386963e-10); }
    int Below(int n) { return int((Next() >> 5) % uint32_t(n)); }
};

// A vehicle id the traffic uses in this city.
struct TrafficModel
{
    const VehicleData* data = nullptr;
    const MdpcPackage* package = nullptr;
    float table[kHandlingKeys] = {};
    int cls = 0;
    float offset = 0, lift = 0;  // WheelOffset; + RestCompression
    float weight = 0;            // 0x71b780 (Miami)
    int drive = kDriveSedan;     // how its driver sits (drivers.h)
    bool heavy = false;          // 0x71b330
    float radius = 3;            // the half diagonal of the bounding box (model +0x830)
    float half[3] = {};          // half width, height, length
    float colour[8][4] = {};     // the handling keys 142..149, RGBA (0x50b000)
    std::vector<int> drawParts;  // per drawn part its model: body, wheels, rims, light bar
    size_t beacon0 = 0;          // the light bar's first drawn part (VehicleData::beacons)
};

// One part of a route: a lane, or a junction's curve.
struct RouteStep
{
    bool conn = false;
    int id = 0;             // RoadNetwork::refs / conns
    bool reversed = false;  // a lane driven from t = 1 to 0
    float length = 0;       // a curve counts as 30 (0x40b1xx)
    float wait = 0;         // how long the car stood near the curve's start
    bool go = false;        // it may enter a give-way curve
};

// 0x4b2698 / 0x4b2724 (section 127): the car simulation's clocks (1/120 s)
// behind 0x4b4cf0, "the car is out of action" (slot vtbl+0x9c = 0x4f6500):
// on its side (the up axis' y below 0.17365, 0x78f2a8; +0xb90) longer than
// 7.5 s, or without a wheel on the ground at 1 m/s or less (+0xb88) longer
// than 5 s (a wheel on the ground for 3 s, +0xb8c, clears it). Not here: the
// slot's own flags (+0x17f0, +0x1f61) and the water (+0x664).
struct DisableClock
{
    float side = 0, strand = 0, ground = 0;
    void Tick(float upY, bool wheelDown, float speed);
    bool Disabled() const { return strand > 5.0f || side > 7.5f; }
};

// A mission's vehicle (section 138, scriptvehicles.h).
struct ScriptedCar
{
    int actor = -1, vehicle = -1;
    int colour = 0;               // the paint's index; -1: rgb
    float rgb[3] = { 1, 1, 1 };
    float pos[3] = {}, q[4] = { 0, 0, 0, 1 };   // the body's
    float heading = 0;
    bool posed = false;  // q counts; else upright by the heading
};

struct TrafficCar
{
    const TrafficModel* model = nullptr;
    int modelIndex = -1;
    int colour = 0;
    bool parked = false;
    int slot = 0;           // 0..11: which ticks it thinks in
    CarWorld world;
    std::deque<RouteStep> route;
    float s = 0;            // along the route from the first step's start
    RoadPoint on;           // the route's point nearest to the car
    float away = 0;         // the distance to it
    bool offRoute = false, settling = true;  // settling: new on the lane, its heading not judged
    bool wrecked = false;
    const char* why = "";      // what it last had to stop for (log)
    bool rested = false;
    int touched = -1000;         // the car's age at its last logged contact
    int blocked = -1;       // the lane it reserves
    float laneWait = 0;     // until it may change lanes
    float controls[5] = {};
    bool handbrake = false;
    int age = 0;
    Driver driver;          // who drives; nobody in a parked car
    // A police car's second officer (0x439790 -> 0x439090 with 1: the part
    // of type 3 and id 0xb); nobody in the others.
    Driver passenger;
    bool dead = false;      // car +0x60: noticed every 40 ticks
    bool flees = false;     // faster, and past lights and crossings
    int mood = 0;           // what was last logged of it
    float pace = 1;         // +0x9f0: the driver's own share of the speed

    // Getting out (section 112)
    bool mayLeave = false;  // this driver is one who does
    float patience = 0;     // seconds of standing before it
    // made with the special driver: he counts (manager +0x3a80) until the
    // car goes (0x415b78, 0x415ee7), also while he is out of it (section 140)
    bool special = false;
    bool abandoned = false; // no longer one of the driving cars
    bool player = false;    // the player sits, or is getting, in it (section 139); abandoned then
    bool police = false;    // a patrol car sent by the police (police.h)
    float rgb[3] = { 1, 1, 1 };  // the paint when colour is -1 (section 138)
    int script = -1;        // a mission's vehicle: its actor (section 138); parked, never streamed here
    bool roadBlock = false; // one of a road block: parked, no officers in it (section 126)
    // Section 127: a number of its own (the police units' link to their car),
    // the stop on the target (0x4236b0 -> the chaser's +0x19 under 0.05 m/s;
    // cleared by 0x422810), the car's out-of-action clock, and its driver
    // out on foot (the car stands, no longer chasing).
    int serial = 0;
    bool arrived = false;
    DisableClock disable;
    bool crewOut = false;
    // The pursuit (section 118): the driver's mode (slot +8 vtbl+0xc, +0x534:
    // 5 patrol, 3 chase, 4 released), the light bar (slot +0xac) and its
    // phase (+0x17e4, 0x4fca10). Which cars chase is the police allocator's
    // (police.h, section 125).
    int mode = 0;
    bool lights = false;
    float flash = 0;
    float chaseSteer = 0;   // +0x3c: moves 0.25 an update, within +-1.1 (0x422810)
    // The stuck test (0x423927, section 124): updates counted (+0x42, 7),
    // the drive summed (+0x44), the speed at the start (+0x48), 1 / mass at
    // the join (+4, 0x420cf0); near the target: straight back (+0x5f) or on
    // (+0x5e) until 7.7 m away; far: the follower's starts the way it was
    // not pushing, on (+0x2ece = follower +0x108a, timer +0x58) or back
    // (+0x2ecd = +0x1089, timer +0x50), 0xf0 less 5 an update; waiting for a
    // new path with no controls (+0x7744, 0x421eb0)
    int stuckCount = 0;
    float stuckDrive = 0, stuckSpeed = 0, invMass = 0;
    bool backOut = false, pushOut = false;
    bool startsOn = false, startsBack = false;
    int startsOnLeft = 0, startsBackLeft = 0;
    bool waitPath = false;
    // The chase's route (section 122), the chaser's lists (count +0x1908,
    // cursor +0x1914): oldest first, the cursor an index into them.
    std::vector<float> path;    // the rabbit list (x, z; +0x76f8): the hex search to the next waypoint
    std::vector<int> pathSector;  // its nodes' sectors (+0x15)
    size_t pathAt = 0;
    std::vector<RoutePiece> trail;  // the road pieces to the target (+0x2ed0, +0x44b8), the target's last
    size_t trailAt = 0;             // its cursor (+0x15f4): the piece driven on
    RoutePiece trailFrom[2], trailTo[2];  // the road search's starts and goals (+0xe80.. of +0x9c)
    bool trailSearch = false;       // +0xed1 of +0x9c: 0x42e250 searches on the next update
    std::vector<float> ways;        // the waypoints (x, z; +0x44d0 list +0x1908): 15 m apart on the trail
    std::vector<int> waySector;
    size_t waysAt = 0;              // its cursor (+0x5de4): the one the rabbit list leads to
    int chaseIndex = 0;             // 0..4: its turn in 0x4255c0's cycle (+0x28a)
    float rabbit[2] = {};      // the point driven at (+0x7720, 0x422000)
    float rabbitSpeed = 0;     // its speed (+0x7730)
    float rabbitHeading = 0;   // the way it runs (+0x7734)
    unsigned brakeCount = 0;   // the brake's pulse (+0x38)
    // 0x422810's state (section 123): the slip it last measured (+0x7748,
    // which 0x422000 reads on the next update), the point's velocity
    // (+0x7728), and the sharp corner: its count (+0x40) and mode (+0x41)
    float chaseSlip = 0;
    float rabbitVel[2] = {};
    int cornerCount = 0;
    bool cornerMode = false;
    int replanWait = 12;       // 0x42b6e0's counter (+0x1088)
    float exitShift = 0;    // what brings the clips' end onto the ground
    bool groundStart = false; // on the roof: the way starts on the ground
    float startGround = 0;    // (0x4d2b00 -> 0x4d2ba0 with param 4 set), there
    CarDoor door;
    CarDoor door2;          // the second officer's (0x20, the right; section 129)

    // Drawing: the parts in the world after Traffic::Draw.
    std::vector<float> local, worlds, dent, panel, glow;  // glow: alpha (1 but the light bar's)
    std::vector<uint8_t> hidden;
    float drawn[16] = {};   // the body's matrix there
    void Place(float f);    // between the last two ticks
    float Speed() const;    // along its own nose
    int DrawPartOfRecord(int record) const;
};

// A driver who has got out.
struct TrafficLeaver
{
    int character = -1;
    float pos[3] = {}, heading = 0;  // the feet
    bool dead = false;               // shot on the way
    const AnimClip* lying = nullptr; // dead, pulled out: the clip whose end he lies in (section 139)
    int script = -1;                 // out of this mission's vehicle (its actor; section 139)
    // A police officer (section 127): his personality in DEFAULT.ACP (3 a
    // car's driver, 4 its second officer or one at a road block; 0x439430 /
    // 0x439790) and his car (TrafficCar::serial; -1 none).
    int officer = 0, car = -1;
    // Section 140: the armed special driver (0x413e60), out of car; thrown,
    // tried: as Driver's.
    bool special = false, thrown = false, tried = false;
};

// What the traffic sees of the player.
struct TrafficPlayer
{
    CarWorld* car = nullptr;  // the player's own car, occupied or not
    bool driven = false;      // he is in one of the traffic's (TrafficCar::player)
    bool onFoot = false;
    float foot[3] = {}, footVel[3] = {};
    bool armed = false;       // on foot with a gun in hand
};

class Traffic
{
public:
    // 0x4d25b0's branch for a car on its roof: the person's shape at a place
    // beside the seat, on the ground (place: where it was tried). self: the
    // car being left; playerCar: the player's, when not that one.
    bool RoofRoom(const float car[16], const float seat[3], float groundY, const CarWorld* self,
                  const CarWorld* playerCar, float place[3]) const;
    const CollisionWorld* collision = nullptr;
    const CityGround* ground = nullptr;
    Props* props = nullptr;
    const Drivers* drivers = nullptr;  // nullptr: nobody drives
    void (*log)(const char* fmt, ...) = nullptr;

    // handling: a vehicle's table (false: none). False: no roads, no
    // models or a mission without traffic.
    bool Init(const RoadNetwork& roads, const std::vector<VehicleData>& vehicles, const std::vector<int>& packages,
              const std::vector<MdpcPackage>& all, const TrafficDensity& density,
              const std::function<bool(int id, float table[kHandlingKeys])>& handling, uint32_t seed);
    void Clear();
    bool Active() const { return active_; }
    const std::vector<std::unique_ptr<TrafficModel>>& Models() const { return models_; }

    // The level's first cars, all around eye (0x412a30 with first set).
    void Fill(const float eye[3], const TrafficPlayer& player);
    // Section 141, a script's setting: how many are kept (0x488730; too
    // many there stay until they are left behind) and the radii.
    void SetDensity(int moving, int parked) { density_.moving = moving, density_.parked = parked; }
    void SetRange(float in, float out) { density_.Range(in, out); }
    // 0x415af0 with 0: the civilian cars go at once, those left by their
    // drivers too; not the police's or a mission's. The one the player is in
    // stays (stand-in). How many went.
    int ClearCars();
    // One 1/120 s tick after the player's car's.
    void Step(const float eye[3], const TrafficPlayer& player);
    // The player's car against the traffic, in the pairs' phase of its step.
    // playerIn: he drives it (else its contacts are no crimes of his).
    void PairsWith(CarWorld& car, bool playerIn);
    // A contact of the player's car with a traffic car (the contact callback
    // 0x44a820 -> police vtbl+0xdc): J the impulse.
    std::function<void(const TrafficCar& car, const float J[3])> onPlayerHit;
    const RoadNetwork& Roads() const { return roads_; }
    // 0x529730 for the drivers: the nearest one (dead ones too) on a bullet's
    // way, dir of length 1, and how far; nullptr: none.
    TrafficCar* DriverOnRay(const float from[3], const float dir[3], float& distance) const;
    // 0x4c1d20: in a vehicle any hit kills.
    void Kill(TrafficCar& c, const char* how);
    // 0x435db0's patrol: a police car on a lane about 180 m away (+0x408),
    // coming towards the player; policeId: the city's police model.
    // 0x435db0 (section 126), from the view eye (x, z used): ahead, the unit
    // way to 100 m ahead of the felon; vel, the view's velocity; drift, its
    // smoothed one (Police::ViewDrift). A car for the chase joins it at once,
    // else a patrol car. RoadBlock: false when none is laid out.
    TrafficCar* SendPolice(const float eye[3], const float ahead[2], const float vel[2], const float drift[2],
                           const TrafficPlayer& player, bool chaser);
    // officers: those put beside the cars (0x4396c0), each in left.
    bool RoadBlock(const float eye[3], const float ahead[2], const TrafficPlayer& player, int& officers);
    void JoinChase(TrafficCar* c);
    // Section 127, the allocator's orders (0x434dd0's tail): the driver gets
    // out (brain vtbl+4: 0x4d6ae0, state 2) by a door as a civilian does, the
    // car out of the chase and standing; the second officer gets out by his
    // own door with the clips of his seat (0x4d1370 / 0x4d2180 for seat 1:
    // eAct_ExitVehicle_Rhs_*, no shuffle; section 129). CrewIn: an officer
    // at the driver's door gets in (0x4cf720's clips 0x39..0x3d, as the
    // player; open: the door hangs open, from 0x3c); seated, the car patrols
    // again. False: no car.
    bool CrewOut(TrafficCar& c, bool driver, const TrafficPlayer& player);
    bool CrewIn(int serial, int character, const float pos[3], float heading);
    // Section 140: the special driver, at the door of the car he was thrown
    // out of (0x419370); seated: the player sits in it and is pulled out.
    bool BackIn(int serial, int character, const float pos[3], float heading, bool seated);
    TrafficCar* BySerial(int serial) const;
    // The driver's door (feet on the ground, facing the car): where an
    // officer goes to sit in again (0x41ec70's place and heading): where
    // the getting-in clips start.
    // taken: also of the car the player is in (section 140).
    bool DoorPoint(int serial, float at[3], float& heading, bool taken = false) const;
    // The seat's frame for those clips (the car's axes, the seat point less
    // OnFoot::kSeatRoot).
    void SeatFrame(const TrafficCar& c, const float car[16], float seat[16]) const;
    int PoliceCars() const;     // the police's moving cars (not a road block's)
    int PoliceRecords() const;  // all of them (0x4395a0: at most 5)
    // The pursuit, every tick: the police allocator's orders (0x434dd0,
    // Police::Tick's units; order[i] for cars[i]: 1 into the chase, -1 out
    // of it, 0 nothing; section 125). Returns how many cars joined this tick.
    int Pursuit(const float target[3], float heading, float speed, const std::vector<int>& order);
    const class ChaseGrid* grid = nullptr;  // the city's GEBR grid (chase.h), for the chase's paths
    float targetHeading_ = 0, targetSpeed_ = 0;
    int policeId = -1;
    // Section 138: the mission's vehicles. extraModels before Init.
    std::vector<int> extraModels;
    bool HasModel(int vehicle) const;
    TrafficCar* AddScripted(const ScriptedCar& s);  // nullptr: no such model
    TrafficCar* FindScripted(int actor) const;
    void RemoveScripted(int actor);

    // Section 139: the player takes a car: out of the driving list (0x40be40)
    // and the chase; his controls are the caller's from now on. Give: he is
    // out of it; it stands there, nobody's.
    void Take(TrafficCar& c);
    void Give(TrafficCar& c);
    // Its driver leaves because of him (0x4ca4d0, reason 2). pulled: by the
    // clips 0x46..0x49 at once; else by himself through his own door
    // (0x4cf8d0 at 0x41), pulled when he cannot.
    void ThrowOut(TrafficCar& c, bool pulled, const TrafficPlayer& player);

    // The frame of a driver who is getting out of a car with this matrix: the
    // axes, and the place of the hips.
    // second: the second officer's (section 129).
    void ExitFrame(const TrafficCar& c, const float car[16], float frame[16], bool second = false) const;

    std::vector<std::unique_ptr<TrafficCar>> cars;
    std::vector<TrafficLeaver> left;   // since the caller last emptied it
    // A driver opens (false) or slams (true) the car's door: 0x4aec90 / 0x4aed20.
    std::function<void(const TrafficCar& car, bool slam)> doorSound;
    // Section 140: Hijack (0x4f) begins on the player's car: he is put out.
    // False: he sits there no more.
    std::function<bool(TrafficCar& car)> onHijack;
    std::function<bool(const float at[3])> occupied;  // somebody on foot within 0.4 m
    int made = 0, removed = 0, hits = 0, gotOut = 0;

private:
    struct Candidate { int road; float t, dt; float dir[2]; };
    void Place(const float eye[3], const TrafficPlayer& player, bool first);
    bool PlaceMoving(const float eye[3], const TrafficPlayer& player, bool first);
    bool PlaceParked(const float eye[3], const TrafficPlayer& player, bool first);
    int PickModel(bool parked);
    void Around(const float eye[3], std::vector<Candidate>& out) const;    // 0x4443a0: road parts within the radius
    void Crossings(const float eye[3], std::vector<Candidate>& out) const; // 0x40ed00: where roads cross it
    const Candidate* Choose(const std::vector<Candidate>& list, bool parking, bool first);
    bool Clear(const float pos[3], const float dir[3], float speed, float radius, float seconds, const TrafficPlayer& player);
    // 0x5a22b0 (section 126): a flat disc of the radius 0.5 m above pos
    // against the cars' boxes, the player's car and the player on foot
    bool Space(const float pos[3], float radius, const TrafficPlayer& player) const;
    TrafficCar* Spawn(int model, const float pos[3], const float dir[3], float speed);
    void Remove(size_t k);
    RoadPoint RouteAt(const TrafficCar& c, float s) const;
    float RouteLength(const TrafficCar& c) const;
    void Extend(TrafficCar& c);
    void Track(TrafficCar& c);
    void Drive(TrafficCar& c, const TrafficPlayer& player);
    // mode 3 (0x420eb0): on its turns of 0x4255c0's cycle the plan (the road
    // route and the waypoints), the follower and the controls (0x422000 ->
    // 0x422810); section 122
    void Pursue(TrafficCar& c, const TrafficPlayer& player, bool plan, bool follow, bool control);
    void RoadRoute(TrafficCar& c, bool plan);                 // 0x42dd20 + 0x42e250
    void Waypoints(TrafficCar& c, float rabbitHeading);       // 0x429140
    bool WaySearch(TrafficCar& c, float fx, float fz, float heading, float speed, float gx, float gz, int gs);  // 0x42a920 -> 0x42a6c0
    bool Follow(TrafficCar& c, const struct ChaseObstacles& movers, float rabbitHeading);  // 0x42b6e0 + 0x42bb70
    float Gap2(const TrafficCar& c) const;                    // 0x420eb0's p (param_7 of 0x422000 / 0x422810)
    float RabbitCap(float p) const;                           // 0x422000's speed
    int chaseTick_ = 0, chaseTurn_ = 0;  // 0x4255c0: +0x289 (0..10) and +0x28a (0..4)
    float target_[3] = {};
    int planLog_ = 0;
    int stuckLog_ = 0;
    bool ChangeLane(TrafficCar& c, float speed);
    float StopDistance(TrafficCar& c, float speed, float front);
    float TargetSpeed(const TrafficCar& c) const;
    void StepSpeeds(const TrafficCar& c, size_t step, float at, float& cur, float& len, float& along, float& next) const;
    float LaneSpeed(const TrafficCar& c, const RouteStep& r, float piece) const;
    const int* LightOf(const RouteStep& r) const;
    void Block(TrafficCar& c, int ref);
    int WantsOut(TrafficCar& c) const;  // 0x410e10: the reason, 0: none
    void Leave(TrafficCar& c, int reason, const TrafficPlayer& player);
    const char* ExitWay(TrafficCar& c, const TrafficPlayer& player);
    bool Room(TrafficCar& c, const TrafficPlayer& player, bool second = false) const;  // 0x4d25b0
    void StepExit(TrafficCar& c, bool second = false);
    void FinishExit(TrafficCar& c, bool second = false);
    void StepEnter(TrafficCar& c);
    void SitAt(TrafficCar& c, int character, const float pos[3], float heading, bool victim);

    RoadNetwork roads_;
    struct Bound { float centre[2], radius; };
    std::vector<Bound> bounds_;     // per road
    std::vector<std::unique_ptr<TrafficModel>> models_;
    std::vector<int> recent_;       // the last models made, newest first (0x416fa0)
    std::vector<int> reserved_;     // per lane reference (0x40f1d0 / 0x40f270)
    TrafficDensity density_;
    TrafficRandom random_;
    bool active_ = false;
    int tick_ = 0, cursor_ = 0, serial_ = 0;
    float lastEye_[2] = {}, motion_[2] = {}, eyeSpeed_ = 0;
    bool haveEye_ = false;
    int logged_ = 0, moodLog_ = 0;
    bool armed_ = false;            // +0x3b2b: somebody has a gun in hand,
    float armedAt_[3] = {};         // +0x3b2c: there; looked for every 40 ticks
};
