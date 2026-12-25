// The mission's pickups: see pickups.h.
#include "pickups.h"

#include <algorithm>
#include <cmath>
#include <cstring>

void Pickups::Load(const MissionScript& script)
{
    items_.clear();
    for (size_t i = 0; i < script.actors.size(); ++i) {
        const MissionScript::Actor& a = script.actors[i];
        if (a.type != 0x67 || a.object < 0) continue;
        const MissionScript::Object& o = script.objects[size_t(a.object)];
        if (o.id != 10 || o.data.size() < 20) continue;
        Item it;
        it.actor = int(i);
        float f[5];
        memcpy(&it.kind, &o.data[0], 4);
        memcpy(f, o.data.data(), 20);
        it.yaw = f[1];
        it.pos[0] = f[2], it.pos[1] = f[3], it.pos[2] = f[4];
        if (const MissionScript::Property* c = MissionScript::Find(a.props, "pClips")) it.pClips = c->Int();
        items_.push_back(it);
    }
}

bool Pickups::Activate(int actor, bool on)
{
    for (Item& it : items_) {
        if (it.actor != actor) continue;
        if (on) {
            it.clips = it.pClips;  // 0x46f710: the +8 interface's vtbl+0x10 first
            if (!it.on) it.on = true, it.taken = false, it.wait = 0;  // 0x477520
        } else if (it.on) {
            it.on = false, it.taken = false;  // 0x477560
        }
        return true;
    }
    return false;
}

std::vector<Pickups::Event> Pickups::Tick(const Player& p)
{
    std::vector<Event> taken;
    for (Item& it : items_) {
        if (!it.on) continue;  // off the update list
        if (it.wait > 0) {
            --it.wait;
            continue;
        }
        if (it.taken) {  // 0x4775a0: 120
            it.wait = 120 - 1;
            continue;
        }
        const float dx = p.pos[0] - it.pos[0], dy = p.pos[1] - it.pos[1], dz = p.pos[2] - it.pos[2];
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d >= 1.5f) {
            const int n = int(std::nearbyint(1.5f + d));  // fistp (round to nearest)
            it.wait = std::min(n, 120) - 1;
            continue;
        }
        if (p.inVehicle) {  // 0x477655 -> 0x477683: past the taking, not past the sound
            if (unsigned(it.kind) < 10) taken.push_back({ it.actor, it.kind, false });
            continue;
        }
        if (it.kind >= 0 && it.kind <= 8) {
            if (p.give) p.give(p.user, it.kind, it.clips);
        } else if (it.kind == 20) {
            if (!p.health || *p.health == 1.0f || *p.health == 0.0f) continue;
            *p.health = std::max(0.0f, std::min(1.0f, *p.health + 0.25f));
        }
        it.taken = true;
        taken.push_back({ it.actor, it.kind, true });
    }
    return taken;
}

std::vector<Pickups::Shown> Pickups::Drawn() const
{
    std::vector<Shown> out;
    for (const Item& it : items_) {
        if (!it.on || it.taken) continue;
        Shown s;
        s.model = it.kind;
        // 0x401070 is the cosine, 0x401160 the sine: a turn about the model's
        // level z axis. The guns have about a quarter turn and lie on their
        // side; the health boxes have 0 and lie flat too.
        const float c = std::cos(it.yaw), sn = std::sin(it.yaw);
        const float m[16] = { c, sn, 0, 0, -sn, c, 0, 0, 0, 0, 1, 0, it.pos[0], it.pos[1], it.pos[2], 1 };
        memcpy(s.world, m, sizeof(m));
        out.push_back(s);
    }
    return out;
}
