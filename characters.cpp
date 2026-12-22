// The mission's characters: see characters.h.
#include "characters.h"

#include <cmath>
#include <cstring>

namespace {
constexpr float kCentre = 1.0625f;  // as peds.cpp's

uint32_t U32(const std::vector<uint8_t>& d, size_t o)
{
    uint32_t v = 0;
    if (o + 4 <= d.size()) memcpy(&v, &d[o], 4);
    return v;
}
float F32(const std::vector<uint8_t>& d, size_t o)
{
    float v = 0;
    if (o + 4 <= d.size()) memcpy(&v, &d[o], 4);
    return v;
}

// 0x46ea74, the table 0x46eb24
int CategoryOf(int role)
{
    static const int kTable[13] = { 0, 1, 2, 3, 12, 4, 5, 6, 7, 8, 9, 10, 11 };
    return role >= 1 && role <= 13 ? kTable[role - 1] : 12;
}
}  // namespace

// {u32 count | 0x80000000; per personality u32 (how many may have it), u32
// groups; per group u32 behaviours; per behaviour u32 size, u32 type, float
// weight, parameters} (section 111).
bool LoadPersonalities(const std::vector<uint8_t>& d, std::vector<Personality>& out)
{
    if (d.size() < 4 || !(U32(d, 0) & 0x80000000u)) return false;
    const uint32_t n = U32(d, 0) & 0x7fffffffu;
    size_t o = 4;
    for (uint32_t k = 0; k < n; ++k) {
        if (o + 8 > d.size()) return false;
        Personality p;
        const uint32_t groups = U32(d, o + 4);
        o += 8;
        for (uint32_t g = 0; g < groups; ++g) {
            if (o + 4 > d.size()) return false;
            const uint32_t count = U32(d, o);
            o += 4;
            for (uint32_t b = 0; b < count; ++b) {
                const uint32_t size = U32(d, o), type = U32(d, o + 4);
                if (size < 8 || size > d.size() - o) return false;
                if (type == 6 && size >= 0x24) {
                    p.fight = true;
                    p.crouch = U32(d, o + 0x10) != 0;
                    p.dive = U32(d, o + 0x14) != 0 || U32(d, o + 0x20) != 0;
                    p.burst = F32(d, o + 0x18), p.pause = F32(d, o + 0x1c);
                } else if (type == 0 && size >= 0x18) {
                    p.seek = true;
                    p.stop = F32(d, o + 0xc), p.slow = F32(d, o + 0x10);
                    p.face = U32(d, o + 0x14) != 0;
                }
                o += size;
            }
        }
        out.push_back(p);
    }
    return true;
}

void ScriptCharacters::Load(const MissionScript& script, const CharacterFile* file, const std::vector<uint8_t>& defaultAcp,
                            const std::vector<uint8_t>& missionAcp, float radius)
{
    items_.clear();
    in_ = out_ = radius;  // 0x47e42a: both the same
    std::vector<Personality> personalities;
    LoadPersonalities(defaultAcp, personalities);
    const size_t base = personalities.size();  // [0x8ac314] +0xa950
    LoadPersonalities(missionAcp, personalities);
    for (size_t i = 0; i < script.actors.size(); ++i) {
        const MissionScript::Actor& a = script.actors[i];
        if (a.type != 2 || a.object < 0) continue;
        const MissionScript::Object& o = script.objects[size_t(a.object)];
        if (o.id != 2 || o.data.size() < 40) continue;
        auto num = [&a](const char* name, int none) {
            const MissionScript::Property* p = MissionScript::Find(a.props, name);
            return p ? p->Int() : none;
        };
        auto real = [&a](const char* name, float none) {
            const MissionScript::Property* p = MissionScript::Find(a.props, name);
            return p ? p->Float() : none;
        };
        const int role = num("pRole", 0);
        if (role == 1) continue;  // the player
        Item it;
        ScriptPerson& p = it.person;
        p.actor = int(i);
        p.category = CategoryOf(role);
        it.health = real("pHealth", 1.0f);
        p.health = it.health;
        p.vulnerability = real("pVulnerability", 1.0f);
        p.gun = num("pWeapon", 0) - 1;
        p.tough = (num("pFlags", 0) & 0x40000) != 0;
        // the last 20 bytes: what follows the block
        const size_t tail = o.data.size() - 20;
        const uint32_t name = U32(o.data, tail + 12);
        const uint32_t link = U32(o.data, tail + 16);
        it.linked = link != 0xc001d00du;
        if (it.linked && vehicles) it.vehicle = vehicles->AtSlot(int(link));
        for (int k = 0; k < 3; ++k) p.pos[k] = F32(o.data, tail + size_t(k) * 4);
        p.pos[1] -= kCentre;
        if (tail >= 28) p.heading = std::atan2(F32(o.data, 16), F32(o.data, 24));
        for (size_t c = 0; file && c < file->characters.size(); ++c)
            if (file->characters[c].nameCrc == name) p.character = int(c);
        const int index = num("pPersonalityIndex", -1);
        if (index != -1) {  // 0x476ea0
            const size_t at = index < 0 ? size_t(uint32_t(index) & 0x7fffffffu) : base + size_t(index);
            if (at < personalities.size()) {
                const Personality& q = personalities[at];
                p.fights = q.fight, p.seeks = q.seek;
                p.crouch = q.crouch, p.dive = q.dive;
                p.burst = q.burst, p.pause = q.pause;
                p.stop = q.stop, p.slow = q.slow, p.face = q.face;
            }
        }
        items_.push_back(it);
    }
}

ScriptCharacters::Item* ScriptCharacters::Find(int actor)
{
    for (Item& it : items_)
        if (it.person.actor == actor) return &it;
    return nullptr;
}

bool ScriptCharacters::Activate(int actor, bool on, Pedestrians& peds)
{
    Item* it = Find(actor);
    if (!it || it->person.character < 0) return false;
    if (it->linked) {  // 0x481e80: the vehicle on first; off leaves it
        if (it->vehicle < 0 || !traffic || (on && !vehicles->Activate(it->vehicle, true, *traffic))) return false;
        if (on == it->on) return true;
        it->on = on;
        it->person.health = it->health;
        vehicles->Sit(it->vehicle, on ? it->person.character : -1, it->person.vulnerability == 0, *traffic);
        return true;
    }
    if (!on) {  // 0x475d50
        if (it->made) peds.RemoveScripted(actor);
        it->on = it->made = false;
        return true;
    }
    it->in = in_, it->out = out_, it->fresh = true;
    it->on = true;  // 0x475ca0; the person comes with the trigger's update
    it->person.health = it->health;
    if (it->made) peds.SetScriptedHealth(actor, it->health);
    return true;
}

bool ScriptCharacters::GotOut(const TrafficLeaver& l, Pedestrians& peds)
{
    for (Item& it : items_) {
        if (l.script < 0 || !it.linked || !it.on || it.vehicle != l.script) continue;
        vehicles->Left(l.script);
        it.linked = false;
        for (int k = 0; k < 3; ++k) it.person.pos[k] = l.pos[k];
        it.person.heading = l.heading;
        if (l.dead) {  // a body like any other's
            it.person.health = 0;
            it.on = false;
            return false;
        }
        it.made = peds.AddScripted(it.person);
        if (log) log("Characters: actor %d is out of vehicle actor %d at (%.1f %.2f %.1f)", it.person.actor, l.script, l.pos[0], l.pos[1], l.pos[2]);
        return true;
    }
    return false;
}

void ScriptCharacters::Step(const float eye[3], Pedestrians& peds)
{
    for (Item& it : items_) {
        if (!it.on || it.linked) continue;
        float at[3];
        Place(it.person.actor, peds, at);
        const float x = at[0] - eye[0], z = at[2] - eye[2];
        const float r = it.made || it.fresh ? it.out : it.in;
        it.fresh = false;
        const bool in = x * x + z * z < r * r;
        if (in == it.made) continue;
        if (in) {
            it.made = peds.AddScripted(it.person);
            if (!it.made) it.on = false;
        } else {
            const int i = peds.FindScripted(it.person.actor);
            if (i >= 0) it.person.health = peds.people[size_t(i)].health;
            peds.RemoveScripted(it.person.actor);
            it.made = false;
            if (log) log("Characters: actor %d is left behind, health %.2f", it.person.actor, it.person.health);
        }
    }
}

bool ScriptCharacters::Health(int actor, const Pedestrians& peds, float& health) const
{
    const Item* it = Find(actor);
    if (!it) return false;
    if (it->linked && it->on && traffic) {
        const TrafficCar* c = traffic->FindScripted(it->vehicle);
        health = c && c->driver.dead ? 0.0f : it->person.health;
        return true;
    }
    const int i = it->made ? peds.FindScripted(actor) : -1;
    health = i >= 0 ? peds.people[size_t(i)].health : it->person.health;
    return true;
}

bool ScriptCharacters::Place(int actor, const Pedestrians& peds, float pos[3]) const
{
    const Item* it = Find(actor);
    if (!it) return false;
    if (it->linked && it->on && traffic) return vehicles->Place(it->vehicle, *traffic, pos);
    const int i = it->made ? peds.FindScripted(actor) : -1;
    const float* p = i >= 0 ? peds.people[size_t(i)].pos : it->person.pos;
    for (int k = 0; k < 3; ++k) pos[k] = p[k];
    return true;
}

bool ScriptCharacters::Seat(int actor, const Pedestrians& peds, int& seat, int& vehicle) const
{
    const Item* it = Find(actor);
    if (!it) return false;
    seat = vehicle = -1;
    if (it->linked) {  // made in the driver's seat (0x4d67c0)
        const TrafficCar* c = it->on && traffic ? traffic->FindScripted(it->vehicle) : nullptr;
        if (!c) return true;
        seat = c->driver.exit >= 0 ? 6 : c->driver.enter >= 0 ? 0 : 4;
        vehicle = it->vehicle;
        return true;
    }
    if (it->made && peds.FindScripted(actor) >= 0) seat = 1;
    return true;
}

bool ScriptCharacters::GunOut(int actor, const Pedestrians& peds, bool& out) const
{
    const Item* it = Find(actor);
    if (!it) return false;
    const int i = it->made ? peds.FindScripted(actor) : -1;
    out = i >= 0 && peds.people[size_t(i)].gunOut;
    return true;
}
