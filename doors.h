// A car's doors as people open and shut them (BOOT_TO_MENU.md sections 112
// and 113): an entry {part id, delay, duration, from, to} of the slot's list
// +0x24b0 (0x49d490, 0x4f76f0, 0x4f7770). 1 is open by 90 degrees about the
// part's hardpoint axis (0x5095a0).
#pragma once

#include <vector>

#include "damage.h"
#include "vehicle.h"

struct CarDoor
{
    static constexpr int kLeft = 0x1f, kRight = 0x20;  // part ids (type 1)

    int part = -1;  // VehicleData::parts; -1: none
    float now = 0, from = 0, to = 0, t = 0, length = 0;
    float shutIn = 0;  // > 0: it shuts by itself after this (section 139)

    // The door with this id; part -1: the car has none, or without a hinge.
    static CarDoor Find(const VehicleData& v, int id);
    // car vtbl+0x90 (0x50a2d0): 1 torn off, or none; hinged by damage: the
    // joint's angle; else as it was left.
    float Open(const VehicleData& v, const std::vector<DamageRecord>& records) const;
    // What somebody does at it. The clips (eAct_ ids): 0x3a and 0x43 .. open,
    // 0x3d and 0x45 .. shut; kBaleEnd: after jumping out (0x4d1fa7).
    static constexpr int kBaleEnd = -1;
    void Clip(int action);
    // 0x4cfa70, 0x41 with a dead driver: open in 0.3 s; after 1.0 s shut in 0.8 s.
    void OpenAndShut();
    void Tick();  // 1/120 s; it stays as it is at the end
    // The turned place of a draw part in the car's space; false: not a part
    // of the door (what hangs on it counts).
    bool Local(const VehicleData& v, int vehiclePart, float out[16]) const;
};
