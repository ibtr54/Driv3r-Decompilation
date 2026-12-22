#pragma once
// The mission's characters (BOOT_TO_MENU.md section 137): the actors of type
// 2 (class 0x5b, vtable 0x782290) and their object, class 0xca (EMOB id 2;
// creator 0x477140, constructor 0x475560, vtable 0x783038).
//
// Actor (Init 0x46e8f0): +0xc the category from pRole (table 0x46eb24: 1 the
// player 0, 2 the police 1, 3 2, 4 3, 5 civilians 12, 6 4, 7 5, 8 6, 9 7,
// 10 8, 11 9, 12 10, 13 11), +0x10 pHealth, +0x14 pVulnerability, +0x18
// pFelony, +0x1c pWeapon (the gun + 1; 0 none), +0x20 pPersonalityIndex;
// pFlags bit 0 -> +0x4d on from the start, bit 18 -> +0x4e (and every
// player) takes a tenth of the damage (character +0x183c, 0x4c1dde), bit 21
// -> +0x50 (character +0x1574, not read).
// Object (0x4762d0): the block (id 2's class 0xde) {u32 head, place, facing}
// and {place, u32 crc32 of the character's name, u32 link: 0xc001d00d none,
// else the slot of the object he sits in}. The place is the character's
// centre, 1.0625 m above the feet.
// Activation (0x46eee0): object vtbl+4 0x475ca0 joins a trigger at the place
// (0x481e20 -> 0x46b810), then pFlags' bits, the health, the vulnerability,
// the felony and the gun (0x477070 -> vtbl+0x208(gun, 0, 1)). Deactivation
// (0x4cd380 -> 0x475d50): out of the trigger, the person gone.
// The trigger (0x4da780 -> 0x4da050, flat distance): within the mission's
// placing radius (EMMS +0x20, 120 m, kept at [0x8ac3c8] +0x30 and +0x34 for
// both ways by 0x47e42a) 0x4768a0 makes the person (0x4766c0) at the block's
// place and gives him his personality (0x476ea0 -> 0x419de0: the mission's
// .acp behind the DEFAULT.ACP's; a negative index names one from the first)
// and the kept health; beyond it 0x476950 keeps the health and removes him.
//
// One linked to a vehicle's object sits in it: see scriptvehicles.h.
//
// Not ported: the player's own actor, the felony, bit 21, the
// extra records of the replay's list [0x8ac3e0] (0x46eefc, only with +0x40).
#include <cstdint>
#include <string>
#include <vector>

#include "mpc.h"
#include "peds.h"
#include "scriptvehicles.h"

// The behaviours of a Missions\Personalities\*.acp personality that a
// mission's character uses (0x45cd30): type 6 (0x41bba0) and type 0
// (0x41c7d0).
struct Personality
{
    bool fight = false, seek = false;
    bool crouch = false, dive = false;    // +0x10 -> +0x3c; +0x14, +0x20 -> +0x3d, +0x3e
    float burst = 0, pause = 0;           // +0x18, +0x1c
    float stop = 0, slow = 1;             // type 0's +0xc, +0x10
    bool face = false;                    // +0x14
};
bool LoadPersonalities(const std::vector<uint8_t>& acp, std::vector<Personality>& out);

class ScriptCharacters
{
public:
    void (*log)(const char* fmt, ...) = nullptr;
    // For those who sit in a mission's vehicle.
    ScriptVehicles* vehicles = nullptr;
    Traffic* traffic = nullptr;

    // Every type 2 actor but the player. file: the level's characters
    // (nullptr: none can be made); radius: EMMS +0x20.
    void Load(const MissionScript& script, const CharacterFile* file, const std::vector<uint8_t>& defaultAcp,
              const std::vector<uint8_t>& missionAcp, float radius);
    // 0x46eee0 / 0x4cd380; false: not a character this can show.
    bool Activate(int actor, bool on, Pedestrians& peds);
    // One of the script's drivers was put out of his vehicle by the player
    // (section 139): from now on he is on foot there. False: not one of these.
    bool GotOut(const TrafficLeaver& l, Pedestrians& peds);
    // The triggers, one 1/120 s update.
    void Step(const float eye[3], Pedestrians& peds);
    // The health (interface 2, 0x476ce0) and the place (interface 6) of one;
    // false: not one of these.
    bool Health(int actor, const Pedestrians& peds, float& health) const;
    bool Place(int actor, const Pedestrians& peds, float pos[3]) const;
    // Section 142: his seat (ScriptEngine::WatchSeat) and the vehicle's
    // actor; a gun in his hand (interface 1 +0x14, the person's +0x1634).
    bool Seat(int actor, const Pedestrians& peds, int& seat, int& vehicle) const;
    bool GunOut(int actor, const Pedestrians& peds, bool& out) const;
    size_t Count() const { return items_.size(); }
    // Section 141 (0x47e770): the radii for those turned on from now on; a
    // trigger takes them when it is made (0x46bff0).
    void SetRange(float in, float out) { in_ = in, out_ = out; }

private:
    struct Item
    {
        ScriptPerson person;
        float health = 1;       // the actor's
        bool linked = false;
        int vehicle = -1;       // linked: the vehicle's actor
        bool on = false, made = false;
        // Its trigger's (0x4da5b0): in range within in, gone beyond out; the
        // first look (fresh, 0x46b936) takes out
        float in = 120, out = 120;
        bool fresh = false;
    };
    Item* Find(int actor);
    const Item* Find(int actor) const { return const_cast<ScriptCharacters*>(this)->Find(actor); }
    std::vector<Item> items_;
    float in_ = 120, out_ = 120;
};
