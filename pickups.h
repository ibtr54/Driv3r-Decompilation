#pragma once
// The mission's pickups (BOOT_TO_MENU.md section 136): the actors of type
// 0x67 (class 0x62, vtable 0x7822f0) and their object, class 0xcf (EMOB id
// 10; creator 0x477bd0, vtable 0x78332c).
//
// Object (0x4774e0 reads 20 bytes, 0x477b70 keeps them): +0x1c kind (0..8 a
// gun of that number, 20 health), +0x20 yaw, +0x24 place (x, y, z, 1),
// +0x34 clips (1; the actor's pClips, set by its activation through the +8
// interface's vtbl+0x10 0x477aa0). +0x18 on, +0x19 taken.
// Activation (actor vtbl+0x10 0x46f710 -> object vtbl+8 0x477520): when off:
// on, not taken, joined to the update list [0x8ac2e4]. Deactivation (vtbl+0x14
// -> vtbl+0xc 0x477560): when on: off the list, off, not taken.
// Update (the +4 interface's vtbl+4 0x4775a0; returns the ticks to the next
// one): off or taken: 120. The player ([0x8ac3c8]: player 0) at distance d
// (4 components, w 1 - 1): d >= 1.5: round(1.5 + d), at most 120. Nearer:
// he is in the vehicle (section 145): 1, not taken, but a kind below 10
// sounds all the same; kind 0..8: the character's vtbl+0x208 (0x4bcbd0) gives the gun
// with the clips; kind 20: health 1 or 0: 1 (not taken), else health =
// clamp(health + 0.25, 0, 1) (0x45a9d0); then taken (any other kind too).
// A gun given (0x4cdcc0): owned: its rounds + clips x its clip (0x4d58b0;
// nothing when its ammunition is endless); new: a full clip loaded
// (0x4d5830; gun 0 endless, 999 rounds) and clips x clip spare.
// Draw (0x477810): on and not taken: model (kind | 0xe400) = the guns'
// package (uid 0x39, Guns\Guns.Cpr) model "kind", World rows {cos, sin, 0},
// {-sin, cos, 0}, {0, 0, 1}, place (0x401070 cos, 0x401160 sin of the yaw),
// draw flags 0x10 (| 0x40 when [0x8ac3ac] vtbl+0x60 is 2; not read).
// The player ([0x8ac3c8] +0x10, class 0x482190, vtable 0x783ca8) forwards to
// his actor: vtbl+0x50 the brain, whose state (+0x48) answers "in the
// vehicle" at vtbl+0xc: seated, and getting out until the clips begin; not
// while getting in. vtbl+4 the place (0x475f20 -> 0x4d8440): his own until he
// is seated, the vehicle's from then until he is out.
// The sounds: a gun (kind < 10) 0x4ab8c0, health 0x4a81d0 (carsound.h).
// Not ported: the found-guns table (0x8ac58c +0x1c1), gun 0's endless
// ammunition.
#include "mpc.h"

#include <vector>

class Pickups
{
public:
    // Every type 0x67 actor of the script with its object (EMOB id 10).
    void Load(const MissionScript& script);
    // 0x46f710 / 0x46fce0 for one actor; false: not a pickup.
    bool Activate(int actor, bool on);

    struct Player
    {
        float pos[3];
        bool inVehicle;
        float* health;
        // gun number, clips
        void (*give)(void* user, int gun, int clips);
        void* user;
    };
    // taken false: only the sound (a gun he reaches from the driver's seat)
    struct Event { int actor, kind; bool taken; };
    // One 1/120 s update; the pickups taken or heard.
    std::vector<Event> Tick(const Player& p);

    struct Shown { int model; float world[16]; };
    std::vector<Shown> Drawn() const;
    size_t Count() const { return items_.size(); }

private:
    struct Item
    {
        int actor = -1, kind = 0, clips = 1, pClips = 1;
        float yaw = 0, pos[3] = {};
        bool on = false, taken = false;
        int wait = 0;  // ticks to the next update
    };
    std::vector<Item> items_;
};
