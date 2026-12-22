// The civilians on foot: see peds.h.
//
// Stand-ins: the rays meet the world and the cars' boxes (which of the
// game's bodies they meet is inferred from the mask 0x17f only) and are
// answered at once, not one person per tick; the posts' sizes from their
// collision shapes; the nearest point of a path by samples; the body as
// short rays, as the player's; being thrown by a car; the clips' fades; the
// character's own radius for the 68 m limit (1 m).
#include "peds.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr float kTick = 1.0f / 120.0f;
constexpr size_t kMost = 8;            // 0x7a1a5c
constexpr int kWait = 60;              // 0x4caaed
constexpr float kOut = 68.0f;          // 0x4a73b7, with 60 in: 0x410d10 makes
constexpr float kIn = kOut - 9.6f;     // that at most 9.6 less
constexpr float kRoom = 10.0f;         // 0x4cab94: nobody nearer to a new one
constexpr float kCentre = 1.0625f;     // the character's place above the feet
constexpr float kDiagonal = 0.707f;    // 0x78ee58
constexpr float kRunFrom = 2.2f, kWalkFrom = 0.01f;  // 0x78ed68, 0x78e8dc
constexpr int kAlarmTicks = 360;
constexpr int kDeadTicks = 0x780;
constexpr float kFade = 0.15f, kRadius = 0.35f;      // stand-ins, as onfoot.cpp

enum { kActIdleP = 2, kActWalkP = 4, kActRunP = 6, kActFall = 0x34, kActFallUp = 0x35, kActCar = 0x36,
       kActDie = 0x8e, kActDieLeft = 0x8f, kActDieRight = 0x90, kActDieBack = 0x91 };

float Length2(float x, float z) { return x * x + z * z; }

bool Unit(float v[2])
{
    const float l = std::sqrt(Length2(v[0], v[1]));
    if (!(l > 0)) return false;
    v[0] /= l, v[1] /= l;
    return true;
}

// 0x4d4ab0
void Truncate(float v[2], float most)
{
    const float l2 = Length2(v[0], v[1]);
    if (l2 <= most * most) return;
    const float k = most / std::sqrt(l2);
    v[0] *= k, v[1] *= k;
}

// The distance along a level ray to an upright side of a box; < 0: none.
float RayBox(const float from[3], const float dir[2], float reach, const FootObstacle& o, float normal[2])
{
    const float* m = o.matrix;
    const float p[3] = { from[0] - m[12], from[1] - m[13], from[2] - m[14] };
    float t0 = 0, t1 = reach;
    int axis = -1;
    float side = 1;
    for (int k = 0; k < 3; ++k) {
        const float s = p[0] * m[4 * k] + p[1] * m[4 * k + 1] + p[2] * m[4 * k + 2];
        const float d = dir[0] * m[4 * k] + dir[1] * m[4 * k + 2];
        if (std::fabs(d) < 1e-6f) {
            if (std::fabs(s) > o.half[k]) return -1;
            continue;
        }
        float a = (-o.half[k] - s) / d, b = (o.half[k] - s) / d;
        if (a > b) std::swap(a, b);
        if (a > t0) t0 = a, axis = k, side = d > 0 ? -1.0f : 1.0f;
        t1 = std::min(t1, b);
    }
    if (axis < 0 || t0 > t1) return -1;
    normal[0] = m[4 * axis] * side, normal[1] = m[4 * axis + 2] * side;
    return Unit(normal) ? t0 : -1;
}

void Mul(const float a[16], const float b[16], float out[16])
{
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            out[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
}

// 0x418fa6..0x419280: the behaviour's clock after an answer.
void Answer(Pedestrian::Clock& c, int code)
{
    if (code == 0) {
        c.interval = std::min(c.interval + 1.0f, c.most);
    } else {
        c.interval = std::max(c.interval - c.step, c.least);
    }
    if (code != 2) c.timer = 0;
}

}  // namespace

bool Pedestrians::Init(const RoadNetwork& roads, const CharacterFile& file, const AnimBank& bank, const AnimLookup& lookup,
                       const Drivers& who, uint32_t seed)
{
    Clear();
    roads_ = &roads, file_ = &file, bank_ = &bank, lookup_ = &lookup, who_ = &who;
    random_.Seed(seed);
    made = removed = tick_ = logged_ = alarm_ = 0;
    hostile_ = 0, busted = false;  // 0x419a0a clears 0x7e989c
    shots.clear();
    wait_ = kWait;  // the first one at once, anywhere in the circle
    later_ = haveEye_ = false;
    eyeSpeed_ = 0;
    bounds_.clear();
    size_t paths = 0;
    for (size_t r = 0; r < roads.entries.size(); ++r) {
        Bound b = { { 0, 0 }, -1 };
        const std::vector<int>& w = roads.entries[r].walk;
        paths += w.size();
        if (!w.empty()) {
            const RoadPoint m = roads.RefPoint(w[0], 0.5f);
            b.centre[0] = m.pos[0], b.centre[1] = m.pos[2];
            b.radius = roads.roads[r].length * 0.5f + 30.0f;
        }
        bounds_.push_back(b);
    }
    posts_.clear();
    const CityPlacement* city = props ? props->City() : nullptr;
    for (size_t i = 0; city && i < city->instances.size(); ++i)
        if (props->TypeOfInstance(int(i))) {
            const float* w = city->instances[i].world;
            posts_.push_back({ { w[12], w[14] }, w[13], -1, int(i) });
        }
    active_ = paths > 0 && who.Ready() && !file.characters.empty();
    if (log) log("People: %zu footpaths, %zu posts and other small props", paths, posts_.size());
    return active_;
}

// ------------------------------------------------------------- placing --

// 0x4443a0 (the first) / 0x40ed00 + 0x443ff0: where the roads are inside
// the circle, or cross it.
void Pedestrians::Spots(const float eye[3], bool anywhere, std::vector<Spot>& out) const
{
    for (size_t r = 0; r < bounds_.size() && out.size() < 128; ++r) {
        if (bounds_[r].radius < 0) continue;
        const float reach = kIn + bounds_[r].radius;
        if (Length2(bounds_[r].centre[0] - eye[0], bounds_[r].centre[1] - eye[2]) > reach * reach) continue;
        // the road's own line
        const RoadNetwork::Entry& e = roads_->entries[r];
        const int ref = !e.forward.empty() ? e.forward[0] : !e.back.empty() ? e.back[0] : e.walk[0];
        const int n = std::max(2, int(roads_->roads[r].length / 4.0f));
        bool before = false;
        for (int i = 0; i <= n; ++i) {
            const float t = float(i) / float(n);
            const RoadPoint p = roads_->RefPoint(ref, t);
            float d[2] = { p.pos[0] - eye[0], p.pos[2] - eye[2] };
            const bool in = Length2(d[0], d[1]) < kIn * kIn;
            Unit(d);
            if (anywhere ? in : i > 0 && in != before) out.push_back({ int(r), t, { d[0], d[1] } });
            before = in;
        }
    }
}

void Pedestrians::Place(const float eye[3], const std::vector<PedVehicle>& cars, const PedPlayer& player)
{
    // 0x4caa80: until it is time, or while there are enough, the next one
    // comes at the circle
    const auto own = std::count_if(people.begin(), people.end(), [](const Pedestrian& p) { return !p.driver; });
    if (++wait_ <= kWait || size_t(own) >= kMost) {
        later_ = true;
        return;
    }
    wait_ = 0;
    const int character = who_->Pick(false, false, random_.Next());
    if (character < 0) return;
    std::vector<Spot> spots;
    Spots(eye, !later_, spots);
    float sum = 0;
    std::vector<float> w;
    for (const Spot& s : spots) {
        const bool ahead = !later_ || eyeSpeed_ <= 1.0f || s.dir[0] * motion_[0] + s.dir[1] * motion_[1] > 0.707106769f;
        w.push_back(ahead ? float(roads_->entries[size_t(s.road)].walk.size()) : 0.0f);
        sum += w.back();
    }
    if (!(sum > 0)) return;
    float x = random_.Float() * sum;
    size_t k = 0;
    while (k + 1 < w.size() && (x -= w[k]) >= 0) ++k;
    const std::vector<int>& walk = roads_->entries[size_t(spots[k].road)].walk;
    if (walk.empty()) return;
    const int ref = walk[size_t(random_.Below(int(walk.size())))];
    const RoadPoint at = roads_->RefPoint(ref, spots[k].t), on = roads_->RefPoint(ref, spots[k].t + 0.1f);
    auto taken = [&](const float p[3]) {
        const float d[3] = { p[0] - at.pos[0], p[1] - at.pos[1], p[2] - at.pos[2] };
        return d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < kRoom * kRoom;
    };
    for (const Pedestrian& p : people)
        if (taken(p.pos)) return;
    for (const PedVehicle& c : cars)
        if (c.driven && taken(c.pos)) return;
    if (taken(player.pos)) return;
    float dir[2] = { on.pos[0] - at.pos[0], on.pos[2] - at.pos[2] };
    if (!Unit(dir)) return;
    if (random_.Next() & 1) dir[0] = -dir[0], dir[1] = -dir[1];
    Pedestrian p;
    p.character = character;
    p.ref = ref;
    for (int j = 0; j < 3; ++j) p.pos[j] = p.before[j] = at.pos[j];
    p.heading = p.before[3] = std::atan2(dir[0], dir[1]);
    float height;
    if (Ground(p, height)) p.pos[1] = p.before[1] = height;
    Play(p, kActIdleP, "Idle");
    p.fade = 1;
    people.push_back(p);
    ++made;
    if (log && made <= 40)
        log("People: %d: character %d on path %d at (%.1f %.2f %.1f), %.0f m away", made, character, ref, p.pos[0], p.pos[1],
            p.pos[2], std::sqrt(Length2(p.pos[0] - eye[0], p.pos[2] - eye[2])));
}

void Pedestrians::Lie(Pedestrian& p, const AnimClip* clip)
{
    Pedestrian::Play n;
    if (!clip || !n.clip.Bind(clip, file_->skeletons[SkeletonOf(p)])) return;
    n.t = clip->duration;
    n.action = kActDie;
    p.body = n;
    p.from = Pedestrian::Play();
    p.fade = 1;
}

void Pedestrians::Add(int character, const float feet[3], float heading, bool dead, const AnimClip* lying)
{
    if (!active_ || character < 0 || size_t(character) >= file_->characters.size()) return;
    Pedestrian p;
    p.character = character;
    p.driver = true;
    for (int k = 0; k < 3; ++k) p.pos[k] = p.before[k] = feet[k];
    p.heading = p.before[3] = heading;
    p.maxSpeed = p.ownSpeed = 5.0f;
    p.maxAccel = p.ownAccel = 1.0f;
    // 0x41a2b0 looks round for the seated drivers as well, so one who gets
    // out knows of a gun from the first tick.
    p.alert = p.look = true;
    float least = 0;
    if (!NearestPath(p, least)) return;
    Play(p, kActIdleP, "Idle");
    p.fade = 1;
    if (dead) Die(p, kActDie), Lie(p, lying);
    people.push_back(p);
    if (log)
        log("People: a driver (character %d) stands at (%.1f %.2f %.1f)%s, path %d is %.1f m away", character, p.pos[0], p.pos[1],
            p.pos[2], dead ? ", dead" : "", p.ref, std::sqrt(least));
}

// 0x4121a0 with kind 1: the nearest footpath; the end it is taken from by
// chance (0x41f1e0). distance: squared.
bool Pedestrians::NearestPath(Pedestrian& p, float& least)
{
    const float here[2] = { p.pos[0], p.pos[2] };
    p.ref = -1;
    least = 0;
    for (size_t r = 0; r < bounds_.size(); ++r) {
        if (bounds_[r].radius < 0) continue;
        const float off = std::sqrt(Length2(bounds_[r].centre[0] - here[0], bounds_[r].centre[1] - here[1])) - bounds_[r].radius;
        if (p.ref >= 0 && off > 0 && off * off > least) continue;
        for (int ref : roads_->entries[r].walk) {
            float q[3];
            Nearest(ref, here, q);
            const float d2 = Length2(q[0] - here[0], q[2] - here[1]);
            if (p.ref < 0 || d2 < least) least = d2, p.ref = ref;
        }
    }
    if (p.ref < 0) return false;
    p.entered = int(random_.Next() & 1);
    p.correcting = true, p.count = 0;
    return true;
}

void Pedestrians::AddOfficer(const TrafficLeaver& l, int gun)
{
    if (!active_ || l.character < 0 || size_t(l.character) >= file_->characters.size()) return;
    Pedestrian p;
    p.character = l.character;
    p.driver = true;  // not one of the 8
    p.officer = l.officer;
    p.category = 1;
    p.car = l.car;
    for (int k = 0; k < 3; ++k) p.pos[k] = p.before[k] = l.pos[k];
    p.heading = p.before[3] = l.heading;
    // 0x439790 / 0x439430: alert (the behaviour entry's +0xc = -1): he sees
    // all around; the mover's numbers are the character's (here the
    // civilians' 2 and 2; 0x4bc910's run speed +0x1790 taken as 5)
    p.alert = p.look = true;
    // section 128: his gun (0x439090: +0x388 -> vtbl+0x208(0x438850)); type
    // 6's record (0x41bba0): +0x10 -> +0x3c crouch when hit, +0x18 -> +0x54
    // burst, +0x1c -> +0x58 pause, +0x20 -> +0x3e dive when hit (+0x14,
    // +0x24, +0x28, +0x2c: 0 for both). DEFAULT.ACP: 3 {10, 1, 0, 2.0,
    // 0.5, 0..}, 4 {10, 0, 0, 3.0, 2.0, 1, 0..}.
    p.gun = gun;
    p.crouchOnHit = l.officer == 3, p.dive = l.officer == 4;
    p.burstLength = l.officer == 3 ? 2.0f : 3.0f, p.pauseLength = l.officer == 3 ? 0.5f : 2.0f;
    float height;
    if (Ground(p, height)) p.pos[1] = p.before[1] = height;
    Play(p, kActIdleP, "Idle");
    p.fade = 1;
    if (l.dead) Die(p, kActDie), Lie(p, l.lying);
    people.push_back(p);
    if (log)
        log("People: a police officer (character %d, personality %d%s, gun %d) stands at (%.1f %.2f %.1f)", l.character, l.officer,
            l.car >= 0 ? ", from his car" : ", at a road block", gun, p.pos[0], p.pos[1], p.pos[2]);
}

// Section 140. 0x413e60 -> 0x418220: category 8, gun 1 (vtbl+0x208), the
// personality 7 of DEFAULT.ACP: {5}, {2, 6 (10, crouch 0, 0, burst 1.5,
// pause 1, dive 0)}, {0 (stop 3, slow 1, face)}; 0x41a240: 5 m/s, 1 m/s2,
// alert. He alone has a brain to be told to get in (behaviour +0x408, set
// at 0x4154e1): the other drivers, thrown out, only run (0x419370 does
// nothing). The chance is taken once, on the first tick on foot after the
// player threw him out (+0x418 == 2), until he has gone back once (+0x420).
void Pedestrians::AddSpecial(const TrafficLeaver& l)
{
    if (!active_ || l.character < 0 || size_t(l.character) >= file_->characters.size()) return;
    Pedestrian p;
    p.character = l.character;
    p.driver = true;
    p.special = true;
    p.category = p.script.category = 8;
    p.script.fights = p.script.seeks = p.script.face = true;
    p.script.stop = 3.0f, p.script.slow = 1.0f;
    p.gun = 1;
    p.burstLength = 1.5f, p.pauseLength = 1.0f;
    for (int k = 0; k < 3; ++k) p.pos[k] = p.before[k] = l.pos[k];
    p.heading = p.before[3] = l.heading;
    p.maxSpeed = p.ownSpeed = 5.0f;
    p.maxAccel = p.ownAccel = 1.0f;
    p.alert = p.look = true;
    float height;
    if (Ground(p, height)) p.pos[1] = p.before[1] = height;
    Play(p, kActIdleP, "Idle");
    p.fade = 1;
    if (l.dead) Die(p, kActDie), Lie(p, l.lying);
    else if (l.thrown && !l.tried && (random_.Next() & 1)) p.entering = true, p.car = l.car;
    people.push_back(p);
    if (log)
        log("People: the special driver (character %d, gun %d) stands at (%.1f %.2f %.1f)%s", l.character, p.gun, p.pos[0], p.pos[1],
            p.pos[2], l.dead ? ", dead" : p.entering ? " and goes back to his car" : "");
}

// 0x4766c0 -> 0x4ca670 (section 137): at the object's place, as he faces
// there; the gun (vtbl+0x208) not in his hand yet, the personality's entry not
// alert (0x418710: +0xc = 0.7): he sees only ahead until he finds a target or
// hears a shot.
bool Pedestrians::AddScripted(const ScriptPerson& s)
{
    if (!active_ || s.character < 0 || size_t(s.character) >= file_->characters.size()) return false;
    Pedestrian p;
    p.character = s.character;
    p.driver = true;  // not one of the 8
    p.category = s.category;
    p.script = s;
    for (int k = 0; k < 3; ++k) p.pos[k] = p.before[k] = s.pos[k];
    p.heading = p.before[3] = s.heading;
    p.look = true;
    p.health = p.lastHealth = s.health;
    p.gun = s.gun;
    p.crouchOnHit = s.crouch, p.dive = s.dive;
    p.burstLength = s.burst, p.pauseLength = s.pause;
    float height;
    if (Ground(p, height)) p.pos[1] = p.before[1] = height;
    Play(p, kActIdleP, "Idle");
    p.fade = 1;
    if (p.health <= 1e-5f) Die(p, kActDie);  // 0x4c3650
    people.push_back(p);
    if (log)
        log("Characters: actor %d (character %d, category %d, gun %d, health %.2f) at (%.1f %.2f %.1f), placed at height %.2f",
            s.actor, s.character, s.category, s.gun, p.health, p.pos[0], p.pos[1], p.pos[2], s.pos[1]);
    return true;
}

int Pedestrians::FindScripted(int actor) const
{
    for (size_t i = 0; i < people.size(); ++i)
        if (actor >= 0 && people[i].script.actor == actor) return int(i);
    return -1;
}

int Pedestrians::RemoveDrivers()
{
    const size_t before = people.size();
    people.erase(std::remove_if(people.begin(), people.end(), [](const Pedestrian& p) {
        return p.driver && !p.officer && p.script.actor < 0;  // not the police or a mission's
    }), people.end());
    if (people.size() != before)
        for (Pedestrian& p : people) p.seen.clear(), p.look = true;  // the indices moved
    return int(before - people.size());
}

void Pedestrians::RemoveScripted(int actor)
{
    const int i = FindScripted(actor);
    if (i < 0) return;
    people.erase(people.begin() + i);
    for (Pedestrian& p : people) p.seen.clear(), p.look = true;  // the indices moved
}

void Pedestrians::SetScriptedHealth(int actor, float health)
{
    const int i = FindScripted(actor);
    if (i < 0 || people[size_t(i)].state == Pedestrian::State::Dead) return;
    people[size_t(i)].health = people[size_t(i)].lastHealth = health;
}

void Pedestrians::Enter(size_t i, const float door[3], float heading)
{
    if (i >= people.size()) return;
    Pedestrian& p = people[i];
    p.entering = true;
    memcpy(p.door, door, sizeof(p.door));
    p.doorHeading = heading;
}

bool Pedestrians::Near(const float at[3], float distance) const
{
    for (const Pedestrian& p : people) {
        const float d[3] = { p.pos[0] - at[0], p.pos[1] - at[1], p.pos[2] - at[2] };
        if (p.state != Pedestrian::State::Dead && d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < distance * distance) return true;
    }
    return false;
}

// ---------------------------------------------------------- behaviours --

// 0x41a2b0 -> 0x41a300, every 21 ticks: at most 12 people within 3 m, or
// within 32 m and 45 degrees of the way one looks (all around when alert).
// fresh: only those who have not looked yet.
void Pedestrians::Neighbours(const PedPlayer& player, bool fresh)
{
    for (size_t i = 0; i < people.size(); ++i) {
        Pedestrian& p = people[i];
        if (fresh && !p.look) continue;
        p.look = false;
        p.seen.clear();
        const float nose[2] = { std::sin(p.heading), std::cos(p.heading) };
        auto see = [&](const float at[3], int who) {
            const float d[3] = { at[0] - p.pos[0], at[1] - p.pos[1], at[2] - p.pos[2] };
            const float l2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            if (p.seen.size() >= 12 || l2 > 32.0f * 32.0f) return;
            if (l2 < 9.0f || p.alert || (d[0] * nose[0] + d[2] * nose[1]) > 0.7f * std::sqrt(l2)) p.seen.push_back(who);
        };
        if (player.onFoot && !player.dead) see(player.pos, -1);
        for (size_t j = 0; j < people.size(); ++j)
            if (j != i && people[j].state != Pedestrian::State::Dead) see(people[j].pos, int(j));
    }
}

// 2's rays (0x41d540), 0.4 m above the feet: ahead by the speed + 0.6 m,
// and 0.75 m at 45 degrees from 0.2 m to either side.
void Pedestrians::Probe(Pedestrian& p, const std::vector<PedVehicle>& cars)
{
    if (p.probed || p.speed == 0) return;
    const float h[2] = { std::sin(p.heading), std::cos(p.heading) };
    const float side[2] = { -h[1] * 0.2f, h[0] * 0.2f };
    const float a = h[1] * kDiagonal, b = h[0] * kDiagonal;
    // ahead, to (cos, -sin) and to (-cos, sin) of the heading
    const float dirs[3][2] = { { h[0], h[1] }, { b + a, a - b }, { b - a, a + b } };
    for (int k = 0; k < 3; ++k) {
        const float s = k == 0 ? 0.0f : k == 1 ? -1.0f : 1.0f;
        const float from[3] = { p.pos[0] + h[0] * 0.2f + side[0] * s, p.pos[1] + kCentre - 0.65f,
                                p.pos[2] + h[1] * 0.2f + side[1] * s };
        const float d[3] = { dirs[k][0], 0, dirs[k][1] };
        float reach = k == 0 ? p.speed + 0.6f : 0.75f;
        p.struck[k] = false;
        CollisionWorld::Hit hit;
        if (collision && collision->Ray(from, d, reach, hit) && std::fabs(hit.normal[1]) < 0.7f) {
            p.struck[k] = true;
            p.normal[k][0] = hit.normal[0], p.normal[k][1] = hit.normal[2];
            reach = hit.distance;
        }
        for (const PedVehicle& c : cars) {
            if (Length2(c.pos[0] - p.pos[0], c.pos[2] - p.pos[2]) > 144.0f) continue;
            for (const FootObstacle& o : c.boxes) {
                float n[2];
                const float t = RayBox(from, dirs[k], reach, o, n);
                if (t < 0) continue;
                p.struck[k] = true;
                p.normal[k][0] = n[0], p.normal[k][1] = n[1];
                reach = t;
            }
        }
    }
    p.probed = true;
}

// 2 (0x41dac0). 0: nothing in the way; 1: aside; 2: the rays are still out.
int Pedestrians::Walls(Pedestrian& p, float out[2])
{
    out[0] = out[1] = 0;
    if (p.speed == 0) return 0;
    // 0x41e180: the posts within 8 m, not wider than 1 m
    if (++p.postTicks > 240 || Length2(p.pos[0] - p.postAt[0], p.pos[2] - p.postAt[1]) > 16.0f) {
        p.postTicks = 0;
        p.postAt[0] = p.pos[0], p.postAt[1] = p.pos[2];
        p.posts.clear();
        for (size_t i = 0; i < posts_.size(); ++i) {
            Post& o = posts_[i];
            if (Length2(o.at[0] - p.pos[0], o.at[1] - p.pos[2]) > 64.0f || std::fabs(o.y - p.pos[1]) > 8.0f) continue;
            if (o.radius < 0) {
                o.radius = 0;
                std::vector<std::vector<float>> shapes;
                if (collision) shapes = collision->InstanceShapes(o.instance);
                for (const std::vector<float>& s : shapes) {
                    const float* m = &s[5];
                    float r = s[0] == 0 ? 0 : s[2];
                    for (int k = 0; s[0] == 0 && k < 3; ++k)
                        r = std::max(r, s[size_t(2 + k)] * std::sqrt(Length2(m[4 * k], m[4 * k + 2])));
                    o.radius = std::max(o.radius, r);
                }
            }
            if (o.radius <= 1.0f) p.posts.push_back(int(i));
        }
    }
    const float h[2] = { std::sin(p.heading), std::cos(p.heading) };
    bool post = false;
    for (int i : p.posts) {  // 0x41e220
        const Post& o = posts_[size_t(i)];
        if (props && props->Broken(o.instance)) continue;
        const float d[2] = { o.at[0] - p.pos[0], o.at[1] - p.pos[2] };
        const float along = d[0] * h[0] + d[1] * h[1];
        const float off[2] = { d[0] - h[0] * along, d[1] - h[1] * along };
        if (along <= 0 || along >= p.speed + o.radius || Length2(off[0], off[1]) >= (o.radius + 1.0f) * (o.radius + 1.0f)) continue;
        out[0] = -off[0], out[1] = -off[1];
        post = true;
        break;
    }
    if (!p.probed) return post ? 1 : 2;
    p.probed = false;
    // 0x41ddc0
    const int bits = (p.struck[0] ? 1 : 0) | (p.struck[1] ? 2 : 0) | (p.struck[2] ? 4 : 0);
    const int use = bits == 1 ? 0 : bits == 2 || bits == 3 ? 1 : bits == 4 || bits == 5 ? 2 : -1;
    if (use >= 0) out[0] += p.normal[use][0] * 12.0f, out[1] += p.normal[use][1] * 12.0f;
    if (bits == 7) out[0] -= h[0] * 120.0f, out[1] -= h[1] * 120.0f;
    return Length2(out[0], out[1]) < 1e-10f ? 0 : 1;
}

// 9 (0x41cb10): of the vehicles within 12 m that move faster than 1 m/s the
// first to come within 3 m: aside from its line for 32 ticks, running.
bool Pedestrians::Dodge(Pedestrian& p, const std::vector<PedVehicle>& cars, float out[2])
{
    const float v[2] = { std::sin(p.heading) * p.speed, std::cos(p.heading) * p.speed };
    const PedVehicle* threat = nullptr;
    float soon = 30.0f;
    for (const PedVehicle& c : cars) {
        const float d[3] = { p.pos[0] - c.pos[0], p.pos[1] + kCentre - c.pos[1], p.pos[2] - c.pos[2] };
        if (std::fabs(c.speed) <= 1.0f || d[0] * d[0] + d[1] * d[1] + d[2] * d[2] >= 144.0f) continue;
        const float r[2] = { c.dir[0] * c.speed - v[0], c.dir[2] * c.speed - v[1] };
        const float r2 = Length2(r[0], r[1]);
        const float t = r2 < 1e-10f ? 0.0f : (d[0] * r[0] + d[2] * r[1]) / r2;
        if (t < 0 || t >= soon) continue;
        const float q[3] = { d[0] - r[0] * t, d[1], d[2] - r[1] * t };
        if (q[0] * q[0] + q[1] * q[1] + q[2] * q[2] >= 9.0f) continue;
        soon = t, threat = &c;
    }
    if (threat) {
        float side[2] = { -threat->dir[2], threat->dir[0] };
        if ((threat->pos[0] - p.pos[0]) * side[0] + (threat->pos[2] - p.pos[2]) * side[1] > 0) side[0] = -side[0], side[1] = -side[1];
        Unit(side);
        if (p.dodge < 0) Say(p, 1, "steps aside for a car");
        p.dodge = 32;
        p.dodgeDir[0] = side[0], p.dodgeDir[1] = side[1];
        p.dodgeForce = 120.0f;
    }
    if (p.dodge == 0) {
        p.askSpeed = std::max(p.askSpeed, p.ownSpeed), p.askAccel = std::max(p.askAccel, p.ownAccel);
        p.dodge = -1;
    }
    if (p.dodge < 0) return false;
    p.askSpeed = std::max(p.askSpeed, 5.0f), p.askAccel = std::max(p.askAccel, 64.0f);
    --p.dodge;
    out[0] += p.dodgeDir[0] * p.dodgeForce, out[1] += p.dodgeDir[1] * p.dodgeForce;
    p.dodgeForce *= 0.5f;
    return true;
}

// 11 (0x41b1a0) with its parameter 0: once begun it never ends.
bool Pedestrians::Flee(Pedestrian& p, const PedPlayer& player, float out[2])
{
    float sum[2] = {};
    bool any = false;
    for (int who : p.seen) {
        if (who >= 0 || !player.onFoot || !player.armed || player.dead) continue;  // only the player carries a gun
        const float d[3] = { player.pos[0] - p.pos[0], player.pos[1] - p.pos[1], player.pos[2] - p.pos[2] };
        const float l2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (l2 < 1e-5f || l2 >= 1024.0f) continue;
        sum[0] -= d[0] / l2, sum[1] -= d[2] / l2;
        any = true;
    }
    if (alarm_ > 0) {
        const float d[2] = { alarmAt_[0] - p.pos[0], alarmAt_[2] - p.pos[2] };
        if (Length2(d[0], d[1]) <= 400.0f) sum[0] -= 4.0f * d[0], sum[1] -= 4.0f * d[1], any = true;
    }
    if (any && Unit(sum)) {
        p.fleeDir[0] = sum[0] * 32.0f, p.fleeDir[1] = sum[1] * 32.0f;
        if (!p.flees) Say(p, 2, alarm_ > 0 ? "runs from the explosion" : "runs from the gun");
        p.flees = p.alert = true;
    }
    if (!p.flees) return false;
    p.askSpeed = std::max(p.askSpeed, 5.0f), p.askAccel = std::max(p.askAccel, 64.0f);
    out[0] += p.fleeDir[0], out[1] += p.fleeDir[1];
    return true;
}

// 8 (0x41fdc0): the mean of the offsets to those within 4 m, turned round.
// (As in the game the farther ones count more.)
bool Pedestrians::Apart(const Pedestrian& p, const PedPlayer& player, float out[2]) const
{
    int n = 0;
    float sum[2] = {};
    for (int who : p.seen) {
        if (who < 0 && !player.onFoot) continue;
        if (who >= int(people.size())) continue;
        const float* at = who < 0 ? player.pos : people[size_t(who)].pos;
        const float d[3] = { at[0] - p.pos[0], at[1] - p.pos[1], at[2] - p.pos[2] };
        const float l2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (l2 < 1e-5f || l2 > 16.0f) continue;
        sum[0] -= d[0], sum[1] -= d[2];
        ++n;
    }
    if (n) out[0] += sum[0] / float(n), out[1] += sum[1] / float(n);
    return n != 0;
}

// 0x407cc0: where on the lane's road p is (0..1), and the lane's point.
float Pedestrians::Nearest(int ref, const float p[2], float out[3]) const
{
    const float length = roads_->Length(ref);
    const int n = std::max(4, int(length / 3.0f));
    auto far2 = [&](float t) {
        const RoadPoint q = roads_->RefPoint(ref, t);
        return Length2(q.pos[0] - p[0], q.pos[2] - p[1]);
    };
    int best = 0;
    float least = far2(0);
    for (int i = 1; i <= n; ++i) {
        const float d = far2(float(i) / float(n));
        if (d < least) least = d, best = i;
    }
    float lo = std::max(0.0f, float(best - 1) / float(n)), hi = std::min(1.0f, float(best + 1) / float(n));
    for (int k = 0; k < 14; ++k) {
        const float a = lo + (hi - lo) / 3.0f, b = hi - (hi - lo) / 3.0f;
        if (far2(a) <= far2(b)) hi = b;
        else lo = a;
    }
    // the ends themselves, which the search only comes near to
    float t = 0.5f * (lo + hi);
    if (far2(0) <= far2(t)) t = 0;
    if (far2(1) <= far2(t)) t = 1;
    const RoadPoint q = roads_->RefPoint(ref, t);
    for (int k = 0; k < 3; ++k) out[k] = q.pos[k];
    return t;
}

// 4 (0x41f250): straight on while the point one second ahead is within 1.1 m
// of the path (looked at every 15th time), else to the path's nearest point
// to it. At the other end than it came in by: the next path, the nearer of
// several. Without one it runs over the end and comes back.
void Pedestrians::Follow(Pedestrian& p, float out[2])
{
    const float h[2] = { std::sin(p.heading), std::cos(p.heading) };
    ++p.count;
    if (!p.correcting && ++p.count > 30) p.correcting = true, p.count = 0;
    if (!p.correcting) {
        out[0] += h[0], out[1] += h[1];
        return;
    }
    const float here[2] = { p.pos[0], p.pos[2] };
    float q[3];
    const float t = Nearest(p.ref, here, q);
    const int end = t < 0.01f && float(p.entered) > t ? 0 : t > 0.99f && float(p.entered) < t ? 1 : -1;
    if (end >= 0) {
        // 0x41f670
        float least = 0;
        const RoadNetwork::Next* next = nullptr;
        for (const RoadNetwork::Next& n : roads_->refs[size_t(p.ref)].next[end]) {
            const RoadPoint a = roads_->RefPoint(n.ref, n.reversed ? 1.0f : 0.0f);
            const float d = Length2(a.pos[0] - here[0], a.pos[2] - here[1]);
            if (!next || d < least) next = &n, least = d;
        }
        if (next) {
            const bool reversed = next->reversed;
            p.ref = next->ref;
            p.entered = reversed ? 1 : 0;
        }
    }
    // 0x41f820
    const float ahead[2] = { here[0] + h[0] * p.speed, here[1] + h[1] * p.speed };
    Nearest(p.ref, ahead, q);
    p.count = 0;
    if (Length2(q[0] - ahead[0], q[2] - ahead[1]) < 1.2f) {
        p.correcting = false;
        out[0] += h[0] * 2.0f, out[1] += h[1] * 2.0f;
        return;
    }
    p.correcting = true;
    out[0] += q[0] - here[0], out[1] += q[2] - here[1];
}

// ------------------------------------------------------------ officers --

// 0x41a510 (the behaviour manager, every 22 ticks, 0x419d28), for the
// officers: the police (category 1, 0x590c10) take the player (category 0)
// among those they see (0x41a300's list; alert: all around within 32 m) while
// his felony is at least 1e-5 (0x78e9b0, [0x8ac320] vtbl+0x54), the nearest
// one; as one to attack (+0x3ec) once he has hurt an officer (0x7e989c[1],
// 0x41a8f0: type 6, not here), else to follow (+0x3e8). None: +0x3e8 = the
// person's +0x1c (none here), type 0 stopped (vtbl+0x1c).
void Pedestrians::Choose(const PedPlayer& player)
{
    for (Pedestrian& p : people) {
        if (!p.officer || p.state == Pedestrian::State::Dead) continue;
        bool sees = false;
        for (int who : p.seen) sees = sees || who == -1;
        p.hasTarget = sees && player.felony >= 1e-5f && !player.dead;
    }
    // Section 137: a mission's character whose row of 0x788c20 is hostile to
    // the player (categories 1, 2, 4, 6, 8, 10; column 0) takes him when he
    // sees him and is alert or has him in the aim's cone; from then he and
    // those of his category he sees are alert (+0xc = -1).
    for (Pedestrian& p : people) {
        if (!p.script.fights || p.officer || p.state == Pedestrian::State::Dead) continue;
        const int c = p.category;
        bool sees = false;
        for (int who : p.seen) sees = sees || who == -1;
        p.hasTarget = sees && (c == 2 || c == 4 || c == 6 || c == 8 || c == 10) && (p.alert || p.aimHas) && !player.dead;
        if (!p.hasTarget) continue;
        if (!p.alert && !p.special && log) log("Characters: actor %d has seen the player", p.script.actor);
        p.alert = true;
        for (int who : p.seen)
            if (who >= 0 && size_t(who) < people.size() && people[size_t(who)].category == c) people[size_t(who)].alert = true;
    }
}

// ------------------------------------------------------- the gun fight --

// 0x41a8f0 (from 0x527ad0, the shooter the player): the victim's category c
// not one the player's row of 0x788c20 is hostile to (1, the police: row 0
// has 0) -> its entry made alert (+0xc = -1) and 0x7e989c[c] + 1, at most
// 3 (cleared at 0x419a0a).
void Pedestrians::PlayerHurtOfficer()
{
    if (hostile_ < 3) ++hostile_;
    if (log) log("Police: an officer is hurt by the player: 0x7e989c[1] = %d", hostile_);
}

bool Pedestrians::Sight(const float from[3], const float to[3]) const
{
    float d[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1e-4f || !collision) return true;
    for (float& x : d) x /= l;
    CollisionWorld::Hit h;
    return !collision->Cast(ground, from, d, l, h) || h.distance >= l;
}

// The aim controller (character +0x318, vtbl 0x788c04; its update +0xc =
// 0x526450, fed by 0x4c1b40 with the eye, position + (0, 0.3, 0) at
// 0x8b38ac, and the facing, vtbl+0x74). Nobody gives an officer a point
// (+0xc8: type 6's 0x41c2b0 only with +0x42, 0 here), so it looks itself:
// every 31st tick (+0xbc > 30; a fresh one, +0xb8, waits for it) it keeps
// its target while 0x527210 still sees it, else 0x526cb0 searches the
// categories its row of 0x788c20 is hostile to (row 1: the player and 2..11;
// civilians are 12, 0x41830a) for the living (vtbl+0x80) with the best
// 0x527430 score: the cosine to the target's point (+0.3, 0x8b4ccc) if at
// least 0.8 (0x5275b0 for a shooter not the player), x 1 within 10 m, then
// 1 - (d - 10) / 90, -1000 from 100 m, x 2; above 0 and in sight. Every tick
// the target counts (+0x364) while its cosine is at least 0.8 (0x5267eb).
void Pedestrians::Aim(Pedestrian& p, const PedPlayer& player)
{
    const float eye[3] = { p.pos[0], p.pos[1] + kCentre + 0.3f, p.pos[2] };
    const float at[3] = { player.target[0], player.target[1] + 0.3f, player.target[2] };
    const float f[3] = { std::sin(p.heading), 0, std::cos(p.heading) };
    const float d[3] = { at[0] - eye[0], at[1] - eye[1], at[2] - eye[2] };
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    const float c = l > 1e-4f ? (f[0] * d[0] + f[2] * d[2]) / l : 1.0f;
    if (++p.aimTicks > 30) {
        p.aimTicks = 0;
        const bool fresh = p.aimFresh;
        p.aimFresh = false;
        if (fresh || !p.aimKept || !Sight(eye, at)) {
            p.aimKept = false;
            const float near = l <= 10.0f ? 1.0f : (10.0f - l) * (1.0f / 90.0f) + 1.0f;
            const float score = l < 100.0f ? near * (c >= 0.8f ? c : 0.0f) * 2.0f : -1000.0f;
            p.aimKept = !player.dead && score > 0 && Sight(eye, at);
        }
    } else if (p.aimFresh) {
        p.aimHas = false;
        return;
    }
    if (p.aimKept && player.dead) p.aimKept = false;
    p.aimHas = p.aimKept && c >= 0.8f;
}

// 0x41c320 (police only): a wanted player below 0.25 (0x78e9a8) is not shot
// at: within 6.1 m (37.21, 0x78f068) he is held, and after 320 ticks (+0x68)
// the officer arrests him (0x41a960 0xac, eAct_GetArrested; his +0x184f,
// vtbl+0x138); every 342 ticks (+0x44) a shout (vtbl+0xf4, 0x4a8700: not
// here).
bool Pedestrians::ArrestOrShoot(Pedestrian& p, float d2, const PedPlayer& player)
{
    const bool shoot = !(player.felony > 1e-5f && player.felony < 0.25f);
    if (p.shout == 0) {
        p.shout = 342;
        if (log) log("Police: an officer shouts at (%.1f %.1f)", p.pos[0], p.pos[2]);
    }
    --p.shout;
    if (shoot) {
        p.arrest = 0;
        return true;
    }
    if (d2 < 37.21f && !player.busted && !busted && ++p.arrest > 320) {
        busted = true;
        if (log) log("Police: an officer arrests the player at (%.1f %.1f), felony %.2f", p.pos[0], p.pos[2], player.felony);
    }
    return false;
}

// 0x41c400: the shot's way ([0x8ac49c] vtbl+8 from the position along the
// facing, the gun's range) is taken only when it meets one the shooter's row
// of 0x788c20 is hostile to (0x526c80; 0xc: the player): the world, an
// officer or a civilian first -> no bullet.
bool Pedestrians::LineOfFire(const Pedestrian& p, const PedPlayer& player) const
{
    const float eye[3] = { p.pos[0], p.pos[1] + kCentre + 0.3f, p.pos[2] };
    const float f[3] = { std::sin(p.heading), 0, std::cos(p.heading) };
    const float range = GunInfo(p.gun).range;
    // the player as a vertical cylinder
    const float o[2] = { player.body[0] - eye[0], player.body[2] - eye[2] };
    const float t = o[0] * f[0] + o[1] * f[2];
    if (t < 0 || t > range) return false;
    const float x = eye[0] + f[0] * t - player.body[0], z = eye[2] + f[2] * t - player.body[2];
    if (x * x + z * z > player.radius * player.radius || std::fabs(eye[1] - player.body[1]) > player.halfHeight) return false;
    float other = 0;
    if (OnRayBut(eye, f, other, int(&p - people.data())) >= 0 && other < t) return false;
    CollisionWorld::Hit h;
    return !collision || !collision->Cast(ground, eye, f, t, h) || h.distance >= t;
}

// 0x41c500: hit while standing, one time in four (the mission's random,
// [0x8ac314] +0x6a98) he moves aside: a side by the next draw's sign, 6 m of
// room asked by 0x41c700 (0.45 m up; within 2 m blocked: the other side, then
// none); with the room free a dive one time in three (0x41bae0), else the
// step aside. 0xa8 Dive_Left, 0xa9 ShotAvoid_Left, 0xaa Dive_Right, 0xab
// ShotAvoid_Right; 0 none.
int Pedestrians::DiveAction(Pedestrian& p)
{
    if ((random_.Next() & 3) != 1) return 0;
    bool left = int32_t(random_.Next()) < 0;
    const float f[2] = { std::sin(p.heading), std::cos(p.heading) };
    const float start[3] = { p.pos[0], p.pos[1] + kCentre + 0.45f, p.pos[2] };
    auto room = [&](bool l, float& d) {
        const float dir[3] = { l ? f[1] : -f[1], 0, l ? -f[0] : f[0] };
        CollisionWorld::Hit h;
        if (!collision || !collision->Cast(ground, start, dir, 6.0f, h)) return false;
        d = h.distance;
        return true;
    };
    float d = 0;
    int kind = 3;
    if (room(left, d)) {
        if (d < 2.0f) {
            left = !left;
            if (room(left, d)) {
                if (d < 2.0f) return 0;
                kind = 1;
            }
        } else {
            kind = 1;
        }
    }
    const uint32_t u = random_.Next();
    if (kind != 1 && u % 3 == 1) return left ? 0xa8 : 0xaa;
    return left ? 0xa9 : 0xab;
}

// 0x41a990 2 / 3 -> vtbl+0x1f4 (0x4c13e0) with real 0 / 1: the Shoot
// action (0x8b; not drawn here); from the eye along the facing (vtbl+0x74,
// no aim point: +0x33c clear) plus a spread from the character's random
// (+0x17ec, 2r - 1 per axis): 0.087 for guns 0, 1, 2, 7, else 0.118
// (the player's 0.03); real: a bullet, the round counted (0x4d5950; the
// bullet is sent whatever is left: no reloads here).
void Pedestrians::Shoot(Pedestrian& p, bool real)
{
    const float s = (p.gun == 0 || p.gun == 1 || p.gun == 2 || p.gun == 7) ? 0.0870000f : 0.118f;
    PedShot shot;
    shot.from[0] = p.pos[0], shot.from[1] = p.pos[1] + kCentre + 0.3f, shot.from[2] = p.pos[2];
    float d[3] = { std::sin(p.heading), 0, std::cos(p.heading) };
    for (float& x : d) x += s * (random_.Float() * 2.0f - 1.0f);
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (int k = 0; k < 3; ++k) shot.dir[k] = d[k] / l;
    shot.gun = p.gun, shot.shooter = int(&p - people.data()), shot.real = real;
    shots.push_back(shot);
    // the action Shoot (0x8b) either way: the arm up, the kick from the start
    p.armTicks = 1, p.recoil = 0;
}

// Type 6 (0x41bd40) for an officer (category 1; +0x40, +0x41, +0x42 clear):
//   - no burst and no pause: a burst (+0x4c = +0x54);
//   - the aim (vtbl+0x98 / vtbl+0xec: the controller above);
//   - crouched after a hit (+0x3c): up again after 267 ticks (+0x5c);
//   - hit since the last tick (vtbl+0xb4 below +0x60) while standing (its
//     speed, +0x178c, at most 1e-5): crouch (+0x3c) or move aside (+0x3e),
//     answer 7;
//   - no target in the cone, or a player not wanted: 0;
//   - armed, alert, gun not out: drawn (0x41a990 0);
//   - the gun changed: the wait cleared; cl = 0x41c320;
//   - the wait over (+0x28), in a burst, armed: cl and 0x41c400 -> a
//     bullet, else the gesture; the wait 60 / the gun's +0xc x 120 ticks
//     (the table's +0xc: 200 a minute for 1, 60 for 4);
//   - within 20 m (400) in a burst: answer 1;
//   - pausing (+0x50 above 0.01): the pause runs, answer 0; else the wait
//     and the burst run, a burst over starts the pause (+0x58).
int Pedestrians::Fight(Pedestrian& p, const PedPlayer& player)
{
    // section 137: not the police (category 1): no felony asked, no arrest
    // (0x41c08c: always a bullet when the line of fire is free), the clocks
    // run without a target too (0x41c1de), the gun drawn as soon as alert,
    // and never answer 1
    const bool police = p.category == 1;
    const bool armed = p.gun >= 0;
    const float x = std::fabs(p.speed);
    if (p.pause == 0 && p.burst == 0) p.burst = p.burstLength;
    Aim(p, player);
    if (p.crouchOnHit && p.crouchTicks > 0) {
        if (p.crouchTicks > 0x10b && p.crouched) {
            p.crouched = false, p.crouchTicks = 0;
            if (Play(p, 0x25, "StandUp")) p.busy = int(p.body.clip.clip->duration * 120.0f);
        } else {
            ++p.crouchTicks;
        }
    }
    if (p.health < p.lastHealth) {
        p.lastHealth = p.health;
        if (x <= 1e-5f) {
            if (p.crouchOnHit && p.crouchTicks == 0) {
                p.crouched = true, p.crouchTicks = 1;
                Play(p, 0x24, "Crouch");
                if (log) log("Police: an officer is hit and crouches at (%.1f %.1f)", p.pos[0], p.pos[2]);
                return 7;
            }
            if (!p.crouched && p.dive) {
                if (const int a = DiveAction(p)) {
                    static const char* const kNames[4] = { "Dive_Left", "ShotAvoid_Left", "Dive_Right", "ShotAvoid_Right" };
                    if (Play(p, a, kNames[a - 0xa8])) p.busy = int(p.body.clip.clip->duration * 120.0f);
                    if (log)
                        log("Police: an officer is hit: %s (clip %s) at (%.1f %.1f)", kNames[a - 0xa8],
                            p.busy && p.body.clip.clip ? p.body.clip.clip->name.c_str() : "-", p.pos[0], p.pos[2]);
                    return 7;
                }
            }
        }
    }
    if (police && !p.aimHas) return 0;
    if (police && player.felony <= 1e-5f) return 0;  // the target is the player (category 0)
    if (armed && p.alert && !p.gunOut) {
        p.gunOut = true;
        // the handler (0x4cd850): reach in, then pull out (section 130)
        p.drawStep = PlayOver(p, "ReachIn") ? 1 : PlayOver(p, "PullOut") ? 2 : 0;
        if (log)
            log("%s draws gun %d at (%.1f %.1f), clip %s", police ? "Police: an officer" : "Characters: one", p.gun, p.pos[0], p.pos[2],
                p.over.clip.clip && p.drawStep ? p.over.clip.clip->name.c_str() : "-");
    }
    bool near = false;
    if (p.gunOut && p.aimHas) {
        if (p.gun != p.gunType) p.gunType = p.gun, p.shotWait = 0;
        const float d[3] = { player.target[0] - p.pos[0], player.target[1] - (p.pos[1] + kCentre), player.target[2] - p.pos[2] };
        const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        bool cl = !police || ArrestOrShoot(p, d2, player);
        if (p.shotWait <= 0 && p.burst > 0 && armed) {
            if (cl) cl = LineOfFire(p, player);
            Shoot(p, cl);
            p.shotWait = int(60.0f / float(GunInfo(p.gun).maxAmmo) * 120.0f);
        }
        near = police && p.burst > 0 && d2 < 400.0f;
    }
    if (p.pause > 0.01f) {
        p.pause -= kTick;
        if (p.pause <= 0.01f) p.pause = 0;
        return 0;
    }
    p.shotWait = p.shotWait > 0 ? p.shotWait - 1 : 0;
    p.burst -= kTick;
    if (p.burst <= 0) p.pause = p.pauseLength, p.burst = 0;
    return near ? 1 : 0;
}

// Type 0 (class 0x68, 0x41c890; set up 0x41c7d0 with the record's p1 = stop
// (+0x28), p2 = slow (+0x24), p3 = face (+0x31)): further than stop, towards
// the point at min(d / slow, 1) x the top speed (vtbl+0x100, +0x1798); with
// face, turned to it when 0.01 rad (0x78e8dc) or more off (x 120 a second:
// at once here).
bool Pedestrians::Seek(Pedestrian& p, const float at[3], float stop, float slow, bool face, float out[2])
{
    const float d[3] = { at[0] - p.pos[0], at[1] - p.pos[1], at[2] - p.pos[2] };
    const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    bool answer = false;
    if (stop < dist) {
        const float top = p.maxSpeed, speed = std::min(dist / slow * top, top);
        out[0] += d[0] * speed / dist, out[1] += d[2] * speed / dist;
        answer = true;
        if (!face) return true;
    }
    if (face && Length2(d[0], d[2]) > 1e-8f) {
        float diff = std::atan2(d[0], d[2]) - p.heading;
        while (diff < -3.14159265f) diff += 6.28318531f;
        while (diff > 3.14159265f) diff -= 6.28318531f;
        if (std::fabs(diff) >= 0.01f) {
            p.face = std::atan2(d[0], d[2]), p.facing = true;
            return true;
        }
    }
    return answer;
}

// Type 5 (class 0x6b, 0x41ec70; attached by 0x418c50), sent by the order to
// get in: the task gives the place again every tick (0x4cc6b0 -> 0x419400,
// which clears its steps +0x14 and +0x15), so each time first turned to it
// (0.03 rad or more off: x 120 a second, at once), then on with all he has
// (the direction x 100, 0x4195f0: no slowing down), until within 0.1 m
// (0x78e9ac; 0.3 here, the mover's steps being coarser), then turned to the
// door's heading until within 0.03 rad (0x78ed74); then done (+0x2c clear).
bool Pedestrians::ToDoor(Pedestrian& p, float out[2])
{
    if (!p.entering) return false;
    const float d[2] = { p.door[0] - p.pos[0], p.door[2] - p.pos[2] };
    const float dist = std::sqrt(Length2(d[0], d[1]));
    if (dist >= 0.3f) {
        float off = std::atan2(d[0], d[1]) - p.heading;
        while (off < -3.14159265f) off += 6.28318531f;
        while (off > 3.14159265f) off -= 6.28318531f;
        if (std::fabs(off) >= 0.03f) {
            p.face = std::atan2(d[0], d[1]), p.facing = true;
            return true;
        }
        out[0] = d[0] * 100.0f / dist, out[1] = d[1] * 100.0f / dist;
        return true;
    }
    float diff = p.doorHeading - p.heading;
    while (diff < -3.14159265f) diff += 6.28318531f;
    while (diff > 3.14159265f) diff -= 6.28318531f;
    if (std::fabs(diff) > 0.03f) {
        p.face = p.doorHeading, p.facing = true;
        return true;
    }
    if (p.waits) return true;
    p.entering = false;
    entered.push_back({ p.car, p.character, { p.pos[0], p.pos[1], p.pos[2] }, p.heading, p.special });
    p.car = -2;  // gone (Step removes him)
    return true;
}

// 0x418c80 with personality 4 (the second officer, one at a road block):
// {6, 2}, {0 (6, 10, face)}, {4 (1.2, the last flag set: no path while he
// has a target; without one the nearest path at 2 m/s, 0x41f640 / vtbl+0x104)};
// personality 3 (a car's driver): {5}, {6, 2, 9}, {0 (1024, 1, no face):
// stands}. Type 6 (class 0x6d, 0x41bd40: the gun fight once he has been
// hurt) is not here.
void Pedestrians::OfficerWish(Pedestrian& p, const std::vector<PedVehicle>& cars, const PedPlayer& player, float out[2])
{
    out[0] = out[1] = 0;
    Pedestrian::Clock& walls = p.clock[0];
    auto wallsAnswer = [&] {
        bool any = false;
        if (walls.timer >= walls.interval) {
            const int code = Walls(p, out);
            Answer(walls, code);
            any = code != 0;
        }
        if (++walls.timer >= walls.interval) Probe(p, cars);
        return any;
    };
    if (p.hasTarget || p.entering) p.askSpeed = 5.0f;  // 0x41c830 -> vtbl+0x114 (stand-in for +0x1790)
    if (p.officer == 3) {
        if (ToDoor(p, out)) return;
        // group 1: {6, 2, 9} (section 128: type 6 answers too)
        p.answer = Fight(p, player);
        bool any = p.answer != 0;
        any = wallsAnswer() || any;
        any = Dodge(p, cars, out) || any;
        if (any) return;
        if (p.hasTarget) Seek(p, player.pos, 1024.0f, 1.0f, false, out);
        return;
    }
    // group 0: {6, 2} (section 128: type 6 answers too)
    p.answer = Fight(p, player);
    const bool fight = p.answer != 0;
    if (wallsAnswer() || fight) return;
    if (p.hasTarget) {
        if (Seek(p, player.pos, 6.0f, 10.0f, true, out)) return;
        p.ref = -1;  // type 4 with its flag: the path dropped
        return;
    }
    if (p.ref < 0) {
        float d;
        if (!NearestPath(p, d)) return;
    }
    p.askSpeed = 2.0f;
    Follow(p, out);
}

// Section 137: the personalities of MISSION77.ACP: {6, 2}, {0}: the gun
// fight and the walls, then towards the target up to the record's stop (1024
// m: he stays; 5 m), turned to it. Without a personality he only stands.
void Pedestrians::ScriptedWish(Pedestrian& p, const std::vector<PedVehicle>& cars, const PedPlayer& player, float out[2])
{
    out[0] = out[1] = 0;
    if (p.special && ToDoor(p, out)) return;  // group 0: before the gun fight
    if (!p.script.fights) return;
    // (type 0 asks +0x1790, his run speed (0x4bc910): still the constructor's
    // 2 m/s, 0x4d408a; only 0x41a240, out of a car, makes it 5)
    p.answer = Fight(p, player);
    bool any = p.answer != 0;
    Pedestrian::Clock& walls = p.clock[0];
    if (walls.timer >= walls.interval) {
        const int code = Walls(p, out);
        Answer(walls, code);
        any = any || code != 0;
    }
    if (++walls.timer >= walls.interval) Probe(p, cars);
    if (any) return;
    if (p.hasTarget && p.script.seeks) Seek(p, player.pos, p.script.stop, p.script.slow, p.script.face, out);
}

// 0x418c80: the groups in turn.
void Pedestrians::Wish(Pedestrian& p, const std::vector<PedVehicle>& cars, const PedPlayer& player, float out[2])
{
    Pedestrian::Clock &walls = p.clock[0], &flee = p.clock[1], &apart = p.clock[2];
    out[0] = out[1] = 0;
    bool any = false;
    if (walls.timer >= walls.interval) {
        const int code = Walls(p, out);
        Answer(walls, code);
        any = code != 0;
    }
    if (++walls.timer >= walls.interval) Probe(p, cars);
    if (any) return;
    any = Dodge(p, cars, out);
    if (flee.timer >= flee.interval) {
        const bool on = Flee(p, player, out);
        Answer(flee, on ? 1 : 0);
        any = any || on;
    }
    ++flee.timer;
    if (any) return;
    if (apart.timer >= apart.interval) {
        any = Apart(p, player, out);
        Answer(apart, any ? 1 : 0);
    }
    ++apart.timer;
    if (!any) Follow(p, out);
}

// ------------------------------------------------------------ movement --

// 0x4d40e0: the wish is an acceleration, at most maxAccel and smoothed; a
// slow walker turns by at most 45 degrees at once; the heading is the way
// one moves.
void Pedestrians::Move(Pedestrian& p, const float wish[2])
{
    if (p.askSpeed != 0) p.maxSpeed = p.askSpeed, p.askSpeed = 0;
    if (p.askAccel != 0) p.maxAccel = p.askAccel, p.askAccel = 0;
    const float h[2] = { std::sin(p.heading), std::cos(p.heading) };
    float a[2] = { wish[0], wish[1] };
    if (Length2(a[0], a[1]) < 1e-10f) {
        a[0] = a[1] = p.accel[0] = p.accel[1] = 0;  // 0x4d4170
        p.speed -= std::min(p.maxAccel, p.speed * 12.0f) * kTick;
    } else if (p.speed <= p.maxSpeed * 0.2f) {  // 0x4d4b20
        const float l = std::sqrt(Length2(a[0], a[1])), c = (a[0] * h[0] + a[1] * h[1]) / l;
        if (c < 0.707f) {
            float side[2] = { a[0] / l - h[0] * c, a[1] / l - h[1] * c };
            if (!Unit(side)) side[0] = side[1] = 0;
            const float s = std::sqrt(1.0f - 0.707f * 0.707f);
            for (int k = 0; k < 2; ++k) a[k] = (h[k] * 0.707f + side[k] * s) * l;
        }
    }
    if (p.contact) {  // 0x4d41f7: from a standstill again
        p.speed = p.accel[0] = p.accel[1] = 0;
        p.contact = false;
    }
    Truncate(a, p.maxAccel);
    float v[2];
    for (int k = 0; k < 2; ++k) {
        p.accel[k] += (a[k] - p.accel[k]) * 0.15f;
        v[k] = h[k] * p.speed + p.accel[k] * kTick;
    }
    Truncate(v, p.maxSpeed);
    p.speed = std::sqrt(Length2(v[0], v[1]));
    if (p.speed * p.speed >= 1e-10f) {
        p.heading = std::atan2(v[0], v[1]);
        p.pos[0] += v[0] * kTick, p.pos[2] += v[1] * kTick;
    }
    if (p.speed > kRunFrom) Play(p, kActRunP, "Run");
    else if (p.speed > kWalkFrom) Play(p, kActWalkP, "Walk");
    else Play(p, kActIdleP, "Idle");
}

bool Pedestrians::Ground(const Pedestrian& p, float& height) const
{
    const float start[3] = { p.pos[0], p.pos[1] + kCentre, p.pos[2] }, dir[3] = { 0, -1, 0 };
    CollisionWorld::Hit h;
    if (!collision || !collision->Cast(ground, start, dir, 1.5625f, h)) return false;
    height = start[1] - h.distance;
    return true;
}

// As OnFoot::Collide, one of its three heights per tick.
void Pedestrians::Collide(Pedestrian& p, const std::vector<PedVehicle>& cars)
{
    static const float kHeights[3] = { 0.5f, 1.0f, 1.5f };
    const float start[3] = { p.pos[0], p.pos[1] + kHeights[tick_ % 3], p.pos[2] };
    const float nose[2] = { std::sin(p.heading), std::cos(p.heading) };
    for (int i = 0; collision && i < 8; ++i) {
        const float a = float(i) * 0.785398163f, dir[3] = { std::sin(a), 0, std::cos(a) };
        CollisionWorld::Hit h;
        if (!collision->Ray(start, dir, kRadius, h) || std::fabs(h.normal[1]) >= 0.7f) continue;
        if (dir[0] * nose[0] + dir[2] * nose[1] > 1e-5f) p.contact = true;  // 0x4c7f08
        p.pos[0] -= dir[0] * (kRadius - h.distance);
        p.pos[2] -= dir[2] * (kRadius - h.distance);
    }
    for (const PedVehicle& c : cars) {
        if (Length2(c.pos[0] - p.pos[0], c.pos[2] - p.pos[2]) > 144.0f) continue;
        for (const FootObstacle& o : c.boxes) {
            const float* m = o.matrix;
            const float d[3] = { p.pos[0] - m[12], p.pos[1] + 0.9f - m[13], p.pos[2] - m[14] };
            float l[3];
            for (int k = 0; k < 3; ++k) l[k] = d[0] * m[4 * k] + d[1] * m[4 * k + 1] + d[2] * m[4 * k + 2];
            const float hx = o.half[0] + kRadius, hz = o.half[2] + kRadius;
            if (std::fabs(l[1]) > o.half[1] + 0.8f || std::fabs(l[0]) >= hx || std::fabs(l[2]) >= hz) continue;
            // out by the nearest side, or round a corner: he is round; and
            // clear of it by 0.005 x 1.6 (0x4c7d33, section 140), else one
            // who brushes along the car stands still
            const float dx = hx - std::fabs(l[0]), dz = hz - std::fabs(l[2]);
            float n[2] = { 0, 0 }, depth;
            if (dx < kRadius && dz < kRadius) {
                const float cx = kRadius - dx, cz = kRadius - dz, far = std::sqrt(cx * cx + cz * cz);
                if (far >= kRadius) continue;
                n[0] = far > 1e-5f ? cx / far : 1.0f, n[1] = far > 1e-5f ? cz / far : 0.0f;
                depth = kRadius - far;
            } else {
                n[dx < dz ? 0 : 1] = 1;
                depth = std::min(dx, dz);
            }
            if (l[0] < 0) n[0] = -n[0];
            if (l[2] < 0) n[1] = -n[1];
            const float away[2] = { m[0] * n[0] + m[8] * n[1], m[2] * n[0] + m[10] * n[1] };
            if (away[0] * nose[0] + away[1] * nose[1] < 0) p.contact = true;
            p.pos[0] += away[0] * (depth + 0.008f);
            p.pos[2] += away[1] * (depth + 0.008f);
            // 0x4c5d50: faster than 15 m/s (the throw: as the player's)
            const float speed2 = Length2(o.vel[0], o.vel[2]);
            if (speed2 < 225.0f || p.state != Pedestrian::State::Walk) continue;
            p.velocity[0] = o.vel[0] * 0.6f, p.velocity[2] = o.vel[2] * 0.6f;
            p.velocity[1] = std::sqrt(speed2) * 0.18f + 1.0f;
            p.state = Pedestrian::State::Thrown;
            p.ticks = 0;
            p.health -= speed2 < 319.7516f ? 0.1f : speed2 < 719.4412f ? 0.3f : 0.5f;  // 0x4c0c10
            Play(p, kActCar, "Hit_By_Car");
            if (onStruck) onStruck(c);
            if (log)
                log("People: a vehicle at %.1f m/s throws one at (%.1f %.1f), health %.2f", std::sqrt(speed2), p.pos[0], p.pos[2],
                    p.health);
        }
    }
}

// ---------------------------------------------------------------- tick --

void Pedestrians::Step(const float eye[3], const std::vector<PedVehicle>& cars, const PedPlayer& player, float push[2])
{
    push[0] = push[1] = 0;
    if (!active_) return;
    ++tick_;
    if (alarm_ > 0) --alarm_;
    if (tick_ % 6 == 0) {  // 0x4da150, as traffic.cpp
        if (haveEye_) {
            motion_[0] = (eye[0] - lastEye_[0]) * 20.0f, motion_[1] = (eye[2] - lastEye_[1]) * 20.0f;
            eyeSpeed_ = std::sqrt(Length2(motion_[0], motion_[1]));
            Unit(motion_);
        }
        lastEye_[0] = eye[0], lastEye_[1] = eye[2];
        haveEye_ = true;
    }
    bool gone = false;
    for (size_t k = people.size(); k-- > 0;) {
        const Pedestrian& p = people[k];
        if (p.script.actor >= 0) continue;  // his trigger's (characters.cpp)
        // officers: beyond 200 m (+0x414; 0x439d10 for those on foot, the
        // crew's swap 0x43a3c0 for a car's: a stand-in), or back in the car
        const float out = p.officer ? 200.0f : kOut - 1.0f;
        const bool away = Length2(p.pos[0] - eye[0], p.pos[2] - eye[2]) > out * out || p.car == -2;
        if (!away && p.pos[1] > -60.0f && (p.state != Pedestrian::State::Dead || p.ticks <= kDeadTicks)) continue;
        people.erase(people.begin() + std::ptrdiff_t(k));
        ++removed;
        gone = true;
    }
    Place(eye, cars, player);
    Neighbours(player, !gone && tick_ % 21 != 0);  // (gone: the indices moved)
    if (tick_ % 22 == 0) Choose(player);

    std::vector<float> wishes(people.size() * 2);
    for (size_t i = 0; i < people.size(); ++i) {
        Pedestrian& p = people[i];
        p.before[0] = p.pos[0], p.before[1] = p.pos[1], p.before[2] = p.pos[2], p.before[3] = p.heading;
        if (p.state != Pedestrian::State::Walk) continue;
        if (p.officer) OfficerWish(p, cars, player, &wishes[2 * i]);
        else if (p.script.actor >= 0 || p.special) ScriptedWish(p, cars, player, &wishes[2 * i]);
        else Wish(p, cars, player, &wishes[2 * i]);
    }
    for (size_t i = 0; i < people.size(); ++i) {
        Pedestrian& p = people[i];
        ++p.ticks;
        auto done = [&p] { return !p.body.clip.clip || p.body.t >= p.body.clip.clip->duration; };
        switch (p.state) {
        case Pedestrian::State::Walk:
            if (p.busy > 0 || p.crouched) {
                // a whole-body action or the crouch (0x4c2a90 clears the
                // asked velocity): no steps (the clips' root motion is not
                // applied here)
                if (p.busy > 0) --p.busy;
                p.speed = p.accel[0] = p.accel[1] = 0;
            } else {
                Move(p, &wishes[2 * i]);
            }
            if (p.facing) p.heading = p.face, p.facing = false;
            break;
        case Pedestrian::State::Thrown:
            for (int k = 0; k < 3; k += 2) p.pos[k] += p.velocity[k] * kTick;
            break;
        case Pedestrian::State::Down:
            if (!done()) break;
            p.state = Pedestrian::State::GetUp;
            Play(p, kActFallUp, "Die_Fall_Get_Up");
            break;
        case Pedestrian::State::GetUp:
            if (done()) p.state = Pedestrian::State::Walk, p.speed = 0, p.ticks = 0;
            break;
        case Pedestrian::State::Dead: break;
        }
        if (p.state != Pedestrian::State::Dead) Collide(p, cars);
        float height;
        if (p.velocity[1] <= 0 && Ground(p, height)) {
            p.pos[1] = height;
            p.velocity[1] = 0;
            if (p.state == Pedestrian::State::Thrown) {
                if (p.health <= 1e-5f) {
                    Die(p, kActFall);
                } else {
                    p.state = Pedestrian::State::Down;
                    Play(p, kActFall, "Die_Fall");
                }
            }
        } else {
            p.velocity[1] -= 0.125f;  // 0x4c4c40
            p.pos[1] += p.velocity[1] * kTick;
        }
        for (Pedestrian::Play* c : { &p.body, &p.hit }) {
            if (!c->clip.clip) continue;
            c->t += kTick;
            const float d = c->clip.clip->duration;
            if ((c->flags & kAnimRepeat) && d > 0) {
                const float loop = c->flags & kAnimPingPong ? 2 * d : d;
                if (c->t >= loop) c->t = std::fmod(c->t, loop);
            } else if (c->t >= d && c == &p.hit) {
                c->clip.clip = nullptr;
            }
        }
        p.fade = std::min(1.0f, p.fade + kTick / kFade);
        GunTick(p);
        // 0x4c9d60: who stands closer than 0.8 m moves the player aside
        const float d[3] = { p.pos[0] - player.pos[0], p.pos[1] - player.pos[1], p.pos[2] - player.pos[2] };
        const float l2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (player.onFoot && p.state != Pedestrian::State::Dead && l2 < 0.64f && l2 > 1e-5f) {
            const float l = std::sqrt(l2), k = (0.8f - l) / l;
            push[0] -= d[0] * k, push[1] -= d[2] * k;
        }
    }
    Truncate(push, 0.0416666679f);
}

void Pedestrians::Shot(const float from[3])
{
    for (Pedestrian& p : people) {
        const float d[3] = { p.pos[0] - from[0], p.pos[1] - from[1], p.pos[2] - from[2] };
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 1024.0f) p.alert = true;
    }
}

void Pedestrians::Alarm(const float at[3])
{
    alarm_ = kAlarmTicks;
    for (int k = 0; k < 3; ++k) alarmAt_[k] = at[k];
}

// 0x529730, the same body as a driver's.
int Pedestrians::OnRay(const float from[3], const float dir[3], float& distance) const
{
    return OnRayBut(from, dir, distance, -1);
}

int Pedestrians::OnRayBut(const float from[3], const float dir[3], float& distance, int shooter) const
{
    int who = -1;
    for (size_t i = 0; i < people.size(); ++i) {
        const Pedestrian& p = people[i];
        if (p.state == Pedestrian::State::Dead || int(i) == shooter) continue;
        const float at[3] = { p.pos[0], p.pos[1] + kCentre, p.pos[2] };
        const float t = (at[0] - from[0]) * dir[0] + (at[1] - from[1]) * dir[1] + (at[2] - from[2]) * dir[2];
        if (t < 0 || (who >= 0 && t >= distance)) continue;
        const float x = from[0] + dir[0] * t - at[0], y = from[1] + dir[1] * t - at[1], z = from[2] + dir[2] * t - at[2];
        const float off = Length2(x, z);
        const bool head = t < 30.0f && y > 0.45f && y < 0.7f && off < 0.0225f;
        if (!head && (y < -1.0f || y > 0.5f || off > 0.09f)) continue;
        who = int(i);
        distance = t;
    }
    return who;
}

// 0x4c1d20
void Pedestrians::Hurt(int i, float damage, const float from[3])
{
    if (i < 0 || size_t(i) >= people.size() || damage == 0) return;
    Pedestrian& p = people[size_t(i)];
    if (p.state == Pedestrian::State::Dead) return;
    // category 1 x 0.5 (0x78e864), 2..11 x 0.6 (0x78e8e4), the civilians (12)
    // x 1; with +0x183c a tenth of the whole instead (0x4c1dde: section 137);
    // then the vulnerability (+0x1838)
    damage *= p.script.tough ? 0.1f : p.category == 1 ? 0.5f : p.category >= 2 && p.category <= 11 ? 0.6f : 1.0f;
    damage *= p.script.vulnerability;
    if (damage == 0) return;
    p.health -= damage;
    if (p.health > 1e-5f) {
        const AnimLookup::Entry* e = lookup_->Find("male", "Default", "Default", "Default", "Shot");
        if (e && p.hit.clip.Bind(bank_->Find(e->clip), file_->skeletons[SkeletonOf(p)])) p.hit.t = 0;
        if (log) log("People: one is hit at (%.1f %.1f), health %.2f", p.pos[0], p.pos[2], p.health);
        return;
    }
    const float d[3] = { from[0] - p.pos[0], from[1] - p.pos[1] - kCentre, from[2] - p.pos[2] };
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    const int pick = int(l * 1000.0f) & 15;  // (the number behind & 15 is not known: stand-in)
    const bool faced = l < 10.0f && (d[0] * std::sin(p.heading) + d[2] * std::cos(p.heading)) > 0.7f * l;
    Die(p, faced ? kActDieBack : pick < 5 ? kActDieLeft : pick < 10 ? kActDieRight : kActDie);
}

void Pedestrians::Die(Pedestrian& p, int action)
{
    p.health = 0;
    p.state = Pedestrian::State::Dead;
    p.ticks = 0;
    p.speed = 0;
    const char* name = action == kActFall ? "Die_Fall" : action == kActDieBack ? "Die_Backwards" : action == kActDieLeft ? "Die_Left"
                       : action == kActDieRight ? "Die_Right" : "Die";
    if (!Play(p, action, name, "Dead")) Play(p, kActDie, "Die", "Dead");
    if (log) log("People: one dies at (%.1f %.1f), clip %s", p.pos[0], p.pos[2], p.body.clip.clip ? p.body.clip.clip->name.c_str() : "-");
}

void Pedestrians::Say(Pedestrian& p, int what, const char* text)
{
    if (p.logged == what || !log || ++logged_ > 80) return;
    p.logged = what;
    log("People: one %s at (%.1f %.1f)", text, p.pos[0], p.pos[2]);
}

// ---------------------------------------------------------------- poses --

size_t Pedestrians::SkeletonOf(const Pedestrian& p) const
{
    return std::min(size_t(std::max(0, int(Character(p).skeleton))), file_->skeletons.size() - 1);
}

// The overlay and the shoot layer, each tick (onfoot.cpp GunTick's part
// for them: the fades 0.1 s (kOverFade), the arm up in 0.05 s).
void Pedestrians::GunTick(Pedestrian& p)
{
    const float overFade = 0.1f;
    if (p.drawStep) {
        p.over.t += kTick;
        if (!p.over.clip.clip || p.over.t >= p.over.clip.clip->duration) {
            if (p.drawStep == 1 && PlayOver(p, "PullOut")) {
                p.drawStep = 2;
                p.body.action = -1;  // the stance with the gun (Play again)
            } else {
                p.drawStep = 0;
                if (p.body.action == kActIdleP) p.body.action = -1;
            }
        }
    }
    if (p.armTicks && ++p.armTicks > 0xf0) p.armTicks = 0;  // 0x4be4b0
    if (p.drawStep || p.state == Pedestrian::State::Dead || p.busy || p.crouched) p.armTicks = 0;
    p.aimWeight += std::max(-kTick / overFade, std::min(kTick / 0.05f, (p.armTicks ? 1.0f : 0.0f) - p.aimWeight));
    p.recoil += kTick / (p.gun >= 0 && GunInfo(p.gun).carry != 3 ? 0.5f : 0.297f);  // the shoot clips' lengths
    p.overWeight += std::max(-kTick / overFade, std::min(kTick / overFade, (p.drawStep ? 1.0f : 0.0f) - p.overWeight));
}

// OnFoot::Carry's names for the gun in hand (GunType +0x18).
const char* Pedestrians::Carry(const Pedestrian& p)
{
    if (!p.gunOut || p.gun < 0 || p.drawStep == 1) return "Default";
    switch (GunInfo(p.gun).carry) {
    case 3: return "Single_Right";
    case 5: return "TwoHander";
    case 6: return "Rifle";
    case 8: return "GLauncher";
    default: return "Default";
    }
}

// An overlay clip of the gun's carry (ReachIn / PullOut, or _TwoHander).
bool Pedestrians::PlayOver(Pedestrian& p, const char* name)
{
    const Skeleton& s = file_->skeletons[SkeletonOf(p)];
    const bool two = p.gun >= 0 && GunInfo(p.gun).carry != 3;
    const char* carry = p.gun < 0 ? "Default" : two ? "TwoHander" : "Single_Right";
    const std::string full = std::string(name) + (two ? "_TwoHander" : "");
    const AnimLookup::Entry* e = lookup_->Find("male", "Default", "Default", carry, full);
    Pedestrian::Play n;
    if (!e || !n.clip.Bind(bank_->Find(e->clip), s)) return false;
    n.flags = e->flags;
    p.over = n;
    return true;
}

int Pedestrians::GunModel(const Pedestrian& p) const
{
    // in hand once pulled out (the player's: gun set when the reach ends)
    return p.gunOut && p.gun >= 0 && p.drawStep != 1 && p.state != Pedestrian::State::Dead ? GunInfo(p.gun).model : -1;
}

void Pedestrians::GunWorld(const Pedestrian& p, const float world[16], const std::vector<float>& skin, float out[16]) const
{
    const CharacterData::Hand& hand = Character(p).hands[1];
    if (hand.bone < 0 || size_t(hand.bone + 1) * 16 > skin.size()) {
        memcpy(out, world, 16 * sizeof(float));
        return;
    }
    float m[16];  // (Mul here does not take out as an input)
    Mul(hand.matrix, &skin[size_t(hand.bone) * 16], m);
    Mul(m, world, out);
}

// The character's own skeleton's line first, then the male one's (0x4ba530).
bool Pedestrians::Play(Pedestrian& p, int action, const char* name, const char* condition)
{
    if (p.body.action == action) return true;
    const Skeleton& s = file_->skeletons[SkeletonOf(p)];
    const AnimLookup::Entry* e = nullptr;
    // the gun in hand: its carry's line (section 130; the lookup falls back
    // to Default's)
    const char* carry = Carry(p);
    if (s.name.compare(0, 6, "female") == 0) e = lookup_->Find("female", condition, "Default", carry, name);
    if (!e) e = lookup_->Find("male", condition, "Default", carry, name);
    Pedestrian::Play n;
    if (!e || !n.clip.Bind(bank_->Find(e->clip), s)) return false;
    n.flags = e->flags;
    n.action = action;
    p.from = p.body;
    p.fade = p.body.clip.clip ? 0.0f : 1.0f;
    p.body = n;
    return true;
}

bool Pedestrians::Sample(const Pedestrian::Play& p, const Skeleton& s, Pose& pose) const
{
    if (!p.clip.clip) return false;
    RestPose(s, pose);
    const float d = p.clip.clip->duration, t = std::min(p.t > d && (p.flags & kAnimPingPong) ? 2 * d - p.t : p.t, d);
    SamplePose(p.clip, p.flags & kAnimReverse ? d - t : t, pose);
    return true;
}

bool Pedestrians::Draw(const Pedestrian& p, float f, float world[16], std::vector<float>& skin) const
{
    const Skeleton& s = file_->skeletons[SkeletonOf(p)];
    Pose pose, old;
    if (s.bones.size() > size_t(kMaxBones) || !Sample(p.body, s, pose)) return false;
    if (p.fade < 1.0f && Sample(p.from, s, old)) {
        BlendPose(s, old, pose, p.fade * p.fade * (3.0f - 2.0f * p.fade));
        pose = old;
    }
    if (p.hit.clip.clip) AddPose(p.hit.clip, p.hit.t, 1.0f, pose);
    if (p.state != Pedestrian::State::Dead) {
        // section 130: the draw's overlay, then the shoot layer (as
        // OnFoot::FullPose; level: the facing is the barrel's way, so the
        // _ahead clip alone)
        if (p.over.clip.clip && p.overWeight > 0) {
            Pose q = pose;
            const float d = p.over.clip.clip->duration, t = std::min(p.over.t, d);
            SamplePose(p.over.clip, p.over.flags & kAnimReverse ? d - t : t, q);
            BlendPose(s, pose, q, p.overWeight, &p.over.clip, false);
        }
        ClipBinding ahead;
        const bool two = p.gun >= 0 && GunInfo(p.gun).carry != 3;
        if (p.gunOut && p.aimWeight > 0 &&
            ahead.Bind(bank_->Find(two ? "male_two_handed_shoot_forwards_ahead" : "male_pistol_shoot_forwards_ahead"), s)) {
            Pose q = pose;
            SamplePose(ahead, std::min(p.recoil, 1.0f) * ahead.clip->duration, q);
            BlendPose(s, pose, q, p.aimWeight, &ahead, false);
        }
    }
    float bones[kMaxBones * 16];
    PoseMatrices(s, pose, bones);
    const float turn = std::remainder(p.heading - p.before[3], 6.28318531f);
    const float h = p.before[3] + turn * f, c = std::cos(h), n = std::sin(h);
    const float m[16] = { c, 0, -n, 0, 0, 1, 0, 0, n, 0, c, 0, p.before[0] + (p.pos[0] - p.before[0]) * f,
                          p.before[1] + (p.pos[1] - p.before[1]) * f, p.before[2] + (p.pos[2] - p.before[2]) * f, 1 };
    memcpy(world, m, sizeof(m));
    skin.resize(s.bones.size() * 16);
    for (size_t b = 0; b < s.bones.size(); ++b) Mul(&s.bindInverse[b * 16], bones + b * 16, &skin[b * 16]);
    return true;
}
