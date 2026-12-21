// The player's car as a physics system (BOOT_TO_MENU.md section 94): the
// car's simulation (carsim.h), its body and contacts with the city
// (contact.h), the vehicle slot's damage records and marks (damage.h,
// marks.h), the hinged and torn-off parts in the car's group (panels.h) and
// the wheels that came off. Step is one 1/120 s tick of the world (0x4a7410)
// for the car: the slot's pre-tick, the car's tick and controls, the
// physics step's contacts (and through them the slot's contact listener),
// the free bodies' contacts, then the integration or the group's solver.
//
// The program (main.cpp) and the end-to-end crash replay
// (tests\crashreplay.cpp) both run the car through this class, so the
// replay checks the program's own pipeline. Everything that only draws (the
// parts' draw matrices, the wheels' visuals beyond the slot's block, the
// smoke particles, the camera) stays with the caller, reached through the
// hooks below.
#pragma once

#include <deque>
#include <functional>
#include <vector>

#include "carsim.h"
#include "collision.h"
#include "contact.h"
#include "damage.h"
#include "marks.h"
#include "panels.h"
#include "physics.h"
#include "props.h"
#include "smoke.h"
#include "vehicle.h"

// The wheel rays (0x5a0820) against the city's static collision (the
// placed instances' PDL shapes) and its GRTD ground (collision.h). The
// dynamic props are not in the world yet (no bodies), so the car passes
// through them.
class WorldRays : public WheelRayCaster
{
public:
    const CollisionWorld* world = nullptr;
    const CityGround* ground = nullptr;
    void Cast(WheelRay* rays, WheelHit* hits, int count) override;
};

class CarWorld
{
public:
    // The world the car lives in (set before Init; props may be null).
    const CollisionWorld* collision = nullptr;
    const CityGround* ground = nullptr;
    Props* props = nullptr;
    // printf-style log (main.cpp: its Log); null: nothing logged.
    void (*log)(const char* fmt, ...) = nullptr;

    // Hooks for the caller's draw (optional):
    // a damage record's part got a body of its own (hinged, or torn off the
    // car directly): q is the damage's request (its matrix: the part's pose).
    std::function<void(const DamageRequest& q)> onPartBody;
    // the tick's effects block ran (or not): the smoke, spray and skid
    // decision (CarSim::Effects) at its place in the car's tick.
    std::function<void(bool ran, const CarSmokeState& smoke)> onEffects;
    // Around the group's solver call (tests: before = false, after = true).
    std::function<void(bool after)> onGroupStep;
    // Before the loose parts and wheels are integrated (tests).
    std::function<void()> onLooseStep;
    // After the slot's pre-tick (damage, tear-off, hinging) and before the
    // car's tick: where the game's 25 Hz car state is taken (tests).
    std::function<void()> onBeforeCarTick;

    // The wheels that came off (0x506cd0): free bodies, their shapes about
    // their centre; drawRel is the caller's (the wheel's draw matrix
    // relative to the body, set in onWheelOff).
    struct LooseWheel
    {
        RigidBody body;
        std::vector<VehicleData::Shape> shapes;
        float drawRel[16] = {};
        int wheel = -1;  // index into the vehicle's wheels
        int ticks = 0;   // steps since it came off (the log)
    };
    std::function<void(LooseWheel& lw)> onWheelOff;

    // The debris of broken props (BOOT_TO_MENU.md section 104): the debris
    // manager [0x8ac450]'s ring of 20 slots ([0x7a1a74], 0xa0 bytes; vtbl
    // 0x787830): 0x4e0470 builds the record (W = the type's first part x
    // the instance (D3DX), its quaternion (0x43e1a0) and position, the
    // part's physics model's inertia and mass, the PDL entry, class flag 1)
    // and 0x4e5150 makes the body in the next slot (freeing the one there):
    // 0x5a0b60 (the entry's shapes, placed), mass, inertia (0x5a1440), +0x70
    // 6, velocity and spin 0, +0x7c 0xd. A free body from then on (the
    // world's step); drawRel (the part's inverse, record +0x00) times the
    // body's matrix is the prop's model's place (0x4e2860).
    struct PropDebris
    {
        bool active = false;
        RigidBody body;
        std::vector<VehicleData::Shape> shapes;
        float drawRel[16] = {};
        int instance = -1;  // the city instance (the prop)
        int ticks = 0;
    };
    static const int kDebrisSlots = 20;
    PropDebris propDebris[kDebrisSlots];
    int debrisNext = 0;
    // a prop's debris was made (or freed: active false) in slot k
    std::function<void(int k)> onPropDebris;
    // 0x4e0470 + 0x4e5150 for a broken prop (city instance).
    void SpawnPropDebris(int instance);
    // A traffic car's world: the debris of every prop belongs to this one
    // (the game has one ring), which also moves it. Null: this car's own.
    CarWorld* debrisOwner = nullptr;

    // The end of the pairs' phase (0x5a31f0): where the car meets other
    // cars (traffic.h).
    std::function<void()> onPairs;
    // This car's body against another car's: one contact, heard by the
    // damage listeners of both. Stand-in: a car with hinged parts takes the
    // hit as its body alone when the other one has some too.
    // J: when given, the impulse on this car (or on the other one; the
    // crimes read its size only).
    bool PairWith(CarWorld& other, float* J = nullptr);

    // The car's physics set up for vehicle v (id, handling table T, the
    // creation pose pos / heading) as main.cpp InitCar did: the model's
    // wheel data, Create, the automatic gearbox, the rays, the shapes and
    // the surface rename, the slot's damage records, marks and dent, an
    // empty group, the wheel block. The table must outlive the car.
    void Init(const VehicleData& v, int id, const float* T, float wheelOffset, const float pos[3], float heading);

    // One 1/120 s tick with the driver's latest controls (SetControls'
    // c[0..4] and handbrake). Returns the number of the car body's contacts
    // with the world this tick.
    int Step(const float controls[5], bool handbrake);

    // The slot's contact listener (0x503fb0, damage.h) for one of the car
    // body's contacts (BodyContacts::onImpulse); hitRecord >= 0: A is the
    // body of that record's hinged part, of mass massA (its contacts with
    // the world reach the slot's listener too: BOOT_TO_MENU.md section 97).
    void Impact(const BodyContact& c, const float J[3], int hitRecord = -1, float massA = 0);
    // The largest |J| squared any contact has given the car (0x406940, the
    // traffic's listener in front of the slot's; never lowered).
    float hardest = 0;
    // The hinged parts' matrices and joint values for the damage's tests.
    void SyncPanels();
    // 0x4f98b0 for a state the damage asks for (timer: the bonnet timer's).
    void DamageState(const DamageRequest& q, bool timer = false);
    // 0x506cd0: the wheel of slot `slot` comes off as a free body.
    void SpawnLooseWheel(int slot);

    CarSim car;
    RigidBody body;
    WorldRays rays;
    BodyContacts contacts;               // the car body's
    BodyContacts debrisContacts;         // the loose parts' with the world
    std::vector<VehicleData::Shape> shapes;
    const VehicleData* vehicle = nullptr;
    VehicleDamage damage;                // the slot's damage records
    CarMarks marks;                      // the slot's damage marks
    MarkPool markPool;                   // the world's mark buffers
    CarGroup group;                      // the car and its hinged parts
    std::deque<LooseWheel> looseWheels;
    WheelVisuals wheelVis, wheelPrev;    // the slot's wheel block (slot+0x554) and the previous (+0x578)
    WheelTyres tyres;                    // slot+0x1800: burst / gone (gone from the wheel hits)
    float wheelDamageSeen[6] = {};       // the last logged wheel damage

    // log counters (as main.cpp had them)
    long contactCount = 0;
    int contactLog = 0, damageLog = 0, debrisLog = 0, wheelLog = 0, panelLog = 0, panelTicks = 0, panelHitLog = 0;
};
