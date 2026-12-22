// The mission's vehicles: see scriptvehicles.h.
#include "scriptvehicles.h"

#include <cmath>
#include <cstring>

#include "vehicle.h"

void ScriptVehicles::Load(const MissionScript& script, float radius)
{
    items_.clear();
    in_ = out_ = radius;  // 0x47e42a: both the same
    for (size_t i = 0; i < script.actors.size(); ++i) {
        const MissionScript::Actor& a = script.actors[i];
        if (a.type != 3 || a.object < 0) continue;
        const std::vector<uint8_t>& d = script.objects[size_t(a.object)].data;
        if (script.objects[size_t(a.object)].id != 1 || d.size() < 32) continue;
        Item it;
        it.object = a.object;
        it.car.actor = int(i);
        const size_t tail = d.size() - 16;
        memcpy(it.car.pos, &d[tail], 12);
        uint32_t id;
        memcpy(&id, &d[tail + 12], 4);
        it.car.vehicle = int(id);
        // the state: the chunk after the first one
        uint16_t head;
        memcpy(&head, &d[4], 2);
        size_t o = head;
        if (o + 2 <= tail) o += d[o + 1];
        if (o + 0x24 <= tail && d[o] == 1 && d[o + 1] == 0x24) {
            memcpy(it.car.pos, &d[o + 4], 12);
            memcpy(it.car.q, &d[o + 20], 16);
            it.car.posed = true;
            o += 0x24;
        }
        // the paint (written at 0x5027fa, read at 0x4fb586): bits 18..21 the
        // colour's index, or with bit 22 the RGB after the head
        uint32_t paint = 0;
        if (o + 0x20 <= tail) memcpy(&paint, &d[o], 4);
        if ((paint & 0xffff) == 0x2005) {
            it.car.colour = (paint & 0x400000) ? -1 : int(paint >> 18) & 7;
            memcpy(it.car.rgb, &d[o + 4], 12);
        }
        const MissionScript::Property* f = MissionScript::Find(a.props, "pFlags");
        const MissionScript::Property* tint = MissionScript::Find(a.props, "pTintValue");
        const int flags = f ? f->Int() : 1;
        it.first = (flags & 1) != 0;
        it.keeps = (flags & 0x200000) != 0;
        // painted over the state's each time it is made (0x4794c0 -> 0x479ba0);
        // -1: not. Bit 17 only makes every negative value -1 (0x470867)
        if (tint && tint->Int() != -1 && !((flags & 0x20000) && tint->Int() < 0)) it.car.colour = tint->Int() & 7;
        it.file = it.car;
        items_.push_back(it);
    }
}

std::vector<int> ScriptVehicles::Ids() const
{
    std::vector<int> ids;
    for (const Item& it : items_) ids.push_back(it.car.vehicle);
    return ids;
}

ScriptVehicles::Item* ScriptVehicles::Find(int actor)
{
    for (Item& it : items_)
        if (it.car.actor == actor) return &it;
    return nullptr;
}

int ScriptVehicles::AtSlot(int object) const
{
    for (const Item& it : items_)
        if (it.object == object) return it.car.actor;
    return -1;
}

bool ScriptVehicles::Activate(int actor, bool on, Traffic& traffic)
{
    Item* it = Find(actor);
    if (!it || !traffic.HasModel(it->car.vehicle)) return false;
    if (!on) {
        if (it->made) traffic.RemoveScripted(actor);
        it->on = it->made = false;
        return true;
    }
    if (it->on) return true;
    it->in = in_, it->out = out_, it->fresh = true;
    it->on = true;  // 0x479d20: from the file's state again (+0x6c = 0)
    it->car = it->file;
    return true;
}

void ScriptVehicles::ActivateFirst(Traffic& traffic)
{
    for (const Item& it : items_) {
        const bool can = traffic.HasModel(it.car.vehicle);
        if (log)
            log("Script vehicles: actor %d, vehicle %d at (%.1f %.2f %.1f)%s%s", it.car.actor, it.car.vehicle, it.car.pos[0],
                it.car.pos[1], it.car.pos[2], it.first ? ", on from the start" : "", can ? "" : ", no model for it (not ported)");
        if (it.first) Activate(it.car.actor, true, traffic);
    }
}

void ScriptVehicles::Step(const float eye[3], Traffic& traffic)
{
    for (Item& it : items_) {
        if (!it.on) continue;
        float at[3];
        Place(it.car.actor, traffic, at);
        const float x = at[0] - eye[0], z = at[2] - eye[2];
        const float r = it.made || it.fresh ? it.out : it.in;
        it.fresh = false;
        const bool in = x * x + z * z < r * r;
        if (in == it.made) continue;
        if (in) {
            TrafficCar* c = traffic.AddScripted(it.car);
            it.made = c != nullptr;
            if (!it.made) {
                it.on = false;
                continue;
            }
            if (it.seated >= 0) Sit(it.car.actor, it.seated, it.safe, traffic);
        } else {
            if (const TrafficCar* c = traffic.FindScripted(it.car.actor)) {
                const RigidBody& b = c->world.body;
                // 0x47a210: bit 21 keeps the state; mode 1 the place and the
                // heading; else the file's state again
                if (it.keeps || !it.car.posed) {
                    for (int k = 0; k < 3; ++k) it.car.pos[k] = b.pos[k];
                    for (int k = 0; k < 4; ++k) it.car.q[k] = b.q[k];
                    it.car.heading = std::atan2(b.matrix[2][0], b.matrix[2][2]);
                }
            }
            traffic.RemoveScripted(it.car.actor);
            it.made = false;
            if (log) log("Script vehicles: actor %d is left behind", it.car.actor);
        }
    }
}

void ScriptVehicles::Sit(int actor, int character, bool safe, Traffic& traffic)
{
    Item* it = Find(actor);
    if (!it) return;
    it->seated = character, it->safe = safe;
    TrafficCar* c = it->made ? traffic.FindScripted(actor) : nullptr;
    if (!c) return;
    c->driver = Driver();
    c->driver.character = character;
    c->driver.safe = safe;
    if (character >= 0 && !it->keeps) it->car.posed = false;  // 0x479b20: mode 1
}

void ScriptVehicles::Left(int actor)
{
    if (Item* it = Find(actor)) it->seated = -1, it->safe = false;
}

bool ScriptVehicles::Place(int actor, const Traffic& traffic, float pos[3]) const
{
    const Item* it = Find(actor);
    if (!it) return false;
    const TrafficCar* c = it->made ? traffic.FindScripted(actor) : nullptr;
    for (int k = 0; k < 3; ++k) pos[k] = c ? c->world.body.pos[k] : it->car.pos[k];
    return true;
}
