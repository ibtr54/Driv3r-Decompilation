// A car's doors: see doors.h.
#include "doors.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr float kQuarter = 0.785398163f;  // 45 degrees
}

CarDoor CarDoor::Find(const VehicleData& v, int id)
{
    CarDoor d;
    for (size_t i = 0; i < v.parts.size(); ++i) {
        const VehicleData::Part& p = v.parts[i];
        if (p.type != 1 || p.id != id) continue;
        if (p.hardpoint >= 0 && size_t(p.hardpoint) < v.hardpoints.size()) d.part = int(i);
        break;
    }
    return d;
}

float CarDoor::Open(const VehicleData& v, const std::vector<DamageRecord>& records) const
{
    if (part < 0) return 1;
    const int record = v.parts[size_t(part)].record;
    if (record >= 0 && size_t(record) < records.size()) {
        const DamageRecord& r = records[size_t(record)];
        if (r.state >= 3) return 1;
        if (r.state == 2 && r.body) return (r.jointQ + kQuarter) / (2.0f * kQuarter);
    }
    return now;
}

void CarDoor::Clip(int action)
{
    static const struct { int action; float seconds, from, to; } kMoves[] = {
        { 0x3a, 0.3f, 0, 0.8f },  { 0x3d, 0.38f, 0.8f, 0 },  // 0x4cfa70
        { 0x3f, 0.3f, 0, 0.8f },  { 0x41, 0.4f, 0.8f, 0 },   // the other side's
        { 0x43, 0.21f, 0, 0.9f }, { 0x55, 0.21f, 0, 0.9f }, { 0x59, 0.21f, 0, 0.9f },  // 0x4d1370
        { 0x45, 0.3f, 0.9f, 0 },  { 0x57, 0.3f, 0.9f, 0 },  { kBaleEnd, 0.3f, 0.9f, 0 },
    };
    for (const auto& m : kMoves)
        if (part >= 0 && m.action == action) length = m.seconds, from = now = m.from, to = m.to, t = 0;
}

void CarDoor::OpenAndShut()
{
    Clip(0x3a);
    if (part >= 0) shutIn = 1.0f;
}

void CarDoor::Tick()
{
    if (shutIn > 0 && (shutIn -= 1.0f / 120.0f) <= 0) from = now, to = 0, t = 0, length = 0.8f;
    if (length <= 0) return;
    t = std::min(length, t + 1.0f / 120.0f);
    now = from + (to - from) * t / length;
    if (t >= length) length = 0;
}

bool CarDoor::Local(const VehicleData& v, int vehiclePart, float out[16]) const
{
    if (part < 0 || vehiclePart < part || vehiclePart >= part + std::max(1, v.parts[size_t(part)].span)) return false;
    const VehicleData::Hardpoint& h = v.hardpoints[size_t(v.parts[size_t(part)].hardpoint)];
    const float n = std::sqrt(h.axis[0] * h.axis[0] + h.axis[1] * h.axis[1] + h.axis[2] * h.axis[2]), half = now * kQuarter;
    const float s = n > 0 ? std::sin(half) / n : 0.0f, w = std::cos(half);
    const float x = h.axis[0] * s, y = h.axis[1] * s, z = h.axis[2] * s;
    const float m[16] = { 1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y), 0,
                          2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x), 0,
                          2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y), 0, 0, 0, 0, 1 };
    memcpy(out, m, sizeof(m));
    for (int k = 0; k < 3; ++k) out[12 + k] = h.pos[k] - (h.pos[0] * m[k] + h.pos[1] * m[4 + k] + h.pos[2] * m[8 + k]);
    return true;
}
