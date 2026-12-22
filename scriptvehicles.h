#pragma once
// The mission's vehicles (BOOT_TO_MENU.md section 138): the actors of type 3
// (class 0x5a, vtable 0x782428) and their object, class 0xcb (EMOB id 1;
// creator 0x47a720, constructor 0x47a470, 0xb0 bytes, vtable 0x78392c).
//
// Actor (Init 0x470760, maker 0x4708b0, activate 0x470a80 = the object's
// vtbl+4, deactivate 0x46e510 = its vtbl+8): pWeight, pSoftness (kept as 1 -
// it, within 0..1), pIFragility, pDemoOnlyExplosionSoftness, pTintValue (the
// colour's index, painted over the state's; -1: not); pFlags bit 0 on from the start,
// bit 21 the whole state kept while away.
// Object (0x4799e0): the block is a vehicle's state as the replay stores it
// (0x515b40: at the u16 at +4 a chunk {u8 type, u8 size, flags}, then one of
// 0x24 bytes: {head, place x y z 1, quaternion x y z w}, the body's), then
// {place, the vehicle's id}. The state's chunk 0x2005 is the paint.
// On (0x479d20): a trigger at the place, as a character's (characters.h): in
// range 0x47a110 makes the vehicle, from the state (0x47a310, mode 0) or, once
// somebody of the script sat in it (0x479b20, mode 1), upright at its last
// place; out of range 0x47a210 takes it away. Off: 0x479d50.
//
// A character whose object is linked to a vehicle's shares its trigger
// (0x475ca0 -> 0x481e80, which turns the vehicle on first) and is made in its
// seat (0x4766c0 -> 0x4ca7d0); turned off, he goes and the vehicle stays.
#include <cstdint>
#include <vector>

#include "mpc.h"
#include "traffic.h"

class ScriptVehicles
{
public:
    void (*log)(const char* fmt, ...) = nullptr;

    void Load(const MissionScript& script, float radius);
    // The ids wanted, for Traffic::extraModels.
    std::vector<int> Ids() const;
    bool Activate(int actor, bool on, Traffic& traffic);  // false: not one of these
    // Those with pFlags bit 0 (0x4708b0's end).
    void ActivateFirst(Traffic& traffic);
    // The triggers, one 1/120 s update.
    void Step(const float eye[3], Traffic& traffic);
    // The vehicle actor whose object has this slot; -1: none.
    int AtSlot(int object) const;
    // Somebody of the script sits in it (character >= 0) or no longer (-1).
    void Sit(int actor, int character, bool safe, Traffic& traffic);
    void Left(int actor);  // he is out of it; the car itself is as it was (section 139)
    bool Place(int actor, const Traffic& traffic, float pos[3]) const;
    size_t Count() const { return items_.size(); }
    // Section 141 (0x47e770): the radii for those turned on from now on; a
    // trigger takes them when it is made (0x46bff0).
    void SetRange(float in, float out) { in_ = in, out_ = out; }

private:
    struct Item
    {
        ScriptedCar car, file;  // now, and as the mission has it
        int object = -1;
        bool first = false, keeps = false;
        bool on = false, made = false;
        float in = 120, out = 120;  // as a character's (characters.h)
        bool fresh = false;
        int seated = -1;
        bool safe = false;
    };
    Item* Find(int actor);
    const Item* Find(int actor) const { return const_cast<ScriptVehicles*>(this)->Find(actor); }
    std::vector<Item> items_;
    float in_ = 120, out_ = 120;
};
