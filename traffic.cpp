// The civilian traffic: see traffic.h.
#include "traffic.h"
#include "chase.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <string>

#include "damage.h"

namespace {

const float kPi = 3.14159265f;
const int kDrivers = 12;         // mgr +0x720 < 0xc (0x415210)
const int kThinkTicks = 30;      // the cursor +0x7814 runs 0..29
const float kThink = 0.25f;      // a driver's step: 30 ticks

// The hardest hit a car has taken, |J| squared in (kg m/s) squared.
const float kScares = 4.0e6f;     // 0x78f2f8: 2000
const float kStops = 2.5e7f;      // 0x78f2fc: 5000
const float kKills = 2.25e8f;     // 0x78f30c: 15000
const float kGunNear2 = 9.0f, kGunFar2 = 1600.0f, kGunScale = 0.000628535519f;  // 3 m, 40 m, 1 / 1591 (0x78f2f4)
const float kCurveLength = 30;   // [0x71be08]
const float kDoorGone = 0.3f;    // 0x78ea00: open as far, a door is not used

// 0x71b780: the models of Miami's traffic and their weights.
const struct { int id; float weight; } kMiami[] = {
    { 2, 1.0f },   { 6, 0.3f },   { 10, 0.6f },  { 22, 0.3f },  { 23, 0.4f },  { 24, 0.8f },
    { 31, 0.2f },  { 32, 0.8f },  { 33, 0.6f },  { 34, 0.3f },  { 35, 0.4f },  { 36, 0.3f },
    { 37, 0.3f },  { 38, 0.3f },  { 39, 0.4f },  { 40, 1.0f },  { 44, 0.2f },
};
// 0x71b330: heavy vehicles (slower, only on roads with two lanes each way).
const int kHeavy[] = { 0x0f, 0x13, 0x14, 0x18, 0x20, 0x24, 0x27, 0x36, 0x3a, 0x4c,
                       0x31, 0x3c, 0x40, 0x49, 0x56, 0x57, 0x58, 0x5f, 0x1e };
// 0x40bc90: these may steer up to 1.8.
const int kWideSteer[] = { 0x24, 0x27, 0x3a, 0x3c, 0x49, 0x4c };

float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
float Wrap(float a)
{
    while (a > kPi) a -= 2 * kPi;
    while (a < -kPi) a += 2 * kPi;
    return a;
}
float Dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

void Mul(const float* a, const float* b, float* out)
{
    for (int r = 0; r < 4; ++r)
        for (int k = 0; k < 4; ++k)
            out[r * 4 + k] = a[r * 4] * b[k] + a[r * 4 + 1] * b[4 + k] + a[r * 4 + 2] * b[8 + k] + a[r * 4 + 3] * b[12 + k];
}

// The smallest horizontal distance between the lines two cars cover, from a
// by da and from b by db (0x529ef0).
float SegmentDistance(const float a[3], const float da[3], const float b[3], const float db[3])
{
    const float wx = a[0] - b[0], wz = a[2] - b[2];
    const float A = da[0] * da[0] + da[2] * da[2], C = db[0] * db[0] + db[2] * db[2];
    const float B = da[0] * db[0] + da[2] * db[2], D = da[0] * wx + da[2] * wz, E = db[0] * wx + db[2] * wz;
    float best = 1e30f;
    auto test = [&](float s, float t) {
        s = Clamp(s, 0, 1), t = Clamp(t, 0, 1);
        const float x = wx + da[0] * s - db[0] * t, z = wz + da[2] * s - db[2] * t;
        best = std::min(best, x * x + z * z);
    };
    const float det = A * C - B * B;
    if (det > 1e-5f) {
        const float s = (B * E - C * D) / det, t = (A * E - B * D) / det;
        if (s > 0 && s < 1 && t > 0 && t < 1) test(s, t);
    }
    test(0, C > 1e-5f ? E / C : 0), test(1, C > 1e-5f ? (E + B) / C : 0);
    test(A > 1e-5f ? -D / A : 0, 0), test(A > 1e-5f ? (B - D) / A : 0, 1);
    return std::sqrt(best);
}

}  // namespace

bool TrafficDensity::Load(const std::vector<uint8_t>& d)
{
    *this = TrafficDensity();
    auto u32 = [&](size_t o) { uint32_t v = 0; if (o + 4 <= d.size()) memcpy(&v, &d[o], 4); return v; };
    auto f32 = [&](size_t o) { float v = 0; if (o + 4 <= d.size()) memcpy(&v, &d[o], 4); return v; };
    if (d.size() < 16 || memcmp(d.data(), "CHNK", 4) != 0) return false;
    const uint32_t n = u32(8);
    for (uint32_t k = 0; k < n; ++k) {
        const size_t e = 16 + size_t(k) * 16;
        if (e + 16 > d.size()) return false;
        if (memcmp(&d[e], "EMMS", 4) != 0) continue;
        const size_t o = u32(e + 4);
        if (o + 0x28 > d.size()) return false;
        active = d[o + 0x14] != 0;
        moving = int(std::min<uint32_t>(u32(o + 0x18), kDrivers));
        parked = int(std::min<uint32_t>(u32(o + 0x1c), kDrivers));  // 0x4102f7
        Range(f32(o + 0x20), f32(o + 0x24));
        return in > 0;
    }
    return false;
}

void TrafficDensity::Range(float i, float o)
{
    out = std::min(o, 180.0f);
    in = std::min(i, out - 9.6f);
}

void TrafficRandom::Seed(uint32_t s)
{
    for (uint32_t& x : v) {
        s = s * 1664525u + 1013904223u;
        x = s ^ (s >> 15);
    }
    at = 0;
}

uint32_t TrafficRandom::Next()
{
    at = at ? at - 1 : 16;
    v[at] += v[(at + 5) % 17];
    return v[at];
}

// ------------------------------------------------------------ the car --

float TrafficCar::Speed() const { return Dot3(world.body.vel, world.body.matrix[2]); }

int TrafficCar::DrawPartOfRecord(int record) const
{
    const int part = world.damage.recordPart[record];
    for (size_t i = 0; i < model->data->bodyParts.size(); ++i)
        if (model->data->bodyParts[i] == part) return int(i);
    return -1;
}

// The parts' places for the draw, as the player's car's (main.cpp StepCar).
void TrafficCar::Place(float f)
{
    const VehicleData& v = *model->data;
    for (size_t i = 0; i < v.bodyParts.size(); ++i)
        if (!door.Local(v, v.bodyParts[i], &local[i * 16])) door2.Local(v, v.bodyParts[i], &local[i * 16]);
    const size_t wheel0 = v.body.size(), rim0 = v.rim >= 0 ? wheel0 + v.wheels.size() : 0;
    float body[16];
    BlendBodyMatrix(&world.car.OF(0xac0), &world.body.matrix[0][0], f, body);
    const WheelVisuals vis = WheelVisuals::Blend(world.wheelPrev, world.wheelVis, f);
    for (size_t w = 0; w < v.wheels.size(); ++w) {
        const VehicleWheel& wh = v.wheels[w];
        const size_t part = wheel0 + w, rim = rim0 ? rim0 + w : 0;
        if (wh.slot < 0 || wh.slot > 5) continue;
        const bool front = wh.slot == 0 || wh.slot == 2;
        const float spin = front ? vis.spinFront : vis.spinRear, steer = front ? vis.steer : 0.0f;
        const float lift = WheelLift(model->table, model->cls, vis.compression[wh.slot]);
        const bool burst = world.tyres.burst[wh.slot] && rim, gone = world.tyres.gone[wh.slot] != 0;
        VehicleWheelLocal(wh, *model->package, spin, steer, lift, &local[part * 16]);
        hidden[part] = burst || gone;
        if (rim) {
            VehicleRimLocal(wh, spin, steer, lift, &local[rim * 16]);
            hidden[rim] = !burst || gone;
        }
    }
    // the light bar (0x4fd7f0): drawn with the body's matrix (part +0x1c =
    // -1) while on (record +8), with the alpha of 0x4f74a0 from the phase:
    // 0x50 / 0x51 rise from 0 to 1 and fall, 0x52 / 0x53 the other way
    for (size_t b = 0; b < v.beacons.size() && model->beacon0 + b < hidden.size(); ++b) {
        const size_t part = model->beacon0 + b;
        hidden[part] = !lights;
        const int id = v.beacons[b].first;
        glow[part] = id <= 0x51 ? (flash > 1.0f ? 2.0f - flash : flash) : (flash > 1.0f ? flash - 1.0f : 1.0f - flash);
    }
    memcpy(drawn, body, sizeof(drawn));
    for (size_t i = 0; i * 16 < local.size(); ++i) Mul(&local[i * 16], body, &worlds[i * 16]);
    for (const CarWorld::LooseWheel& lw : world.looseWheels) {
        const size_t part = wheel0 + size_t(lw.wheel);
        Mul(lw.drawRel, &lw.body.matrix[0][0], &worlds[part * 16]);
        hidden[part] = 0;
    }
    for (size_t k = 0; k < world.damage.records.size(); ++k) {
        const int dp = DrawPartOfRecord(int(k));
        if (dp < 0) continue;
        dent[size_t(dp)] = VehicleDent(v.parts[size_t(world.damage.recordPart[k])], world.damage.records[k]);
        if (panel[k * 17 + 16] == 0) continue;
        if (const RigidBody* b = world.group.BodyOfRecord(int(k))) Mul(&panel[k * 17], &b->matrix[0][0], &worlds[size_t(dp) * 16]);
    }
}

// --------------------------------------------------------- the manager --

void Traffic::Clear()
{
    cars.clear();
    left.clear();
    models_.clear();
    recent_.clear();
    reserved_.clear();
    bounds_.clear();
    roads_ = RoadNetwork();
    active_ = haveEye_ = false;
    tick_ = cursor_ = made = removed = hits = gotOut = logged_ = 0;
    chaseTick_ = chaseTurn_ = 0;
    eyeSpeed_ = 0;
}

bool Traffic::Init(const RoadNetwork& roads, const std::vector<VehicleData>& vehicles, const std::vector<int>& packages,
                   const std::vector<MdpcPackage>& all, const TrafficDensity& density,
                   const std::function<bool(int, float[kHandlingKeys])>& handling, uint32_t seed)
{
    Clear();
    roads_ = roads;
    density_ = density;
    random_.Seed(seed);
    if (!roads_.Ready() || !density.active) return false;
    auto build = [&](const VehicleData& v, int package, float weight) {
        auto t = std::make_unique<TrafficModel>();
        if (!handling(v.id, t->table)) return false;
        t->data = &v;
        t->package = &all[size_t(package)];
        t->cls = HandlingClass(v.id);
        t->offset = WheelOffset(t->table, t->cls);
        t->lift = RestCompression(t->table) + t->offset;
        t->weight = weight;
        t->drive = DriveKindOf(v.id);
        for (int h : kHeavy) t->heavy = t->heavy || h == v.id;
        const float* size = v.collision[0].size;  // PDL z-up: x, along the car, up
        t->half[0] = size[0], t->half[1] = size[2], t->half[2] = size[1];
        t->radius = std::sqrt(Dot3(size, size));
        for (int c = 0; c < 8; ++c) {
            uint32_t rgba;
            memcpy(&rgba, &t->table[142 + c], 4);
            for (int j = 0; j < 4; ++j) t->colour[c][j] = float((rgba >> (24 - 8 * j)) & 0xff) * 0.00392156886f;
        }
        t->drawParts = v.body;
        for (const VehicleWheel& w : v.wheels) t->drawParts.push_back(w.model);
        if (v.rim >= 0) t->drawParts.insert(t->drawParts.end(), v.wheels.size(), v.rim);
        t->beacon0 = t->drawParts.size();
        for (const auto& b : v.beacons) t->drawParts.push_back(b.second);
        models_.push_back(std::move(t));
        return true;
    };
    // the motorbikes (31, 44: class 0x115, physics of their own in the
    // game) are not decoded
    auto usable = [&](size_t k) { return packages[k] >= 0 && !vehicles[k].collision.empty() && !vehicles[k].wheels.empty(); };
    const size_t known = std::min(vehicles.size(), packages.size());
    for (const auto& m : kMiami)
        for (size_t k = 0; k < known; ++k)
            if (vehicles[k].id == m.id && usable(k) && HandlingClass(m.id) != 0x115 && build(vehicles[k], packages[k], m.weight)) break;
    // the police model: loaded like the others, never picked (weight 0)
    if (policeId >= 0) {
        const size_t before = models_.size();
        for (size_t k = 0; k < known; ++k) {
            const VehicleData& v = vehicles[k];
            if (v.id != policeId || !usable(k)) continue;
            if (!build(v, packages[k], 0)) break;
            if (log) {
                std::string bar;
                for (const auto& b : v.beacons) {
                    char one[40];
                    snprintf(one, sizeof(one), " 0x%x (model %d)", b.first, b.second);
                    bar += one;
                }
                log("Traffic: police model %d, light bar:%s", v.id, bar.empty() ? " none" : bar.c_str());
            }
            break;
        }
        if (models_.size() == before && log) {
            std::string ids;
            for (size_t k = 0; k < vehicles.size(); ++k) {
                ids += " " + std::to_string(vehicles[k].id);
                if (vehicles[k].id == policeId)
                    ids += " (package " + std::to_string(k < packages.size() ? packages[k] : -2) + ", " +
                           std::to_string(vehicles[k].collision.size()) + " shapes, " + std::to_string(vehicles[k].wheels.size()) + " wheels)";
            }
            log("Traffic: the police model %d is not in this city (or has no handling); the city's vehicles:%s",
                policeId, ids.c_str());
        }
    }
    // the mission's own vehicles (section 138), never picked either; cars only
    for (int id : extraModels) {
        for (size_t k = 0; k < known && !HasModel(id); ++k)
            if (vehicles[k].id == id && usable(k) && HandlingClass(id) == 0x11b) build(vehicles[k], packages[k], 0);
    }
    reserved_.assign(roads_.refs.size(), 0);
    for (size_t r = 0; r < roads_.entries.size(); ++r) {
        Bound b = { { 0, 0 }, -1 };
        const RoadNetwork::Entry& e = roads_.entries[r];
        const std::vector<int>& any = !e.forward.empty() ? e.forward : !e.back.empty() ? e.back : e.parking;
        if (!any.empty()) {
            const RoadPoint m = roads_.RefPoint(any[0], 0.5f);
            b.centre[0] = m.pos[0], b.centre[1] = m.pos[2];
            b.radius = roads_.roads[r].length * 0.5f + 1.0f;
        }
        bounds_.push_back(b);
    }
    active_ = !models_.empty();
    return active_;
}

// ---------------------------------------------------------- placement --

void Traffic::Around(const float eye[3], std::vector<Candidate>& out) const
{
    for (size_t r = 0; r < bounds_.size(); ++r) {
        const float dx = bounds_[r].centre[0] - eye[0], dz = bounds_[r].centre[1] - eye[2];
        const float reach = density_.in + bounds_[r].radius;
        if (bounds_[r].radius < 0 || dx * dx + dz * dz > reach * reach) continue;
        const RoadNetwork::Entry& e = roads_.entries[r];
        const int ref = !e.forward.empty() ? e.forward[0] : !e.back.empty() ? e.back[0] : e.parking[0];
        const int n = std::max(2, int(roads_.roads[r].length / 4.0f));
        float from = -1;
        for (int i = 0; i <= n; ++i) {
            const float t = float(i) / float(n);
            const RoadPoint p = roads_.RefPoint(ref, t);
            const float x = p.pos[0] - eye[0], z = p.pos[2] - eye[2];
            const bool in = x * x + z * z < density_.in * density_.in;
            if (in && from < 0) from = t;
            if (from >= 0 && (!in || i == n)) {
                out.push_back({ int(r), from, t - from, { 0, 0 } });
                from = -1;
            }
        }
    }
}

void Traffic::Crossings(const float eye[3], std::vector<Candidate>& out) const
{
    for (size_t r = 0; r < bounds_.size() && out.size() < 128; ++r) {
        const float dx = bounds_[r].centre[0] - eye[0], dz = bounds_[r].centre[1] - eye[2];
        const float reach = density_.in + bounds_[r].radius, d = std::sqrt(dx * dx + dz * dz);
        if (bounds_[r].radius < 0 || d > reach || d + bounds_[r].radius < density_.in) continue;
        const RoadNetwork::Entry& e = roads_.entries[r];
        const int ref = !e.forward.empty() ? e.forward[0] : !e.back.empty() ? e.back[0] : e.parking[0];
        auto side = [&](float t, float dir[2]) {
            const RoadPoint p = roads_.RefPoint(ref, t);
            dir[0] = p.pos[0] - eye[0], dir[1] = p.pos[2] - eye[2];
            const float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1]);
            if (l > 0) dir[0] /= l, dir[1] /= l;
            return l - density_.in;
        };
        const int n = std::max(2, int(roads_.roads[r].length / 8.0f));
        float dir[2], before = side(0, dir);
        for (int i = 1; i <= n; ++i) {
            const float now = side(float(i) / float(n), dir);
            if ((before < 0) != (now < 0)) {
                float lo = float(i - 1) / float(n), hi = float(i) / float(n);
                for (int k = 0; k < 10; ++k) {
                    const float mid = 0.5f * (lo + hi);
                    if ((side(mid, dir) < 0) == (before < 0)) lo = mid;
                    else hi = mid;
                }
                Candidate c = { int(r), hi, 0, { 0, 0 } };
                side(hi, c.dir);
                out.push_back(c);
            }
            before = now;
        }
    }
}

// 0x443ff0 (later) / 0x4443a0 (the first cars): the crossings weighted by
// their lanes; while the camera moves faster than 1 m/s only those within
// 45 degrees of its motion.
const Traffic::Candidate* Traffic::Choose(const std::vector<Candidate>& list, bool parking, bool first)
{
    if (list.empty()) return nullptr;
    if (first) return &list[size_t(random_.Below(int(list.size())))];
    std::vector<float> w;
    float sum = 0;
    for (const Candidate& c : list) {
        const RoadNetwork::Entry& e = roads_.entries[size_t(c.road)];
        const bool ahead = eyeSpeed_ <= 1.0f || c.dir[0] * motion_[0] + c.dir[1] * motion_[1] > 0.707106769f;
        w.push_back(!ahead ? 0.0f : float(parking ? e.parking.size() : e.forward.size() + e.back.size()));
        sum += w.back();
    }
    if (!(sum > 0)) return nullptr;
    float x = random_.Float() * sum;
    for (size_t k = 0; k < list.size(); ++k) {
        x -= w[k];
        if (x < 0) return &list[k];
    }
    return nullptr;
}

// 0x416fa0: by weight, less for a model that is on the road already or was
// made recently (the k-th latest of 11 counts k / 11).
int Traffic::PickModel(bool parked)
{
    std::vector<float> w;
    float sum = 0;
    for (size_t m = 0; m < models_.size(); ++m) {
        float x = models_[m]->weight;
        if (parked && models_[m]->heavy) x = 0;
        if (!cars.empty()) {
            int same = 0;
            for (const auto& c : cars) same += c->modelIndex == int(m);
            x *= 1.0f - float(same) / float(cars.size());
        }
        for (size_t k = 0; k < recent_.size() && k < 11; ++k)
            if (recent_[k] == int(m)) {
                x *= float(k) / 11.0f;
                break;
            }
        w.push_back(x);
        sum += x;
    }
    if (!(sum > 0)) return random_.Below(int(models_.size()));
    float x = random_.Float() * sum;
    for (size_t m = 0; m < w.size(); ++m) {
        x -= w[m];
        if (x < 0) return int(m);
    }
    return int(w.size()) - 1;
}

// 0x52a790: nobody within the radii of the way the new car covers in the
// next seconds.
bool Traffic::Clear(const float pos[3], const float dir[3], float speed, float radius, float seconds,
                    const TrafficPlayer& player)
{
    const float way[3] = { dir[0] * speed * seconds, 0, dir[2] * speed * seconds };
    auto free = [&](const float at[3], const float vel[3], float r) {
        if (std::fabs(at[1] - pos[1]) > 8.0f) return true;  // another level (stand-in)
        const float theirs[3] = { vel[0] * seconds, 0, vel[2] * seconds };
        return SegmentDistance(pos, way, at, theirs) >= radius + r;
    };
    for (const auto& c : cars)
        if (!free(c->world.body.pos, c->world.body.vel, c->model->radius)) return false;
    if (player.car && player.car->vehicle && !player.car->shapes.empty()) {
        const float* s = player.car->shapes[0].size;
        if (!free(player.car->body.pos, player.car->body.vel, std::sqrt(Dot3(s, s)))) return false;
    }
    return !player.onFoot || free(player.foot, player.footVel, 1.0f);
}

bool Traffic::Space(const float pos[3], float radius, const TrafficPlayer& player) const
{
    const float y = pos[1] + 0.5f;
    // a box (centre, the axes' rows, half sizes) against the disc
    auto touches = [&](const float centre[3], const float side[3], const float front[3], const float half[3]) {
        if (std::fabs(y - centre[1]) > half[1] + 0.025f) return false;  // 0.05 m thick
        const float d[2] = { pos[0] - centre[0], pos[2] - centre[2] };
        const float sl = std::sqrt(side[0] * side[0] + side[2] * side[2]), fl = std::sqrt(front[0] * front[0] + front[2] * front[2]);
        const float a = sl > 0 ? (d[0] * side[0] + d[1] * side[2]) / sl : 0, b = fl > 0 ? (d[0] * front[0] + d[1] * front[2]) / fl : 0;
        const float ea = std::max(std::fabs(a) - half[0], 0.0f), eb = std::max(std::fabs(b) - half[2], 0.0f);
        return ea * ea + eb * eb < radius * radius;
    };
    for (const auto& c : cars) {
        const auto& m = c->world.body.matrix;
        if (touches(c->world.body.pos, m[0], m[2], c->model->half)) return false;
    }
    if (player.car && player.car->vehicle && !player.car->shapes.empty()) {
        const auto& m = player.car->body.matrix;
        if (touches(player.car->body.pos, m[0], m[2], player.car->shapes[0].size)) return false;
    }
    if (player.onFoot) {
        const float x = player.foot[0] - pos[0], z = player.foot[2] - pos[2];
        if (std::fabs(player.foot[1] + 0.9f - y) < 0.95f && x * x + z * z < (radius + 0.4f) * (radius + 0.4f)) return false;
    }
    return true;
}

TrafficCar* Traffic::Spawn(int index, const float pos[3], const float dir[3], float speed)
{
    const TrafficModel& m = *models_[size_t(index)];
    // the ground under the place, road surface or bridge
    const float start[3] = { pos[0], pos[1] + 3.0f, pos[2] }, down[3] = { 0, -1, 0 };
    CollisionWorld::Hit hit;
    const float height = collision && collision->Cast(ground, start, down, 8.0f, hit) ? start[1] - hit.distance : pos[1];
    const float heading = std::atan2(dir[0], dir[2]), pose[4] = { pos[0], height, pos[2], heading };
    float body[16], up = 0;
    std::vector<float> wheels;
    VehicleCreationPose(*m.data, *m.package, pose, height, m.lift, body, wheels, up);

    auto car = std::make_unique<TrafficCar>();
    TrafficCar* c = car.get();
    c->serial = ++serial_;
    c->model = &m;
    c->modelIndex = index;
    c->colour = int(random_.Next() & 7);  // 0x50b000
    c->world.collision = collision;
    c->world.ground = ground;
    c->world.props = props;
    const float at[3] = { body[12], body[13], body[14] };
    c->world.Init(*m.data, m.data->id, m.table, m.offset, at, heading);
    const float flat = std::sqrt(dir[0] * dir[0] + dir[2] * dir[2]);
    if (speed > 0 && flat > 0) {
        const float v[3] = { dir[0] / flat * speed, 0, dir[2] / flat * speed };
        c->world.body.SetVelocity(v);  // 0x4069b0: the body alone, the wheels start from rest
    }
    const size_t parts = m.drawParts.size();
    c->local.assign(parts * 16, 0.0f);
    for (size_t i = 0; i < parts; ++i)
        for (int k = 0; k < 4; ++k) c->local[i * 16 + size_t(k) * 5] = 1.0f;
    c->worlds = c->local;
    c->dent.assign(parts, 0.0f);
    c->hidden.assign(parts, 0);
    c->glow.assign(parts, 1.0f);
    c->panel.assign(c->world.damage.records.size() * 17, 0.0f);
    // the parts and wheels that come off, as the player's car's
    c->world.onPartBody = [c](const DamageRequest& q) {
        const int dp = c->DrawPartOfRecord(q.record);
        if (dp < 0) return;
        RigidBody placed;
        PanelBody(c->model->data->damage[size_t(q.record)], q.matrix, &c->world.body.matrix[0][0], c->world.body, placed);
        float inv[16], rel[16];
        InverseRows(&placed.matrix[0][0], false, inv);
        Mul(&c->local[size_t(dp) * 16], &c->world.body.matrix[0][0], rel);
        Mul(rel, inv, &c->panel[size_t(q.record) * 17]);
        c->panel[size_t(q.record) * 17 + 16] = 1.0f;
    };
    c->world.onWheelOff = [c](CarWorld::LooseWheel& lw) {
        float inv[16], drawn[16];
        InverseRows(&lw.body.matrix[0][0], false, inv);
        Mul(&c->local[(c->model->data->body.size() + size_t(lw.wheel)) * 16], &c->world.body.matrix[0][0], drawn);
        Mul(drawn, inv, lw.drawRel);
    };
    for (c->slot = 0;; ++c->slot) {
        bool used = false;
        for (const auto& o : cars) used = used || (!o->parked && !o->abandoned && o->slot == c->slot);
        if (!used) break;
    }
    recent_.insert(recent_.begin(), index);
    if (recent_.size() > 11) recent_.resize(11);
    cars.push_back(std::move(car));
    ++made;
    return c;
}

// Section 138: 0x47a310. With a pose (mode 0) the body stands as the file's
// state says (0x515b40: place and quaternion; the springs' lengths after them
// are not used, they settle at once); else upright on the ground (mode 1).
// No space test, as there.
TrafficCar* Traffic::AddScripted(const ScriptedCar& s)
{
    int model = -1;
    for (size_t m = 0; m < models_.size(); ++m)
        if (models_[m]->data->id == s.vehicle) model = int(m);
    if (!active_ || model < 0) return nullptr;
    RigidBody pose;
    float heading = s.heading;
    if (s.posed) {
        memcpy(pose.q, s.q, sizeof(pose.q));
        pose.UpdateDerived();
        heading = std::atan2(pose.R[2][0], pose.R[2][2]);
    }
    const float dir[3] = { std::sin(heading), 0, std::cos(heading) };
    TrafficCar* c = Spawn(model, s.pos, dir, 0);
    RigidBody& b = c->world.body;
    const float settled = b.pos[1];
    if (s.posed) {
        for (int k = 0; k < 3; ++k) b.pos[k] = s.pos[k];
        memcpy(b.q, s.q, sizeof(b.q));
        b.UpdateDerived();
        b.UpdateMatrix();
    }
    c->script = s.actor;
    c->parked = true;     // nobody drives it on the roads
    c->handbrake = true;  // (stand-in: what holds it in the game is not traced)
    c->colour = s.colour;
    memcpy(c->rgb, s.rgb, sizeof(c->rgb));
    if (log)
        log("Script vehicles: actor %d, vehicle %d (colour %d) made at (%.1f %.2f %.1f), heading %.2f, up %.3f%s; resting on the ground: %.2f",
            s.actor, s.vehicle, c->colour, b.pos[0], b.pos[1], b.pos[2], heading, b.matrix[1][1],
            s.posed ? ", as in the file" : ", upright", settled);
    return c;
}

bool Traffic::HasModel(int vehicle) const
{
    return std::any_of(models_.begin(), models_.end(), [&](const auto& m) { return m->data->id == vehicle; });
}

TrafficCar* Traffic::FindScripted(int actor) const
{
    for (const auto& c : cars)
        if (actor >= 0 && c->script == actor) return c.get();
    return nullptr;
}

void Traffic::RemoveScripted(int actor)
{
    for (size_t k = cars.size(); k-- > 0;)
        if (actor >= 0 && cars[k]->script == actor) {
            if (cars[k]->player) cars[k]->script = -1;  // not from under the player (stand-in)
            else Remove(k);
        }
}

bool Traffic::PlaceMoving(const float eye[3], const TrafficPlayer& player, bool first)
{
    std::vector<Candidate> list;
    if (first) Around(eye, list);
    else Crossings(eye, list);
    const Candidate* c = Choose(list, false, first);
    if (!c) return false;
    const RoadNetwork::Entry& e = roads_.entries[size_t(c->road)];
    if (e.forward.empty() && e.back.empty()) return false;
    const bool reversed = e.forward.empty() || (!e.back.empty() && random_.Float() >= 0.5f);
    const std::vector<int>& lanes = reversed ? e.back : e.forward;
    const int ref = lanes[size_t(random_.Below(int(lanes.size())))];
    const float t = first ? c->t + random_.Float() * c->dt : c->t;
    if (reserved_[size_t(ref)]) return false;
    const int model = PickModel(false);
    const TrafficModel& m = *models_[size_t(model)];
    if (m.heavy && (e.forward.size() < 2 || e.back.size() < 2)) return false;

    const RoadPoint p = roads_.RefPoint(ref, t);
    float dir[3];
    for (int k = 0; k < 3; ++k) dir[k] = reversed ? -p.dir[k] : p.dir[k];
    const float length = roads_.Length(ref), rest = (reversed ? t : 1.0f - t) * length;
    float speed = 3.5f;
    if (rest >= 30.0f) {
        const int bend = roads_.Bend(roads_.lanes[size_t(roads_.refs[size_t(ref)].lane)].road, t, reversed ? 0.0f : 1.0f);
        speed = bend == 0 ? 18.9f : 14.0f;
    }
    if (!first) {  // it must come towards the player
        const float* who = player.onFoot || player.driven || !player.car ? player.foot : player.car->body.pos;
        if (!((p.pos[0] - who[0]) * dir[0] + (p.pos[2] - who[2]) * dir[2] < 0)) return false;
    }
    if (!Clear(p.pos, dir, speed, m.radius * 1.5f, m.heavy ? 3.875f : random_.Float() + 2.0f, player)) return false;

    TrafficCar* car = Spawn(model, p.pos, dir, speed);
    if (drivers && drivers->Ready() && m.data->hasSeat) {
        // 0x413e60: now and then, while there is none, a special driver
        const bool none = std::none_of(cars.begin(), cars.end(), [](const auto& x) { return x->special; });
        car->special = car->driver.special = none && random_.Float() <= 1.0f / 6.0f;
        car->driver.character = drivers->Pick(m.heavy, car->driver.special, random_.Next());
    }
    car->pace = random_.Float() * 0.15f + 0.9f;  // 0x409ddf
    car->mayLeave = random_.Float() >= 0.35f;
    car->patience = random_.Float() * 3.2f + 0.8f;
    RouteStep s;
    s.id = ref;
    s.reversed = reversed;
    s.length = length;
    car->route.push_back(s);
    car->s = (reversed ? 1.0f - t : t) * length;
    Extend(*car);
    Track(*car);
    if (made <= 40 && log) {
        log("Traffic: car %d (vehicle %d, colour %d, driver %d%s) on lane %d%s at (%.1f %.1f %.1f), %.1f m/s, %d of %d driving", made,
            m.data->id, car->colour, car->driver.character, car->driver.special ? " special" : "", ref, reversed ? " back" : "", p.pos[0], p.pos[1], p.pos[2], speed,
            int(std::count_if(cars.begin(), cars.end(), [](const auto& x) { return !x->parked && !x->abandoned && !x->police; })), density_.moving);
    }
    return true;
}

int Traffic::PoliceCars() const
{
    return int(std::count_if(cars.begin(), cars.end(), [](const auto& x) { return x->police && !x->roadBlock; }));
}

int Traffic::PoliceRecords() const
{
    return int(std::count_if(cars.begin(), cars.end(), [](const auto& x) { return x->police; }));
}

// 0x435db0's road choice (section 126). The roads crossing the circle of
// 400 m about the view (block +0x3f0 / +0x3f4, 0x4384e0; 0x443cc0 ->
// 0x443790: the road, t, u = the unit way from the centre). Each one whose u
// . w (the smoothed view velocity, +0x2628) is above 0.0005 |w|^2 - 1
// (0x78edc8) weighs 1 + u . a (a: the unit way to 100 m ahead of the
// felon, 0x4195f0 with 100, from the view) for a car that comes towards
// him, while the view is slower than 10 m/s (|v|^2 < 100, 0x78e8d8) or u . v
// > 0.5; with no felon (a patrol) as much again for one that drives away
// ahead of him, faster than 20 m/s (400, 0x78eb30) with u . v > 0.7071
// (0x78ece8). Up to 5 draws (the weights counted, at most 5): a crossing by
// weight; the way: towards him, the road's first forward lane when the road
// at t runs towards the centre (0x4081c0 . u <= 0), else its first back
// lane (away from him the other way round); a free place (0x52a790: the
// program's Clear) makes the car there (0x4399d0, the officers 0x439790);
// a car for the chase joins it at once (chase vtbl+0x60) with the light
// bar on, a patrol car goes into the traffic (driver mode 5, 0x4127a0).
// A crossing that was not free loses that weight. At most 5 police cars
// (0x4395a0: +0x164).
TrafficCar* Traffic::SendPolice(const float eye[3], const float ahead[2], const float vel[2], const float drift[2],
                                const TrafficPlayer& player, bool chaser)
{
    int model = -1;
    for (size_t m = 0; m < models_.size(); ++m)
        if (models_[m]->data->id == policeId) model = int(m);
    if (model < 0) {
        if (log) log("Traffic: a police car is due, but the police model is not known");
        return nullptr;
    }
    if (PoliceRecords() >= 5) return nullptr;
    std::vector<Candidate> list;
    const float keep = density_.in;
    density_.in = 400.0f;
    Crossings(eye, list);
    density_.in = keep;
    const float v2 = vel[0] * vel[0] + vel[1] * vel[1];
    const float limit = 0.0005f * (drift[0] * drift[0] + drift[1] * drift[1]) - 1.0f;
    std::vector<float> front(list.size(), 0.0f), back(list.size(), 0.0f);
    float sumFront = 0, sumBack = 0;
    int draws = 0;
    for (size_t i = 0; i < list.size(); ++i) {
        const float* u = list[i].dir;
        const float a = u[0] * vel[0] + u[1] * vel[1], b = u[0] * ahead[0] + u[1] * ahead[1];
        if (u[0] * drift[0] + u[1] * drift[1] > limit) {
            if (v2 < 100.0f || a > 0.5f) front[i] = b + 1.0f;
            if (!chaser && v2 > 400.0f && a > 0.70710677f) {
                back[i] = b + 1.0f;
                if (back[i] != 0.0f) ++draws;
            }
            if (front[i] != 0.0f) ++draws;
        }
        sumFront += front[i], sumBack += back[i];
    }
    draws = std::min(draws, 5);
    const TrafficModel& m = *models_[size_t(model)];
    while (draws-- > 0) {
        float r = random_.Float() * (sumFront + sumBack);
        size_t pick = list.size();
        bool toward = true;
        for (size_t i = 0; i < list.size(); ++i) {
            r -= front[i];
            if (r < 0) { pick = i, toward = true; break; }
            r -= back[i];
            if (r < 0) { pick = i, toward = false; break; }
        }
        if (pick == list.size()) break;
        const Candidate& c = list[pick];
        const RoadNetwork::Entry& e = roads_.entries[size_t(c.road)];
        const RoadPoint centre = roads_.RoadCentre(c.road, c.t);
        const float s = centre.dir[0] * c.dir[0] + centre.dir[2] * c.dir[1];
        const bool reversed = toward ? s > 0 : s <= 0;
        const std::vector<int>& lanes = reversed ? e.back : e.forward;
        if (!lanes.empty() && !reserved_[size_t(lanes[0])]) {
            const int ref = lanes[0];
            const RoadPoint p = roads_.RefPoint(ref, c.t);
            const float sign = reversed ? -1.0f : 1.0f;
            const float dir[3] = { centre.dir[0] * sign, 0, centre.dir[2] * sign };
            const float speed = chaser ? 0.0f : 14.0f;  // the patrol's: a stand-in (0x4127a0 not read)
            if (Clear(p.pos, dir, speed, m.radius * 1.5f, 3.0f, player)) {
                TrafficCar* car = Spawn(model, p.pos, dir, speed);
                car->police = true;
                car->mode = 5;  // patrol (0x435db0: slot +8 vtbl+0xc(5))
                // 0x439790: the officers, the driver (0x439090 with 0: seat id 10)
                // and, if he was made, a second one (with 1: seat id 0xb); each
                // character by 0x4385d0 (the bits 4 of 0x4c6800).
                if (drivers && drivers->Ready() && m.data->hasSeat) {
                    car->driver.character = drivers->PickOfficer(random_.Next());
                    if (m.data->hasPassenger) car->passenger.character = drivers->PickOfficer(random_.Next());
                }
                car->mayLeave = false;
                car->pace = 1.0f;
                RouteStep st;
                st.id = ref;
                st.reversed = reversed;
                st.length = roads_.Length(ref);
                car->route.push_back(st);
                car->s = (reversed ? 1.0f - c.t : c.t) * st.length;
                Extend(*car);
                Track(*car);
                if (log)
                    log("Traffic: police car (vehicle %d, officers %d and %d) sent %s to lane %d%s at (%.1f %.1f %.1f), %.0f m away",
                        m.data->id, car->driver.character, car->passenger.character, chaser ? "for the chase" : "on patrol",
                        ref, reversed ? " back" : "", p.pos[0], p.pos[1], p.pos[2],
                        std::sqrt((p.pos[0] - eye[0]) * (p.pos[0] - eye[0]) + (p.pos[2] - eye[2]) * (p.pos[2] - eye[2])));
                if (chaser) JoinChase(car);
                return car;
            }
        }
        if (toward) sumFront -= front[pick], front[pick] = 0;
        else sumBack -= back[pick], back[pick] = 0;
    }
    if (log) log("Traffic: no lane for a police car (%zu crossings at 400 m)", list.size());
    return nullptr;
}

// 0x435db0's road block (section 126). The roads crossing the circle of
// 180 m about the view (block +0x408: 0x433fd0's distance less 30; r^2 at
// +0x40c): the one whose u . a is greatest, if it is more than twice the one
// before it in the scan and no later one comes within half of it (the flag
// [ebp-0x15]). At its t (0.1 < t < 0.9, 0x78e9ac / 0x78e9c4): of the
// road's footpaths (+0x1c), parking lanes (+0x24) and its last back and
// forward lanes (+0x14, +0xc) the two furthest from the centre line
// (0x420770; 0x4077f0 for each); between them ceil(width / 4) cars
// (0x78e9a8, 0x5e3230), at most 5 (5 less the list +0x14c0: none here), at
// (2i + 1) / 2n of the way, 1.5 m along the road back and forth (0x78ef70
// / 0x78ea20), turned across it (0x406570(-dz, dx)) by -0.15..0.15 rad
// (6.98e-11 x the draw less 0.15, 0x78f310 / 0x78ea48), every other draw
// the other way round (+pi). Each where nothing is within 2.4 m (0x5a22b0,
// 0x4019999a) is made (0x4399d0: no officers, the record's +0xc set) and
// stands there; its officer (0x4396c0, 4 m further from the felon, facing
// him) is not made here (no officers on foot). Returns false when no road
// block is laid out (then a car for the chase is sent).
bool Traffic::RoadBlock(const float eye[3], const float ahead[2], const TrafficPlayer& player, int& officers)
{
    officers = 0;
    int model = -1;
    for (size_t m = 0; m < models_.size(); ++m)
        if (models_[m]->data->id == policeId) model = int(m);
    if (model < 0) return false;
    std::vector<Candidate> list;
    const float keep = density_.in;
    density_.in = 180.0f;
    Crossings(eye, list);
    density_.in = keep;
    // the scan runs from the last crossing to the first
    float best = -999999.0f;  // 0xc97423f0
    size_t at = 0;
    bool clear = false;
    for (size_t k = list.size(); k-- > 0;) {
        const float b = list[k].dir[0] * ahead[0] + list[k].dir[1] * ahead[1];
        if (best < b) {
            if (best / b < 0.5f) clear = true;
            best = b, at = k;
        } else if (b / best > 0.5f) {
            clear = false;
        }
    }
    if (!clear) return false;
    const Candidate& c = list[at];
    const RoadNetwork::Entry& e = roads_.entries[size_t(c.road)];
    const RoadPoint centre = roads_.RoadCentre(c.road, c.t);
    float first[3] = {}, second[3] = {}, d1 = 0, d2 = 0;
    auto take = [&](int ref) {
        const RoadPoint p = roads_.RefPoint(ref, c.t);
        const float x = p.pos[0] - centre.pos[0], y = p.pos[1] - centre.pos[1], z = p.pos[2] - centre.pos[2];
        const float d = x * x + y * y + z * z;
        if (d <= d1) {
            if (d2 < d) memcpy(second, p.pos, sizeof(second)), d2 = d;
        } else {
            memcpy(second, first, sizeof(second)), d2 = d1;
            memcpy(first, p.pos, sizeof(first)), d1 = d;
        }
    };
    for (int ref : e.walk) take(ref);
    for (int ref : e.parking) take(ref);
    if (!e.back.empty()) take(e.back.back());
    if (!e.forward.empty()) take(e.forward.back());
    const float span[3] = { first[0] - second[0], first[1] - second[1], first[2] - second[2] };
    const int n = int(std::ceil(std::sqrt(span[0] * span[0] + span[1] * span[1] + span[2] * span[2]) * 0.25f));
    if (n > 5 || !(0.1f < c.t) || !(c.t < 0.9f)) return false;
    const float* dir = centre.dir;
    const float across = std::atan2(-dir[2], dir[0]);
    // the officers (0x4396c0): 4 m along the road from each car's line
    // point, on the felon's side, facing him (local_30, local_5c)
    const bool towards = dir[0] * c.dir[0] + dir[2] * c.dir[1] >= 0;
    const float off = towards ? 4.0f : -4.0f;
    const float officerHeading = towards ? std::atan2(-dir[0], -dir[2]) : std::atan2(dir[0], dir[2]);
    int placed = 0;
    for (int i = 0; i < n; ++i) {
        const float f = float(2 * i + 1) / float(2 * n);
        const float p[3] = { second[0] + span[0] * f, second[1] + span[1] * f, second[2] + span[2] * f };
        const float along = (i & 1) ? 1.5f : -1.5f;
        float h = random_.Float() * 0.3f - 0.15f + across;
        if (h > 3.14159274f) h -= 6.28318548f;
        else if (h < -3.14159274f) h += 6.28318548f;
        if (int32_t(random_.Next()) < 0) h += 3.14159274f;
        if (h > 3.14159274f) h -= 6.28318548f;
        else if (h < -3.14159274f) h += 6.28318548f;
        const float facing[3] = { std::sin(h), 0, std::cos(h) };
        // the space test at the line's point (local_68 + 0.5 up), the car
        // 1.5 m along the road from it (local_3c)
        const float at3[3] = { p[0] + dir[0] * along, p[1] + dir[1] * along, p[2] + dir[2] * along };
        if (PoliceRecords() >= 5 || !Space(p, 2.4f, player)) continue;
        TrafficCar* car = Spawn(model, at3, facing, 0);
        car->police = true;
        car->parked = true;
        car->handbrake = true;
        car->roadBlock = true;
        ++placed;
        // 0x4396c0 -> 0x439010 (the character), 0x439430 (the unit,
        // personality 4); none: 0x439670
        if (drivers && drivers->Ready()) {
            TrafficLeaver l;
            l.character = drivers->PickOfficer(random_.Next());
            if (l.character >= 0) {
                l.pos[0] = p[0] + dir[0] * off, l.pos[1] = p[1], l.pos[2] = p[2] + dir[2] * off;
                l.heading = officerHeading;
                l.officer = 4;
                left.push_back(l);
                ++officers;
            }
        }
    }
    if (log)
        log("Police: a road block of %d of %d cars (%d officers) across road %d at t %.2f (%.1f %.1f), %.0f m wide, %.0f m away", placed, n, officers,
            c.road, c.t, centre.pos[0], centre.pos[2], std::sqrt(span[0] * span[0] + span[1] * span[1] + span[2] * span[2]),
            std::sqrt((centre.pos[0] - eye[0]) * (centre.pos[0] - eye[0]) + (centre.pos[2] - eye[2]) * (centre.pos[2] - eye[2])));
    return true;
}

// Kind 1: along the kerb, 0.1..1.0 m from the parking lane's line on the
// side away from the road's middle, facing either way.
bool Traffic::PlaceParked(const float eye[3], const TrafficPlayer& player, bool first)
{
    std::vector<Candidate> list;
    if (first) Around(eye, list);
    else Crossings(eye, list);
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const Candidate& c) { return roads_.entries[size_t(c.road)].parking.empty(); }), list.end());
    const Candidate* c = Choose(list, true, first);
    if (!c) return false;
    const std::vector<int>& lanes = roads_.entries[size_t(c->road)].parking;
    const int ref = lanes[size_t(random_.Below(int(lanes.size())))];
    const float t = first ? c->t + random_.Float() * c->dt : c->t;
    const RoadPoint p = roads_.RefPoint(ref, t);
    const float side = roads_.lanes[size_t(roads_.refs[size_t(ref)].lane)].lateral > 0 ? 1.0f : -1.0f;
    const float off = side * (roads_.parkingOffset[0] + random_.Float() * roads_.parkingOffset[1]);
    const float at[3] = { p.pos[0] - p.dir[2] * off, p.pos[1], p.pos[2] + p.dir[0] * off };
    const bool back = int32_t(random_.Next()) < 0;
    const float dir[3] = { back ? -p.dir[0] : p.dir[0], 0, back ? -p.dir[2] : p.dir[2] };
    const int model = PickModel(true);
    const TrafficModel& m = *models_[size_t(model)];
    if (m.heavy || !Clear(at, dir, 0, m.radius * 1.5f, 2.0f, player)) return false;
    TrafficCar* car = Spawn(model, at, dir, 0);
    car->parked = true;
    car->handbrake = true;
    if (made <= 40 && log) {
        log("Traffic: car %d (vehicle %d, colour %d) parked at (%.1f %.1f %.1f)", made, m.data->id, car->colour, at[0], at[1], at[2]);
    }
    return true;
}

// 0x412a30: the first time all the cars; later one at a time.
void Traffic::Place(const float eye[3], const TrafficPlayer& player, bool first)
{
    int driving = 0, parked = 0;
    for (const auto& c : cars)
        if (!c->abandoned && !c->police && c->script < 0) ++(c->parked ? parked : driving);
    for (int fails = 0; driving < density_.moving && fails < (first ? 40 : 4);) {
        if (!PlaceMoving(eye, player, first)) { ++fails; continue; }
        if (!first) return;
        ++driving;
    }
    for (int fails = 0; parked < density_.parked && fails < (first ? 40 : 8);) {
        if (!PlaceParked(eye, player, first)) { ++fails; continue; }
        if (!first) return;
        ++parked;
    }
}

void Traffic::Fill(const float eye[3], const TrafficPlayer& player)
{
    if (active_) Place(eye, player, true);
}

int Traffic::ClearCars()
{
    int gone = 0;
    for (size_t k = cars.size(); k-- > 0;) {
        const TrafficCar& c = *cars[k];
        if (c.police || c.script >= 0 || c.player) continue;
        Remove(k);
        ++gone;
    }
    return gone;
}

void Traffic::Remove(size_t k)
{
    Block(*cars[k], -1);
    cars.erase(cars.begin() + long(k));
    ++removed;
}

// ------------------------------------------------------------- routes --

RoadPoint Traffic::RouteAt(const TrafficCar& c, float s) const
{
    size_t k = 0;
    s = std::max(0.0f, s);
    while (k + 1 < c.route.size() && s > c.route[k].length) s -= c.route[k++].length;
    const RouteStep& r = c.route[k];
    const float t = Clamp(s / r.length, 0, 1);
    if (r.conn) return roads_.CurvePoint(r.id, t);
    RoadPoint p = roads_.RefPoint(r.id, r.reversed ? 1.0f - t : t);
    if (r.reversed) for (float& x : p.dir) x = -x;
    return p;
}

float Traffic::RouteLength(const TrafficCar& c) const
{
    float l = 0;
    for (const RouteStep& r : c.route) l += r.length;
    return l;
}

// 0x40a6a0: while less than 30 m are left, a random way on that nobody has
// reserved (for a heavy vehicle: no give-way curve, a road of four lanes);
// then the steps already driven go.
void Traffic::Extend(TrafficCar& c)
{
    const bool heavy = c.model->heavy;
    while (RouteLength(c) - c.s < 30.0f && c.route.size() < 16) {
        const RouteStep last = c.route.back();
        const RoadNetwork::LaneRef& from = roads_.refs[size_t(last.id)];
        auto wide = [&](int ref) {
            const RoadNetwork::Entry& e = roads_.entries[size_t(roads_.refs[size_t(ref)].road)];
            return e.forward.size() + e.back.size() > 3;
        };
        RouteStep next;
        if (from.conns) {
            std::vector<int> all, open;
            for (int k = 0; k < from.conns && k < 16; ++k) {
                const int id = roads_.connIndex[size_t(from.firstConn + k)];
                const RoadNetwork::Conn& n = roads_.conns[size_t(id)];
                all.push_back(id);
                if (!reserved_[size_t(n.to)] && !(heavy && (n.speedClass == 2 || !wide(n.to)))) open.push_back(id);
            }
            if (open.empty() && heavy) break;
            if (open.empty()) open = all;
            RouteStep curve;
            curve.conn = true;
            curve.id = open[size_t(random_.Next() % open.size())];
            curve.length = kCurveLength;
            curve.go = !heavy;
            c.route.push_back(curve);
            next.id = roads_.conns[size_t(curve.id)].to;
            next.reversed = roads_.conns[size_t(curve.id)].reversed;
        } else {
            const std::vector<RoadNetwork::Next>& list = from.next[last.reversed ? 0 : 1];
            if (list.empty()) break;
            std::vector<RoadNetwork::Next> open;
            for (const RoadNetwork::Next& n : list)
                if (!reserved_[size_t(n.ref)] && !(heavy && !wide(n.ref))) open.push_back(n);
            const std::vector<RoadNetwork::Next>& use = open.empty() ? list : open;
            const RoadNetwork::Next n = use[size_t(random_.Next() % use.size())];
            next.id = n.ref;
            next.reversed = n.reversed;
        }
        next.length = roads_.Length(next.id);
        c.route.push_back(next);
    }
    while (c.route.size() > 1 && c.s > c.route.front().length) {
        c.s -= c.route.front().length;
        c.route.pop_front();
    }
}

// 0x409e00: where the car is on its route.
void Traffic::Track(TrafficCar& c)
{
    const float* pos = c.world.body.pos;
    const float end = RouteLength(c);
    auto away = [&](float s) {
        const RoadPoint p = RouteAt(c, s);
        const float x = p.pos[0] - pos[0], z = p.pos[2] - pos[2];
        return x * x + z * z;
    };
    float best = c.s, d = away(c.s);
    for (float s = std::max(0.0f, c.s - 3.0f); s <= std::min(end, c.s + 5.0f); s += 0.5f) {
        const float x = away(s);
        if (x < d) d = x, best = s;
    }
    for (float step = 0.25f; step > 0.01f; step *= 0.5f)
        for (float s : { best - step, best + step }) {
            if (s < 0 || s > end) continue;
            const float x = away(s);
            if (x < d) d = x, best = s;
        }
    c.s = best;
    c.on = RouteAt(c, best);
    c.away = std::sqrt(d);
    const float* f = c.world.body.matrix[2];
    const float a = std::sqrt(f[0] * f[0] + f[2] * f[2]), b = std::sqrt(c.on.dir[0] * c.on.dir[0] + c.on.dir[2] * c.on.dir[2]);
    const float along = a > 0 && b > 0 ? (f[0] * c.on.dir[0] + f[2] * c.on.dir[2]) / (a * b) : 1.0f;
    const bool was = c.offRoute;
    c.offRoute = false;
    if (c.away <= 16.0f && along >= 0.75f) c.settling = false;
    else c.offRoute = !c.settling;
    if (c.offRoute && !was && log && logged_ < 60) {
        ++logged_;
        log("Traffic: vehicle %d left its way at (%.1f %.1f %.1f): %.1f m from it, cos %.2f, %.1f m/s, up %.2f, %s %d", c.model->data->id,
            pos[0], pos[1], pos[2], c.away, along, c.Speed(), c.world.body.matrix[1][1],
            c.route.front().conn ? "curve" : "lane", c.route.front().id);
    }
}

const int* Traffic::LightOf(const RouteStep& r) const
{
    const RoadNetwork::Road& road = roads_.roads[size_t(roads_.lanes[size_t(roads_.refs[size_t(r.id)].lane)].road)];
    const int end = r.reversed ? 0 : 1;
    if (road.light[end] < 0) return nullptr;
    return &roads_.lights[size_t(road.light[end])].state[size_t(road.lightIndex[end])];
}

// 0x40f1d0 / 0x40f270: the lane behind something in the way is avoided.
void Traffic::Block(TrafficCar& c, int ref)
{
    if (c.blocked >= 0) --reserved_[size_t(c.blocked)];
    c.blocked = ref;
    if (ref >= 0) ++reserved_[size_t(ref)];
}

// ------------------------------------------------------------ driving --

float Traffic::LaneSpeed(const TrafficCar& c, const RouteStep& r, float piece) const
{
    if (r.conn) {
        static const float kCar[3] = { 27, 20, 5 }, kTruck[3] = { 9, 5, 0.5f };
        return (c.model->heavy ? kTruck : kCar)[roads_.conns[size_t(r.id)].speedClass];
    }
    return c.model->heavy ? Clamp(piece * 0.3f, 0.5f, 9.0f) : Clamp(piece * 0.8f, 3.0f, 27.0f);  // 0x40bcf0
}

void Traffic::StepSpeeds(const TrafficCar& c, size_t step, float at, float& cur, float& len, float& along, float& next) const
{
    const RouteStep& r = c.route[step];
    if (r.conn) {
        len = r.length, along = at;
        cur = LaneSpeed(c, r, 0);
    } else {
        const float t = Clamp(at / r.length, 0, 1);
        float after = 0;
        roads_.PieceAt(roads_.lanes[size_t(roads_.refs[size_t(r.id)].lane)].road, r.reversed ? 1.0f - t : t, r.reversed, len,
                       along, after);
        cur = LaneSpeed(c, r, len);
        if (after > 0) {
            next = LaneSpeed(c, r, after);
            return;
        }
    }
    next = cur;
    if (step + 1 >= c.route.size()) return;
    const RouteStep& n = c.route[step + 1];
    float piece = 0, a = 0, b = 0;
    if (!n.conn)
        roads_.PieceAt(roads_.lanes[size_t(roads_.refs[size_t(n.id)].lane)].road, n.reversed ? 1.0f : 0.0f, n.reversed, piece, a, b);
    next = LaneSpeed(c, n, piece);
}

// The speed the road allows: this piece's, blended towards the next one's
// (0x40e1b0).
float Traffic::TargetSpeed(const TrafficCar& c) const
{
    size_t k = 0;
    float at = c.s;
    while (k + 1 < c.route.size() && at > c.route[k].length) at -= c.route[k++].length;
    float cur = 0, len = 0, along = 0, next = 0;
    StepSpeeds(c, k, at, cur, len, along, next);
    float v;
    if (cur <= next) v = std::min(next, cur + along * (c.model->heavy ? 0.01f : 0.05f));
    else v = std::min(cur, (len - along) * 0.25f + next);
    size_t lane = k;
    if (c.route[lane].conn && lane + 1 < c.route.size()) ++lane;
    const bool fast = !c.route[lane].conn &&
        roads_.roads[size_t(roads_.lanes[size_t(roads_.refs[size_t(c.route[lane].id)].lane)].road)].fast;
    return std::min(v, fast ? 27.0f : 18.0f);
}

// Lights, give-way curves and cars whose curves cross this one's: how far
// the front may go.
float Traffic::StopDistance(TrafficCar& c, float speed, float front)
{
    c.why = "the end of its way";
    if (c.flees) return RouteLength(c) - front;  // 0x40d104
    float start = 0;
    const int* light = nullptr;
    for (size_t k = 0; k < c.route.size(); start += c.route[k].length, ++k) {
        const RouteStep& r = c.route[k];
        if (!r.conn) {
            light = LightOf(r);
            continue;
        }
        if (k == 0) continue;
        const RoadNetwork::Conn& mine = roads_.conns[size_t(r.id)];
        const float line = start - front;
        c.why = "a give-way curve";
        if (mine.speedClass == 2 && !r.go) return line;
        c.why = "a red light";
        if (light && *light == 0) return line;
        c.why = "an amber light";
        if (light && *light == 2 && line > Clamp(speed * 0.5f, 2.0f, 18.0f)) return line;
        c.why = "a crossing car";
        bool passed = false;  // I am before it in the list
        for (const auto& o : cars) {
            if (o->parked || o->abandoned) continue;
            if (o.get() == &c) {
                passed = true;
                continue;
            }
            const float theirs = o->Speed();
            const int* their = nullptr;
            for (const RouteStep& q : o->route) {
                if (!q.conn) {
                    their = LightOf(q);
                    continue;
                }
                const RoadNetwork::Conn& n = roads_.conns[size_t(q.id)];
                int at = -1;
                for (int i = 0; i < n.conflicts && at < 0; ++i)
                    if (roads_.connIndex[size_t(n.firstConflict + i)] == r.id) at = i;
                if (at < 0) continue;
                // (the original asks for the first place in the conflict
                // list here, 0x40d455, not for the curve they are on)
                if (at == 0 && o->route.front().conn) return line;
                if ((their && *their == 0) || theirs <= 0.1f) continue;
                const bool before = r.wait < q.wait || (r.wait == q.wait && passed);
                if (n.priority > mine.priority || (n.priority == mine.priority && before)) return line;
            }
        }
    }
    c.why = "the end of its way";
    return start - front;
}

// Into the lane beside: on a long straight, 12..25 m/s, nobody near there.
bool Traffic::ChangeLane(TrafficCar& c, float speed)
{
    if (c.laneWait > 0 || c.model->heavy || speed <= 12.0f || speed >= 25.0f || c.route.front().conn) return false;
    const RouteStep now = c.route.front();
    const RoadNetwork::LaneRef& ref = roads_.refs[size_t(now.id)];
    if (now.length - c.s <= 100.0f || roads_.Bend(roads_.lanes[size_t(ref.lane)].road, 0, 1) != 0) return false;
    const RoadNetwork::Entry& e = roads_.entries[size_t(ref.road)];
    const std::vector<int>& lanes = now.reversed ? e.back : e.forward;
    const auto it = std::find(lanes.begin(), lanes.end(), now.id);
    if (it == lanes.end() || lanes.size() < 2) return false;
    const int at = int(it - lanes.begin()), n = int(lanes.size());
    const int to = at == 0 ? 1 : at == n - 1 ? n - 2 : random_.Float() < 0.5f ? at + 1 : at - 1;
    const int other = lanes[size_t(to)];
    if (reserved_[size_t(other)]) return false;
    for (const auto& o : cars)
        if (o.get() != &c && !o->parked && !o->abandoned && !o->route.front().conn && o->route.front().id == other &&
            std::fabs(o->s - c.s) < 30.0f) return false;
    RouteStep s = now;
    s.id = other;
    c.route.assign(1, s);
    c.laneWait = random_.Float() * 30.0f + 6.0f;
    c.settling = true;
    return true;
}

// 0x40bed0: one thought of a driver, 0.25 s.
void Traffic::Drive(TrafficCar& c, const TrafficPlayer& player)
{
    const RigidBody& body = c.world.body;
    const TrafficModel& m = *c.model;
    const float* pos = body.pos;
    const float* fwd = body.matrix[2];
    const float speed = c.Speed();
    Block(c, -1);
    auto mood = [&](int m, const char* what) {
        if (c.mood == m) return;
        c.mood = m;
        if (m && log && moodLog_ < 100) {
            ++moodLog_;
            log("Traffic: vehicle %d %s at (%.1f %.1f), hardest hit %.0f kg m/s, %.1f m/s", c.model->data->id, what, pos[0],
                pos[2], std::sqrt(c.world.hardest), speed);
        }
    };
    // A dead driver's car rolls on, without the handbrake (0x40df8c); one
    // turned over, too far from its way or hit too hard stays where it is
    // (0x40df35).
    c.wrecked = body.matrix[1][1] < 0.3f;
    c.flees = false;
    const bool broken = c.world.hardest > kStops;
    if (c.dead || c.wrecked || c.offRoute || broken) {
        for (float& x : c.controls) x = 0;
        c.handbrake = !c.dead;
        if (!c.route.front().conn) Block(c, c.route.front().id);
        if (!c.dead && broken) mood(1, "stops for good");
        return;
    }
    // 0x40c10c..0x40c290: after a harder knock they flee, and from a gun
    // behind them; towards one they slow down. Not the heavy ones.
    float factor = 1;
    bool scared = false;
    if (c.world.hardest > kScares) {
        if (!m.heavy) {
            factor = 1.5f;
            scared = c.flees = true;
            mood(2, "flees after a hit");
        }
    } else if (armed_ && !c.police) {
        const float d[3] = { armedAt_[0] - pos[0], armedAt_[1] - pos[1], armedAt_[2] - pos[2] };
        const float d2 = Dot3(d, d);
        if (d2 < kGunNear2) {
            factor = 0;
            scared = true;
            mood(3, "stops for a gun");
        } else if (d2 < kGunFar2 && Dot3(fwd, d) > 0) {
            factor = (d2 - kGunNear2) * kGunScale;
            scared = true;
            mood(4, "slows for a gun ahead");
        } else if (d2 < kGunFar2 && !m.heavy) {
            factor = (1.0f - (d2 - kGunNear2) * kGunScale) * 0.5f + 1.0f;
            scared = c.flees = true;
            mood(5, "flees from a gun behind");
        }
    }
    if (!scared) mood(0, "");
    if (c.laneWait > 0) c.laneWait -= kThink;
    if (ChangeLane(c, speed)) Track(c);
    Extend(c);

    // 0x409870: how long it has been near each curve
    float start = 0;
    for (RouteStep& r : c.route) {
        if (r.conn) {
            r.wait = c.s > start - 30.0f && c.s < start + 30.0f ? r.wait + kThink : 0.0f;
            if (m.heavy && speed < 1.0f && r.wait > 1.0f && c.s > start - 10.0f - m.radius) r.go = true;
        }
        start += r.length;
    }

    const float front = c.s + m.radius, tail = c.s - m.radius;
    float target = TargetSpeed(c);
    // 0x40ddb8: faster only on a lane, a junction's curve keeps its speed
    if (!scared) target *= c.pace;
    else if (factor < 1.0f || !c.route.front().conn) target *= factor;

    // towards the route's point ahead of the front; slow, also back to it
    const float look = Clamp(speed * 0.75f, 2.0f, 50.0f);
    const RoadPoint aim = RouteAt(c, front + look);
    float steer = Wrap(std::atan2(fwd[0], fwd[2]) - std::atan2(aim.pos[0] - pos[0], aim.pos[2] - pos[2]));
    if (speed < 8.0f) {
        const float x = pos[0] - c.on.pos[0], z = pos[2] - c.on.pos[2], d2 = x * x + z * z;
        if (d2 >= 0.04f) {
            const float right = -c.on.dir[2] * x + c.on.dir[0] * z;
            steer += right > 0 ? -d2 * 0.65f : d2 * 0.65f;
        }
    }
    bool wideSteer = false;
    for (int id : kWideSteer) wideSteer = wideSteer || id == m.data->id;
    const float most = wideSteer ? 1.8f : 1.0f;

    float stop = StopDistance(c, speed, front);

    // what is in the way
    float gap = 1e30f, gapSpeed = 0;
    bool gapBlocks = false;
    const float end = RouteLength(c);
    auto obstacle = [&](const float at[3], const float* matrix, const float half[3], float radius, const float vel[3],
                        bool blocks) {
        const float d[3] = { at[0] - pos[0], at[1] - pos[1], at[2] - pos[2] };
        const float reach = m.radius + radius + 30.0f;
        if (Dot3(d, d) >= reach * reach || Dot3(d, fwd) <= 0) return;
        float nearest = c.s, best = 1e30f;
        RoadPoint q;
        for (float s = std::max(0.0f, tail - radius); s <= std::min(end, c.s + reach + 5.0f); s += 0.75f) {
            const RoadPoint p = RouteAt(c, s);
            const float x = p.pos[0] - at[0], z = p.pos[2] - at[2];
            if (x * x + z * z < best) best = x * x + z * z, nearest = s, q = p;
        }
        for (float step = 0.375f; step > 0.02f; step *= 0.5f)
            for (float s : { nearest - step, nearest + step }) {
                if (s < 0 || s > end) continue;
                const RoadPoint p = RouteAt(c, s);
                const float x = p.pos[0] - at[0], z = p.pos[2] - at[2];
                if (x * x + z * z < best) best = x * x + z * z, nearest = s, q = p;
            }
        if (best >= (radius + 4.5f) * (radius + 4.5f) || std::fabs(q.pos[1] - at[1]) >= m.half[1] + half[1] + 1.0f) return;
        if ((nearest - tail) + radius <= 0) return;
        const float off[3] = { q.pos[0] - at[0], 0, q.pos[2] - at[2] };
        if (std::fabs(Dot3(off, matrix)) > half[0] * 0.8f + 0.75f || std::fabs(Dot3(off, matrix + 8)) > half[2] + 0.75f) return;
        const float g = (nearest - front) - radius;
        if (g >= gap) return;
        gap = g;
        gapSpeed = Dot3(vel, fwd);
        gapBlocks = blocks;
    };
    for (const auto& o : cars) {
        if (o.get() == &c) continue;
        obstacle(o->world.body.pos, &o->world.body.matrix[0][0], o->model->half, o->model->radius, o->world.body.vel,
                 o->parked || o->abandoned || o->wrecked || o->offRoute);
    }
    if (player.car && player.car->vehicle && !player.car->shapes.empty()) {
        const float* z = player.car->shapes[0].size;
        const float half[3] = { z[0], z[2], z[1] };
        obstacle(player.car->body.pos, &player.car->body.matrix[0][0], half, std::sqrt(Dot3(z, z)), player.car->body.vel, true);
    }
    if (player.onFoot) {
        static const float kUnit[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 }, kHalf[3] = { 0.3f, 0.9f, 0.3f };
        obstacle(player.foot, kUnit, kHalf, 0.5f, player.footVel, true);
    }
    const bool held = gap < stop;
    if (held) {
        stop = gap - 5.0f;
        c.why = gapBlocks ? "something standing" : "a car ahead";
        if (gapBlocks && !c.route.front().conn) Block(c, c.route.front().id);
    }

    if (speed < 0.5f && !c.rested && c.age > 120 && log && logged_ < 200) {
        ++logged_;
        log("Traffic: vehicle %d stopped at (%.1f %.1f) for %s, %.1f m left", m.data->id, pos[0], pos[2], c.why, stop);
    }
    c.rested = speed < 0.5f;
    float accel;
    c.handbrake = false;
    if (stop <= 3.0f) {
        accel = -1.0f;
        steer = 0;
        c.handbrake = true;
    } else {
        const float closing = speed - (held ? gapSpeed : 0.0f);
        const float brake = closing > 0 ? closing / stop * (m.heavy ? 2.5f : 2.0f) : 0.0f;
        accel = target - speed;
        if (speed < target * 0.9f) {
            const float k = target * 0.0266668f;
            accel = accel <= 5.0f ? (2.0f * accel + 1.0f) * k : 2.0f * k;
        } else if (speed <= target * 1.1f) {
            accel = target * 0.0266668f;
        } else {
            accel *= 0.25f;
        }
        accel = Clamp(accel, -1.0f, 1.0f) - brake;
        if (accel < -1.0f) c.handbrake = true;
        accel = Clamp(accel, -1.0f, 1.0f);
    }
    if (speed < 0.5f && accel < 0) {  // not into reverse
        accel = 0;
        c.handbrake = true;
    }
    c.controls[0] = accel;
    c.controls[1] = Clamp(steer, -most, most);
    c.controls[2] = c.controls[3] = c.controls[4] = 0;
}

// The pursuit, stage 1 (BOOT_TO_MENU.md section 118). A police car joins
// the chase object [0x8ac31c] through +0x60 (0x424f10 -> +0x28 = 0x424bb0):
// off the traffic (0x417210), the driver's mode 3 (slot +8 vtbl+4 / +0xc),
// the light bar on (0x435db0: slot +0xac(0x50..0x53, 1, 0)), the chase's
// time 1800 (+0x320). Released (0x43a800): mode 4, the light bar off.
// Here every police car in the world joins while the felony is above 0 and
// a unit sees the player, its time back to 1800 while he is seen, one less
// a tick otherwise (the original's allocator 0x434dd0 and the chase's own
// count are not followed yet).
// 0x424f10 for a car not yet in the chase: into it (section 118); its
// driver's chase state from the start (sections 121..124).
void Traffic::JoinChase(TrafficCar* c)
{
    const float* p = c->world.body.pos;
    const float* target = target_;
    c->mode = 3;
    c->lights = true;
    c->chaseSteer = c->controls[1];
    c->stuckCount = 0, c->stuckDrive = 0, c->stuckSpeed = 0;
    c->backOut = c->pushOut = c->startsOn = c->startsBack = false;
    c->startsOnLeft = c->startsBackLeft = 0;
    c->chaseSlip = 0, c->rabbitVel[0] = c->rabbitVel[1] = 0;
    c->cornerCount = 0, c->cornerMode = false;
    // 0x424bb0: the car simulation's +0xcc(1) (the mass and inertia
    // of the default car block 0x7a3570) and +0xd0(1, {1, 1, 1, 200},
    // no value flags)
    c->world.car.SetChaseMass(true);
    c->world.car.SetChaseDrive(true);
    // 0x425aa0: a chaser's index (+0x31d, at most 5: here the
    // first free one, shared past 5)
    {
        bool used[5] = {};
        int n = 0;
        for (const auto& other : cars)
            if (other.get() != c && other->mode == 3) used[other->chaseIndex] = true, ++n;
        c->chaseIndex = n % 5;
        for (int k = 0; k < 5; ++k)
            if (!used[k]) { c->chaseIndex = k; break; }
    }
    // 0x421eb0: the rabbit 0.3125 s ahead of the car (0x78ee4c) at
    // its speed and heading; its list, the waypoints and the trail
    // empty
    c->rabbit[0] = p[0] + c->world.body.vel[0] * 0.3125f;
    c->rabbit[1] = p[2] + c->world.body.vel[2] * 0.3125f;
    c->rabbitSpeed = c->Speed();
    c->rabbitHeading = std::atan2(c->world.body.matrix[2][0], c->world.body.matrix[2][2]);
    c->path.clear(), c->pathSector.clear(), c->pathAt = 0;
    c->ways.clear(), c->waySector.clear(), c->waysAt = 0;
    c->trail.clear(), c->trailAt = 0, c->trailSearch = false;
    c->replanWait = 12;
    // 0x420cf0 (after the chase's mass): +4 = 1 / mass; 0x421eb0:
    // no controls until the follower's first way (+0x7744)
    c->invMass = 1.0f / c->world.body.mass;
    c->waitPath = true;
    if (c->blocked >= 0) Block(*c, -1);
    if (log)
        log("Police: car (vehicle %d) at (%.1f %.1f) joins the chase, the player %.0f m away", c->model->data->id, p[0], p[2],
            std::sqrt((target[0] - p[0]) * (target[0] - p[0]) + (target[2] - p[2]) * (target[2] - p[2])));
}

int Traffic::Pursuit(const float target[3], float heading, float speed, const std::vector<int>& order)
{
    memcpy(target_, target, sizeof(target_));
    targetHeading_ = heading, targetSpeed_ = speed;
    int joined = 0;
    for (size_t i = 0; i < cars.size(); ++i) {
        TrafficCar* c = cars[i].get();
        if (!c->police || c->parked || c->abandoned || c->dead || c->crewOut || c->driver.exit >= 0) continue;
        const int o = i < order.size() ? order[i] : 0;
        const float* p = c->world.body.pos;
        // the allocator's order (0x434dd0 -> chase vtbl+0x60 = 0x424f10):
        // into the chase, or out of it (no target: 0x425b10, then +0x2c)
        if (c->mode != 3 && o == 1) {
            JoinChase(c);
            ++joined;
        } else if (c->mode == 3 && o == -1) {
            c->mode = 4;
            c->lights = false;
            // the release (0x424d50): the slot's +0xb4(1) / +0xb8(1) (the
            // drive's and the tyres' factors), the simulation's +0xcc(0)
            // and +0xd0(0, ...), the driver's mode 4
            c->world.car.SetDriveScale(1.0f), c->world.car.SetGripScale(1.0f);
            c->world.car.SetChaseMass(false);
            c->world.car.SetChaseDrive(false);
            if (log) log("Police: car (vehicle %d) at (%.1f %.1f) leaves the chase", c->model->data->id, p[0], p[2]);
        }
    }
    return joined;
}

// The chase's route (section 122), the three stages that 0x420eb0 runs for
// a car target, each on its own turn of 0x4255c0's cycle: the road route
// (0x42dd20 + 0x42e250: road pieces from the car to the target, the
// trail), the waypoints (0x429140: points 15 m apart along the trail's
// pieces, and the hex search from the last of them to a goal), and the
// follower (0x42b6e0 + 0x42bb70: the hex search from the rabbit to the next
// waypoint, the rabbit list the point runs along).
namespace {

// 0x42f750: the piece the other way.
RoutePiece Flipped(RoutePiece p)
{
    std::swap(p.t0, p.t1);
    p.reversed = !p.reversed;
    return p;
}

// A list's push at the front (0x423df0 / 0x42eda0): at most 200; the
// cursor goes to the first node pushed into an empty list.
void PushNode(std::vector<float>& xz, std::vector<int>& sector, size_t& at, float x, float z, int s)
{
    if (xz.size() / 2 >= 200) return;
    if (xz.empty()) at = 0;
    xz.push_back(x);
    xz.push_back(z);
    sector.push_back(s);
}

// The removal at the back up to the cursor (0x42b310 while back != cursor).
void DropBehind(std::vector<float>& xz, std::vector<int>& sector, size_t& at)
{
    if (at == 0) return;
    const size_t n = std::min(at, sector.size());
    xz.erase(xz.begin(), xz.begin() + ptrdiff_t(n * 2));
    sector.erase(sector.begin(), sector.begin() + ptrdiff_t(n));
    at -= n;
}

}  // namespace

// 0x42dd20 (when it is the car's turn to plan) and 0x42e250 (every update):
// the trail. The nearest roads (0x42f450) to the target and to the car;
// with no trail: the same road within 50 m (2500 squared, 0x78ede4) one
// piece the whole road, the way the target lies; further two pieces from
// the car's side (t +- the distance x 1 / length); another road: a search
// from the car's road either way (0 -> t + d, 1 -> t - d) to the target's
// road either way. With a trail: the pieces behind the cursor go; the
// target on the trail's last road: nothing; within 150 m (0x78eab8; 3D)
// the trail is the target's road alone, the way its half of the road says
// (t >= 0.5); else a search from the cursor's piece (both ways when it is
// the only one). 0x42e250: a goal met at the trail's end is added without a
// search; else 100 steps of the search (route.h), the trail its way.
void Traffic::RoadRoute(TrafficCar& c, bool plan)
{
    const float* pos = c.world.body.pos;
    if (plan) {
        if (c.trail.empty()) c.ways.clear(), c.waySector.clear(), c.waysAt = 0;
        float dT, tT;
        int road = roads_.NearestRoad(target_, dT, tT);
        if (road < 0 && !c.trail.empty()) road = c.trail.back().road;
        const float ox = target_[0] - pos[0], oy = target_[1] - pos[1], oz = target_[2] - pos[2];
        const float d2 = ox * ox + oy * oy + oz * oz;
        if (c.trail.empty()) {
            float dC, tC;
            const int car = roads_.NearestRoad(pos, dC, tC);
            if (road >= 0 && car >= 0) {
                const float delta = std::sqrt(dC) * roads_.roads[size_t(car)].inverse;
                const float back = std::max(0.0f, tC - delta), ahead = std::min(1.0f, tC + delta);
                if (road == car) {
                    c.trailAt = 0;
                    if (d2 < 2500.0f) {
                        c.trail.push_back(Route::Whole(road, tC >= tT));
                    } else {
                        const bool on = tC < tT;
                        const float mid = on ? ahead : back;
                        c.trail.push_back(Route::Piece(car, on ? 0.0f : 1.0f, mid));
                        c.trail.push_back(Route::Piece(car, mid, on ? 1.0f : 0.0f));
                    }
                } else {
                    c.trailFrom[0] = Route::Piece(car, 0.0f, ahead);
                    c.trailFrom[1] = Route::Piece(car, 1.0f, back);
                    c.trailTo[0] = Route::Whole(road, false);
                    c.trailTo[1] = Route::Whole(road, true);
                    c.trailSearch = true;
                }
            }
        } else if (road >= 0) {
            c.trail.erase(c.trail.begin(), c.trail.begin() + ptrdiff_t(c.trailAt));
            c.trailAt = 0;
            if (c.trail.back().road != road) {
                if (d2 < 150.0f * 150.0f) {
                    c.trail.clear();
                    c.trail.push_back(Route::Whole(road, tT >= 0.5f));
                } else {
                    c.trailFrom[0] = c.trailFrom[1] = c.trail[c.trailAt];
                    if (c.trail.size() == 1) c.trailFrom[1] = Flipped(c.trailFrom[1]);
                    c.trailTo[0] = Route::Whole(road, false);
                    c.trailTo[1] = Route::Whole(road, true);
                    c.trailSearch = true;
                }
            }
        }
    }
    if (!c.trailSearch) return;
    c.trailSearch = false;
    if (!c.trail.empty()) {
        for (const RoutePiece& g : c.trailTo) {
            if (Route::LinkCost(roads_, c.trail.back(), g) < 999998.0f) {  // 0x78ef10
                if (c.trail.size() < 200) c.trail.push_back(g);
                return;
            }
        }
    }
    std::vector<RoutePiece> way;
    int steps = 0;
    const int state = Route::Search(roads_, c.trailFrom, c.trailTo, way, &steps);
    c.trail = way;
    if (c.trail.size() > 200) c.trail.resize(200);
    c.trailAt = 0;
    if (log && planLog_ < 60) {
        ++planLog_;
        log("Police: car (vehicle %d) at (%.1f %.1f) road route: road %d -> road %d, state %d after %d steps, %zu pieces",
            c.model->data->id, pos[0], pos[2], c.trailFrom[0].road, c.trailTo[0].road, state, steps, c.trail.size());
    }
}

// The hex search from (fx, fz) to the goal node and the nodes that 0x42a6c0
// adds to the waypoints: about one in 8 of the way's nodes (n >> 3 + 1 of
// them, round(n / (n >> 3 + 1) + 0.5) apart, the last the goal).
bool Traffic::WaySearch(TrafficCar& c, float fx, float fz, float heading, float speed, float gx, float gz, int gs)
{
    if (!grid || !grid->Tiles()) return false;
    std::vector<float> cells;
    std::vector<int> sectors;
    const float from[2] = { fx, fz }, to[2] = { gx, gz };
    int steps = 0;
    const bool ok = grid->Search(from, heading, speed, to, ChaseGrid::SectorHeading(gs), 10.5f, cells, &steps, nullptr, &sectors);
    if (!ok) return false;
    std::vector<float> chain = { fx, fz };
    std::vector<int> chainSector = { ChaseGrid::Sector(heading) };
    chain.insert(chain.end(), cells.begin(), cells.end());
    chainSector.insert(chainSector.end(), sectors.begin(), sectors.end());
    const int n = int(chainSector.size());
    const int k = n >> 3;
    const int step = int(std::floor(float(n) / float(k + 1) + 0.5f));  // 0x78e864
    int skip = n - k * step - 1, count = k + 1;
    if (skip == -1) skip = 7, count = k;
    int at = std::min(std::max(skip, 0), n - 1);
    for (int i = 0; i < count; ++i) {
        PushNode(c.ways, c.waySector, c.waysAt, chain[size_t(at) * 2], chain[size_t(at) * 2 + 1], chainSector[size_t(at)]);
        at = std::min(at + step, n - 1);
    }
    return true;
}

// 0x429140: the waypoints, from the rabbit (+0x7720, its heading +0x7734
// and speed +0x7730). The goal: the target when the cursor's piece is the
// trail's last; else the end of the cursor's piece (the cursor first moves
// on when the rabbit, projected onto its road with y 0 (0x4207d0), is
// within 0.05 of that end, 0x78e86c), the way the piece runs there. No
// waypoints: a hex search from the rabbit when the goal is 38.4 m away or
// more (1475 squared, 0x78f220), else the goal alone. Then the waypoints
// behind the cursor go, and with more than 2 or the trail's cursor at its
// end: nothing when the last is the goal's node (0x4208d0); the goal alone
// within 38.4 m; else the last ones nearer the goal than 20 m (400,
// 0x78eb30) or past it (their sector's way, 0x42dbc0, against the goal) go
// and the hex search runs from the last one. Otherwise the cursor has moved
// to the next piece: between pieces (its t0 within 0.05 of an end, 0x78e86c
// / 0x78e8f8) two points a third of the gap along each road's way when the
// gap is over 20 m; then points every 15 m (0xf) along the piece, each with
// the road's way (on the target's road only when the target is further than
// 100 m, 0x78ea3c, up to the target's place, then the hex search to the
// target; on others the whole piece).
void Traffic::Waypoints(TrafficCar& c, float rabbitHeading)
{
    if (c.trail.empty()) return;
    const float rx = c.rabbit[0], rz = c.rabbit[1];
    auto advance = [&]() {  // 0x423d20
        if (c.trailAt + 1 >= c.trail.size()) return false;
        ++c.trailAt;
        return true;
    };
    auto headingOf = [&](const RoutePiece& p, float t, float out[2]) {
        const RoadPoint q = Route::Point(roads_, p.road, p.reversed, t);
        float wx = q.dir[0], wz = q.dir[2];
        if (p.reversed) wx = -wx, wz = -wz;
        out[0] = q.pos[0], out[1] = q.pos[2];
        return std::atan2(wx, wz);
    };
    auto push = [&](float x, float z, float h) { PushNode(c.ways, c.waySector, c.waysAt, x, z, ChaseGrid::Sector(h)); };
    float gx = target_[0], gz = target_[2], gh = targetHeading_;
    if (!c.trail[c.trailAt].Same(c.trail.back())) {
        const RoutePiece& cur = c.trail[c.trailAt];
        const float p3[3] = { rx, 0.0f, rz };
        float d2, pt[3];
        const float t = roads_.Project(cur.road, p3, d2, pt);
        if (!cur.reversed ? t > cur.t1 - 0.05f : t < cur.t1 + 0.05f) advance();
        const RoutePiece& now = c.trail[c.trailAt];
        float p[2];
        gh = headingOf(now, now.t1, p);
        gx = p[0], gz = p[1];
    }
    const int gs = ChaseGrid::Sector(gh);
    auto far = [&](float x, float z) { return (x - rx) * (x - rx) + (z - rz) * (z - rz) >= 1475.0f; };
    if (c.ways.empty()) {
        if (far(gx, gz)) {
            WaySearch(c, rx, rz, rabbitHeading, c.rabbitSpeed, gx, gz, gs);
            return;
        }
        push(gx, gz, gh);
    }
    DropBehind(c.ways, c.waySector, c.waysAt);
    auto searchFromLast = [&](float x, float z, int s) {
        const size_t last = c.waySector.size() - 1;
        WaySearch(c, c.ways[last * 2], c.ways[last * 2 + 1], ChaseGrid::SectorHeading(c.waySector[last]), 10.5f, x, z, s);
    };
    if (c.waySector.size() > 2 || !advance()) {
        const size_t last = c.waySector.size() - 1;
        if (grid && grid->Tiles()) {
            int ac, ar, bc, br;
            grid->CellOf(c.ways[last * 2], c.ways[last * 2 + 1], ac, ar);
            grid->CellOf(gx, gz, bc, br);
            if (ac == bc && ar == br && c.waySector[last] == gs) return;
        }
        if (!far(gx, gz)) {
            c.ways.clear(), c.waySector.clear(), c.waysAt = 0;
            push(gx, gz, gh);
            return;
        }
        while (c.waySector.size() > 1) {
            const size_t f = c.waySector.size() - 1;
            const float ox = gx - c.ways[f * 2], oz = gz - c.ways[f * 2 + 1];
            float wx, wz;
            ChaseGrid::SectorWay(c.waySector[f], wx, wz);
            if (ox * ox + oz * oz >= 400.0f && wx * ox + wz * oz >= 0.0f) break;
            c.ways.resize(f * 2), c.waySector.resize(f);  // 0x42b380
            if (c.waysAt >= f) c.waysAt = f - 1;
        }
        searchFromLast(gx, gz, gs);
        return;
    }
    const RoutePiece cur = c.trail[c.trailAt];
    const RoadNetwork::Road& road = roads_.roads[size_t(cur.road)];
    auto between = [&]() {
        if (!(cur.t0 < 0.05f || cur.t0 > 0.95f)) return;
        const RoutePiece prev = c.trail[c.trailAt - 1];  // 0x42b2e0, then 0x423d20 back
        float p1[2], p2[2];
        const float h1 = headingOf(prev, prev.t1, p1), h2 = headingOf(cur, cur.t0, p2);
        const float dx = p2[0] - p1[0], dz = p2[1] - p1[1], gap2 = dx * dx + dz * dz;
        if (gap2 <= 400.0f) return;
        const float s = std::sqrt(gap2) * 0.333333343f;  // 0x78eb98
        push(p1[0] + std::sin(h1) * s, p1[1] + std::cos(h1) * s, h1);
        push(p2[0] - std::sin(h2) * s, p2[1] - std::cos(h2) * s, h2);
    };
    auto along = [&](float t0, float span, int n) {
        const float step = n ? span / float(n) * (cur.reversed ? -1.0f : 1.0f) : 0.0f;
        for (int i = 0; i <= n; ++i) {
            float p[2];
            const float h = headingOf(cur, t0 + step * float(i), p);
            push(p[0], p[1], h);
        }
    };
    if (cur.Same(c.trail.back())) {
        const float ox = target_[0] - rx, oz = target_[2] - rz;
        if (ox * ox + oz * oz > 10000.0f) {
            between();
            float d2, pt[3];
            float t = roads_.Project(cur.road, target_, d2, pt);
            const float delta = std::sqrt(d2) * road.inverse;
            t = cur.reversed ? t + delta : t - delta;
            t = std::min(1.0f, std::max(0.0f, t));
            const float span = std::fabs(t - cur.t0);
            const int n = int(std::lrint(road.length * span)) / 15;
            if (n) along(cur.t0, span, n);
        }
        if (!c.waySector.empty()) searchFromLast(target_[0], target_[2], ChaseGrid::Sector(targetHeading_));
        return;
    }
    between();
    const float span = std::fabs(cur.t1 - cur.t0);
    along(cur.t0, span, int(std::lrint(road.length * span)) / 15);
}

// 0x42b6e0: the follower. Nothing without waypoints. The rabbit list's
// nodes behind its cursor go, and the search starts at the cursor's node;
// with no list, at the rabbit (0x42be40: its cell, its sector and the
// opposite one unless it is faster than 10). The movers fill (0x42c5e0).
// The waypoints in a corridor ahead of the car (along its nose -20 .. 30 m,
// 0x78eeb0 / 0x71be08, aside under 20 m, 400) are passed; all of them
// passed and the target within 22.4 m (500, 0x78ebe8) of the last: the
// target's node is added and becomes the cursor. The goal: the waypoints'
// cursor node (0x42b5e0). The search (0x42a920) and, on its end (0x42bb70 ->
// 0x42c500), the rabbit list is the way, the start first, the cursor on
// it. Without a corridor pass the counter (+0x1088) counts down from 12: at
// 0 it returns false (0x420eb0 then drops the trail and both lists).
bool Traffic::Follow(TrafficCar& c, const ChaseObstacles& movers, float rabbitHeading)
{
    if (c.ways.empty()) return true;
    const RigidBody& body = c.world.body;
    float sx = c.rabbit[0], sz = c.rabbit[1], sh = rabbitHeading;
    float sv = std::fabs(c.rabbitSpeed) > 10.0f ? 10.5f : 0.0f;
    // 0x42be40's stuck cases (section 124), when not faster than 10: after
    // a stuck while reversing (+0x108a) only the rabbit's own sector, after
    // one while driving on (+0x1089) only the opposite one, twice
    if (sv == 0.0f && c.startsOn) sv = 10.5f;
    else if (sv == 0.0f && c.startsBack)
        sh = ChaseGrid::SectorHeading((ChaseGrid::Sector(sh) + 3) % 6), sv = 10.5f;
    if (!c.path.empty()) {
        DropBehind(c.path, c.pathSector, c.pathAt);
        if (!c.pathSector.empty()) {
            sx = c.path[0], sz = c.path[1];
            sh = ChaseGrid::SectorHeading(c.pathSector[0]), sv = 10.5f;
        }
    }
    const float* fwd = body.matrix[2];
    auto inCorridor = [&](size_t i) {
        const float dx = c.ways[i * 2] - body.pos[0], dz = c.ways[i * 2 + 1] - body.pos[2];
        const float a = dx * fwd[0] + dz * fwd[2];
        return a < 30.0f && a > -20.0f && dx * dx + dz * dz - a * a < 400.0f;
    };
    bool passed = false;
    if (c.waysAt < c.waySector.size() && inCorridor(c.waysAt)) {
        passed = true;
        bool all = true;
        while (c.waysAt + 1 < c.waySector.size()) {
            ++c.waysAt;
            if (!inCorridor(c.waysAt)) { all = false; break; }
        }
        if (all) {
            const float ox = target_[0] - c.ways[c.waysAt * 2], oz = target_[2] - c.ways[c.waysAt * 2 + 1];
            if (ox * ox + oz * oz < 500.0f) {
                PushNode(c.ways, c.waySector, c.waysAt, target_[0], target_[2], ChaseGrid::Sector(targetHeading_));
                if (c.waysAt + 1 < c.waySector.size()) ++c.waysAt;  // 0x423db0
            }
        }
    }
    const size_t g = std::min(c.waysAt, c.waySector.size() - 1);
    if (grid && grid->Tiles()) {
        std::vector<float> cells;
        std::vector<int> sectors;
        const float from[2] = { sx, sz }, to[2] = { c.ways[g * 2], c.ways[g * 2 + 1] };
        int steps = 0;
        const bool ok = grid->Search(from, sh, sv, to, ChaseGrid::SectorHeading(c.waySector[g]), 10.5f, cells, &steps,
                                     &movers, &sectors);
        if (ok) {
            c.path = { sx, sz };
            c.pathSector = { ChaseGrid::Sector(sh) };
            c.path.insert(c.path.end(), cells.begin(), cells.end());
            c.pathSector.insert(c.pathSector.end(), sectors.begin(), sectors.end());
            if (c.path.size() > 400) c.path.resize(400), c.pathSector.resize(200);
            c.pathAt = 0;
            c.waitPath = false;  // 0x42bb70 returns 1: +0x7744 cleared (0x421343)
        }
        if (log && planLog_ < 60) {
            ++planLog_;
            log("Police: car (vehicle %d) at (%.1f %.1f) follows: waypoint %zu of %zu at (%.1f %.1f), %s, %zu nodes, %d taken",
                c.model->data->id, body.pos[0], body.pos[2], g + 1, c.waySector.size(), to[0], to[1], ok ? "found" : "none",
                c.pathSector.size(), steps);
        }
    }
    if (passed) {
        c.replanWait = 12;
        return true;
    }
    if (--c.replanWait == 0) {
        c.replanWait = 12;
        return false;
    }
    return true;
}

// Mode 3 (0x4255c0 -> 0x420eb0 -> 0x422000 / 0x422810), on the turns of
// 0x4255c0's cycle: plan (the road route and the waypoints), follow (the
// rabbit list) and control (the point and the controls). From 0x422810:
// the angle to the target less the heading, wrapped to +-pi (0x71c144 /
// 0x78e8f0 / 0x78e8f4); the wheel's demand -(0.7 e) x 4 / pi (0x7a1460,
// 0x78ec04); the wheel moves by at most 0.25 an update (0x78e9a8) and
// stays within +-1.1 (0x78e9c8 / 0x78ef74); slow for 7 updates (+0x42) ->
// backing up for 0xf0 / 5 = 48 updates (+0x58) with the wheel the other way.
float Traffic::Gap2(const TrafficCar& c) const
{
    const float* pos = c.world.body.pos;
    const float px = target_[0] - pos[0] + targetSpeed_ * std::sin(targetHeading_);
    const float pz = target_[2] - pos[2] + targetSpeed_ * std::cos(targetHeading_);
    return px * px + pz * pz;
}

float Traffic::RabbitCap(float p) const
{
    const float a = std::max(p * 0.0152f, 37.5f);
    const float b = std::max(55.0f - 30.0f * 0.0f, 25.0f);
    return std::min(std::min(100.0f, a), std::min(b, 50.0f));
}

void Traffic::Pursue(TrafficCar& c, const TrafficPlayer& player, bool plan, bool follow, bool control)
{
    (void)player;
    const RigidBody& body = c.world.body;
    const float* pos = body.pos;
    const float* fwd = body.matrix[2];
    const float speed = c.Speed();
    c.wrecked = body.matrix[1][1] < 0.3f;
    if (c.dead || c.wrecked) {
        if (!control) return;
        c.handbrake = !c.dead;
        c.controls[0] = c.controls[1] = 0;
        return;
    }
    const float heading = std::atan2(fwd[0], fwd[2]);
    // the other movers: the planner's block (chaser +0x1e44, block +0xed4 =
    // chaser +0x2d18, count +0x1084), filled by 0x42c5e0: entry 0 the car
    // itself, then the objects of the world grid's 9 cells around it
    // (0x412050 -> 0x411f90) within 32 m across (d^2 < 1024) and 8 m up or
    // down, at most 24, but the car and its target (the player's car, not
    // in this list)
    ChaseObstacles movers;
    movers.speed = speed;
    movers.width = c.model->half[0] * 2.0f, movers.length = c.model->half[2] * 2.0f;
    for (const auto& o : cars) {
        if (o.get() == &c || !o->model || movers.boxes.size() >= 24) continue;
        const RigidBody& ob = o->world.body;
        const float ox = ob.pos[0] - pos[0], oz = ob.pos[2] - pos[2], oy = ob.pos[1] - body.pos[1];
        if (ox * ox + oz * oz >= 1024.0f || std::fabs(oy) >= 8.0f) continue;
        movers.boxes.push_back({ ob.pos[0], ob.pos[2], ob.vel[0], ob.vel[2], o->model->half[0] * 2.0f,
                                 o->model->half[2] * 2.0f });
    }
    // 0x420eb0's order: the trail (planning: the waypoints go with an
    // empty trail), its search, the waypoints (planning: the rabbit list
    // goes with no waypoints), the follower, the target's node at the
    // rabbit list's end
    RoadRoute(c, plan);
    if (plan) {
        if (c.ways.empty()) c.path.clear(), c.pathSector.clear(), c.pathAt = 0;
        Waypoints(c, c.rabbitHeading);
    }
    if (follow && !Follow(c, movers, c.rabbitHeading)) {
        c.trail.clear(), c.trailAt = 0, c.trailSearch = false;
        c.ways.clear(), c.waySector.clear(), c.waysAt = 0;
        c.path.clear(), c.pathSector.clear(), c.pathAt = 0;
    }
    // 0x42bb70 with no search running: the rabbit list's last node between
    // 1.7 and 4.3 m from the target (2.88 / 18.72 squared, 0x78ef14 /
    // 0x78f050): the target's node is added
    if (!c.pathSector.empty()) {
        const size_t f = c.pathSector.size() - 1;
        const float ox = c.path[f * 2] - target_[0], oz = c.path[f * 2 + 1] - target_[2], d2 = ox * ox + oz * oz;
        if (d2 > 2.88f && d2 < 18.72f)
            PushNode(c.path, c.pathSector, c.pathAt, target_[0], target_[2], ChaseGrid::Sector(targetHeading_));
    }
    // 0x42134a: still waiting for a way, the rabbit list is cleared
    if (c.waitPath) c.path.clear(), c.pathSector.clear(), c.pathAt = 0;
    if (!control) return;
    c.handbrake = false;
    CarSim& sim = c.world.car;
    // p (0x420eb0 at 0x421103): param_7 of both 0x422000 and 0x422810
    const float p = Gap2(c);
    bool close = false;
    // 0x422000, the point the car drives at (+0x7720, the "rabbit"). Close
    // behind the player (nearer than 3 v^2 + 15 squared and 700, 0x78e964 /
    // 0x78ea84 / 0x78ee48, pointing within 90 degrees of his heading, and
    // faster than 5): the player himself at his speed (+0x7746), the
    // rabbit list his node alone.
    {
        const float dx = target_[0] - pos[0], dz = target_[2] - pos[2], d2 = dx * dx + dz * dz;
        const float off = std::fabs(Wrap(targetHeading_ - heading));
        if (d2 < 3.0f * targetSpeed_ * targetSpeed_ + 15.0f && d2 < 700.0f && off < 1.57079637f && speed > 5.0f) {
            close = true;
            c.rabbit[0] = target_[0], c.rabbit[1] = target_[2];
            c.rabbitSpeed = std::fabs(targetSpeed_);
            c.path = { target_[0], target_[2] };
            c.pathSector = { ChaseGrid::Sector(targetHeading_) };
            c.pathAt = 0;
        }
    }
    if (!close && c.pathAt * 2 < c.path.size()) {
        // otherwise along the rabbit list. The way from the point to the
        // cursor node (+0x7734, 0x4206d0), then the corner tests (section
        // 123, 0x422371..0x42243c): the point runs on, however far ahead,
        // when the way to it is more than 0.2 pi (0x7a1488) off that way
        // and the car is faster than 15 (0x78ea84) or slips more than 0.1
        // (0x78e9ac); when it is more than 90 degrees off (0x78e9ec); or
        // when the car points within 0.7 (0x78e968) of that way and the
        // point is more than 0.8 (0x78e8ec) aside. Else it waits while
        // further than (2 |slip| + 1) (0.390625 v^2 + 4) squared (0x7a1470
        // / 0x78e8a4; backing 0.25, 0x7a1474), the slip being the last
        // control update's (+0x7748)
        const float rx = c.rabbit[0] - pos[0], rz = c.rabbit[1] - pos[2];
        const float toRabbit = std::atan2(rx, rz);
        c.rabbitHeading = std::atan2(c.path[c.pathAt * 2] - c.rabbit[0], c.path[c.pathAt * 2 + 1] - c.rabbit[1]);
        const float wayOff = std::fabs(Wrap(c.rabbitHeading - heading));
        const float aside = std::fabs(Wrap(toRabbit - c.rabbitHeading));
        const float slip = std::fabs(c.chaseSlip);
        const float k = speed >= 0 ? 0.390625f : 0.25f;
        const float hold = (slip + slip + 1.0f) * (k * speed * speed + 4.0f);
        bool run = false;
        if (aside > 0.200000003f * kPi && (speed > 15.0f || slip > 0.100000001f)) run = true;
        if (aside > 1.57079637f) run = true;
        if (wayOff < 0.699999988f && std::fabs(Wrap(toRabbit - heading)) > 0.800000012f) run = true;
        if (rx * rx + rz * rz < hold || run) {
            // the cursor node within 2 m (4, 0x78e8a4): the next one
            // (0x423db0); at the last, the player when he is within 14 |v|
            // + 9 squared of it (0x78ee44 / 0x78e9fc), at his speed, and
            // the list cleared (0x423e90); else it stops on that node
            bool runs = true;
            const float nx = c.path[c.pathAt * 2] - c.rabbit[0], nz = c.path[c.pathAt * 2 + 1] - c.rabbit[1];
            if (nx * nx + nz * nz < 4.0f) {
                if ((c.pathAt + 1) * 2 < c.path.size()) {
                    ++c.pathAt;
                } else {
                    runs = false;
                    const float cx = c.path[c.pathAt * 2], cz = c.path[c.pathAt * 2 + 1];
                    const float tx = cx - target_[0], tz = cz - target_[2], vt = std::fabs(targetSpeed_);
                    if (vt * 14.0f + 9.0f <= tx * tx + tz * tz) {
                        c.rabbitVel[0] = c.rabbitVel[1] = 0.0f;
                        c.rabbitSpeed = 0.0f;
                        c.rabbit[0] = cx, c.rabbit[1] = cz;
                    } else {
                        c.rabbit[0] = target_[0], c.rabbit[1] = target_[2];
                        c.rabbitSpeed = vt;
                        c.path.clear(), c.pathSector.clear(), c.pathAt = 0;
                    }
                }
            }
            if (runs) {
                // its speed (RabbitCap), towards the cursor node for 1/24 s
                // (0x78ee34), not held at the node (+0x7728 the velocity)
                c.rabbitSpeed = RabbitCap(p);
                const float mx = c.path[c.pathAt * 2] - c.rabbit[0], mz = c.path[c.pathAt * 2 + 1] - c.rabbit[1];
                const float n = std::sqrt(mx * mx + mz * mz);
                float ux = 0.0f, uz = 0.0f;
                if (n != 0.0f) {
                    const float s = 1.0f / n;
                    ux = s * mx, uz = mz * s;
                }
                c.rabbitVel[0] = ux * c.rabbitSpeed, c.rabbitVel[1] = uz * c.rabbitSpeed;
                c.rabbit[0] = c.rabbitVel[0] * 0.0416666679f + c.rabbit[0];
                c.rabbit[1] = c.rabbitVel[1] * 0.0416666679f + c.rabbit[1];
            }
        }
    }  // an empty rabbit list: the point stays where it is (0x422000 returns)
    // 0x422810 begins: the arrival flag cleared (+0x19, 0x422831); waiting
    // for a way (+0x7744), no controls at all (0x42284a; +0x14 = 0)
    c.arrived = false;
    if (c.waitPath) {
        c.controls[0] = c.controls[1] = c.controls[2] = c.controls[3] = c.controls[4] = 0;
        return;
    }
    // param_5 of 0x422810: the squared distance to the target (0x422000's
    // param_6)
    const float d2t = (target_[0] - pos[0]) * (target_[0] - pos[0]) + (target_[2] - pos[2]) * (target_[2] - pos[2]);
    float aim[2] = { c.rabbit[0], c.rabbit[1] };
    if (grid && grid->Tiles()) {
        // 0x422810's probes (when the point is further than 6 m, 0x78ef68):
        // from 8.4 m, every 4.8 m up to 20.4 m and short of the point, two
        // points 1.2 m either side of the line (0x78ea98, 2.4 apart
        // 0x78eb38); a blocked cell sets its side's bit; the first distance
        // with a bit moves the point aside: one side 0.5, the other -0.5
        // (0x78e864 / 0x78eabc), both 1.5 away from the way it turns
        // (0x78ef70 / 0x78ea20), x 1.2 x c4 x the distance over the
        // probe's; c4 0.9, 0.45 when close and faster than 7.5 (0x78e924)
        const float ax = aim[0] - pos[0], az = aim[1] - pos[2], dist = std::sqrt(ax * ax + az * az);
        if (dist * dist > 36.0f) {
            const float ux = ax / dist, uz = az / dist;
            const float e0 = Wrap(std::atan2(ax, az) - heading);
            const float c4 = close && speed > 7.5f ? 0.45f : 0.9f;
            int cls = 1;
            {
                int col, row;
                grid->CellOf(pos[0], pos[2], col, row);
                cls = grid->StartClass(col, row);
            }
            for (float d = 8.4f; d < dist && d < 20.4f; d += 4.8f) {
                int bits = 0;
                for (int side = 0; side < 2; ++side) {
                    const float off = side ? 1.2f : -1.2f;
                    const float x = pos[0] + ux * d + uz * off, z = pos[2] + uz * d - ux * off;
                    int col, row, nextCls;
                    grid->CellOf(x, z, col, row);
                    float cost = grid->Cost(col, row, cls, nextCls);
                    if (cost < ChaseGrid::kBlocked) cost *= ChaseGrid::Movers(movers, x, z, d);
                    if (cost > 999998.0f) bits |= 1 << side;
                }
                if (!bits) continue;
                const float f = bits == 1 ? 0.5f : bits == 2 ? -0.5f : (e0 > 0 ? -1.5f : 1.5f);
                const float s = f * (dist / d) * 1.2f * c4;
                aim[0] += uz * s, aim[1] += -ux * s;
                break;
            }
        }
    }
    const float dx = aim[0] - pos[0], dz = aim[1] - pos[2];
    const float toAim = std::atan2(dx, dz);
    float e = Wrap(toAim - heading), absE = std::fabs(e);
    float d2 = dx * dx + dz * dz;
    // the rabbit list's front (+0x76fc: the node pushed last, the hex
    // path's end; the point itself when the list is empty), section 123:
    // the way to it from the point (from the car when it is within sqrt 6
    // of the point, 0x78ef04), its angle off the car's nose (+0x60 / +0x3c
    // of the stack) and the path's way at the point (+0x7734)
    float front[2] = { aim[0], aim[1] };
    if (!c.path.empty()) front[0] = c.path[c.path.size() - 2], front[1] = c.path.back();
    const float toFront = std::atan2(front[0] - pos[0], front[1] - pos[2]);
    const float fx = front[0] - c.rabbit[0], fz = front[1] - c.rabbit[1];
    const float pathWay = fx * fx + fz * fz < 6.0f ? toFront : std::atan2(fx, fz);
    const float frontOff = Wrap(toFront - heading), absFront = std::fabs(frontOff);
    const float alongPath = Wrap(c.rabbitHeading - heading);
    // the corner (+0xc of the stack, 0x422dda): the angle between the way
    // to the point and that way; k = angle x 8 / pi - 1 (0x78ef44)
    const float corner = std::fabs(Wrap(pathWay - toAim));
    const float k = std::max(0.0f, corner * 2.54647899f - 1.0f);
    // 0x422eba: the slot's +0xb4 (the drive's factor, sim +0x670) 1 (1.25
    // with the chaser's flag +8, not set here) and +0xb8 (the tyres' force
    // limit, sim +0x674) 1.25 (section 123)
    sim.SetDriveScale(1.0f);
    sim.SetGripScale(1.25f);
    // 0x422ef6: which way to drive. f = |e| x 4 / pi - 1; slower than
    // 1.667 f (0x78ef58) and not backing faster than 3.33 f (0x78ef54), not
    // in the corner mode (+0x41), with the point going away from the car or
    // slower than 2.5 (0x78e928): turn round, backing with the wheels
    // straight (-1.5, or -1 with them over 0.5 (0x78e864)), the drive's
    // factor 1.5; backing (v < 0) otherwise, both factors 1.5: further than
    // 60 degrees (0x78e9dc) full lock against e and -1 (0 past -7,
    // 0x78ef50), else forward at 1.5 with e x 4 / pi (0x423040)
    const float f = absE * 1.27323954f - 1.0f;
    const bool away = dx * c.rabbitVel[0] + dz * c.rabbitVel[1] > 0.0f || c.rabbitSpeed < 2.5f;
    float drive = 0.0f, want = 0.0f, vt = 0.0f, brake = 0.0f;
    if (!(1.66666663f * f <= speed) && !(speed <= -3.33333325f * f) && !c.cornerMode && away) {
        sim.SetDriveScale(1.5f);
        drive = std::fabs(c.chaseSteer) <= 0.5f ? -1.5f : -1.0f;
        want = 0.0f;
    } else if (speed < 0.0f && away) {
        sim.SetDriveScale(1.5f), sim.SetGripScale(1.5f);
        if (absE > 1.04719755f) {
            drive = speed <= -7.0f ? 0.0f : -1.0f;
            want = e >= 0.0f ? 1.1f : -1.1f;
        } else {
            drive = 1.5f;
            want = e * 1.27323954f;
        }
    } else {
        // 0x4230d7: pointing along the path (within 45 degrees, 0x78eaa0)
        // with the point behind (over 90): the distance counts against it
        // and it steers along the path
        if (std::fabs(alongPath) < 0.785398185f && absE > 1.57079637f) {
            d2 = -d2;
            e = alongPath, absE = std::fabs(alongPath);
        }
        // the slip (+0x7748, 0x423180): the way it moves less the way it
        // points; none above 100 degrees (0x78ef48)
        float slip = 0.0f;
        if (body.vel[0] * body.vel[0] + body.vel[2] * body.vel[2] > 1.0f)
            slip = Wrap(std::atan2(body.vel[0], body.vel[2]) - heading);
        if (std::fabs(slip) > 1.74532926f) slip = 0.0f;
        c.chaseSlip = slip;
        const float absSlip = std::fabs(slip);
        // 0x4231fd: steering -(0.7 slip + e) x 4 / pi x (1 + max(0, 0.04 v
        // - 1) k) (0x7a1460, 0x78ec04, 0x78e870)
        want = -(0.7f * slip + e) * 1.27323954f * (std::max(0.0f, speed * 0.04f - 1.0f) * k + 1.0f);
        // 0x42324a: the speed it wants: the least of 50 / (1 + max(k, k2))
        // (0x71c01c; k2 = 1 - p x 0.0004, at least 0 (0x78ef40): slower
        // while the player is near, under 50 m) and the point's speed + 10
        // (d^2 - 0.25 v^2) / (0.25 v^2) (0x7a149c: more when the point is
        // further than half a second); within 0..100. The drive: (6 x that
        // - 5 v) / 38.5 (0x78ef04, 0x78e954, 0x78ef34); within 1.1 when it
        // slips little or is slower than 20 (0x78ef30 / 0x78ec50), a brake
        // of -1 in f x 10 of each 10 updates for -1.1 < f < 0
        const float k2 = std::max(0.0f, 1.0f - p * 0.000399999990f);
        const float demand = 0.25f * speed * speed;
        vt = 1.0f / (std::max(k, k2) + 1.0f) * 50.0f;
        if (demand > 0.0f) vt = std::min(vt, (d2 - demand) / demand * 10.0f + c.rabbitSpeed);
        else if (d2 < 0.0f) vt = 0.0f;
        vt = Clamp(vt, 0.0f, 100.0f);
        drive = (vt * 6.0f - speed * 5.0f) * 0.025974026f;
        if (absSlip <= 0.174532935f || speed <= 20.0f) {
            if (drive > 1.1f) {
                drive = 1.1f, c.brakeCount = 0;
            } else if (drive < 0.0f) {
                const float fb = std::max(drive, -1.1f);
                drive = float(c.brakeCount % 10) <= fb * -10.0f ? -1.0f : 0.0f;
                ++c.brakeCount;
            } else {
                c.brakeCount = 0;
            }
        } else {
            drive = Clamp(drive, 0.0f, 1.1f);
            c.brakeCount = 0;
        }
        // 0x4234b3: pointing within 45 degrees, the tyres' factor 1.75
        // (0x3fe00000); 0x4234d8: slower than 10 (1 - |e| x 4 / pi)
        // (0x78e9b8), the drive 1.25
        if (absE < 0.785398185f) sim.SetGripScale(1.75f);
        if ((1.0f - absE * 1.27323954f) * 10.0f > speed) drive = 1.25f;
        // 0x423500, the sharp corner (section 123; the chaser's flag +8
        // clear, a rabbit list): the front more than 90 degrees off the nose
        // (0x78e9ec), or more than 0.232 pi (0x7a148c) with the point more
        // than 0.1167 pi (0x7a1490) off on the same side, for more than 1
        // (0x7a145c) updates running (+0x40): the mode +0x41. In it the
        // wheel is at full lock against e (+-1, no 0.25 a step), the drive
        // -1 above 25 (0x78e90c), 0 above 7.5 (0x78e924), else 1 with the
        // brake 1; it ends when the car slips more than 0.002 v (0x7a1494)
        // above 7.5, or when the front is within 0.4 (0.1273 pi, 0x7a1498)
        // of the nose
        if (!c.path.empty()) {
            if (absFront > 1.57079637f ||
                (absFront > 0.231999993f * kPi && absE > 0.116666667f * kPi && frontOff * e > 0.0f)) {
                if (c.cornerCount > 1) c.cornerMode = true;
                else ++c.cornerCount;
            } else {
                c.cornerCount = 0;
            }
        }
        if (c.cornerMode) {
            want = e >= 0.0f ? -1.0f : 1.0f;
            c.chaseSteer = want;
            drive = speed > 25.0f ? -1.0f : speed > 7.5f ? 0.0f : 1.0f;
            if (!(speed > 7.5f)) brake = 1.0f;
            if (0.00200000009f * speed < absSlip && speed > 7.5f) c.cornerMode = false, c.cornerCount = 0;
            if (0.127323955f * kPi > absFront) c.cornerMode = false, c.cornerCount = 0;
        }
    }
    // 0x423643: the wheel moves 0.25 an update at most, within 1.1
    c.chaseSteer = Clamp(Clamp(want, c.chaseSteer - 0.25f, c.chaseSteer + 0.25f), -1.1f, 1.1f);
    float steer = c.chaseSteer;
    bool handbrake = false;
    // 0x4236b0, on the target (within 1 m): no brake; slower than 2 (|v x
    // -0.025| < 0.05, 0x78edd4 / 0x78ef28): no drive, the wheels straight,
    // the handbrake; slower than 0.5 (0x78e864): those controls and
    // nothing more this update (the arrival flag +0x19 under 0.05)
    if (d2t < 1.0f) {
        brake = 0.0f;
        if (std::fabs(speed * -0.025f) < 0.05f) {
            drive = 0.0f, steer = 0.0f, handbrake = true;
            if (std::fabs(speed) < 0.5f) {
                c.controls[0] = c.controls[1] = c.controls[2] = c.controls[3] = c.controls[4] = 0;
                c.handbrake = true;
                if (std::fabs(speed) < 0.05f) c.arrived = true;  // 0x423788 / 0x42379b (0x78e86c)
                return;
            }
        }
    }
    // 0x423873: the escapes near the target (section 124): straight back
    // (+0x5f) or straight on (+0x5e), no handbrake, until it is further
    // than 60 squared (0x71be0c)
    if (c.backOut) {
        handbrake = false, drive = -1.0f, steer = 0.0f;
        if (d2t > 60.0f) c.backOut = false;
    }
    if (c.pushOut) {
        handbrake = false, drive = 1.0f, steer = 0.0f;
        if (d2t > 60.0f) c.pushOut = false;
    }
    // the controls (0x423924, the driver's +4 vtbl+4, then the slot
    // 0x4fbaa0, neither limits them): drive x +0x88 and the wheel x +0x8c
    // of the target's record (taken as 1), the brake, the handbrake
    c.controls[0] = drive;
    c.controls[1] = steer;
    c.controls[2] = brake;
    c.controls[3] = c.controls[4] = 0;
    c.handbrake = handbrake;
    // 0x423927, the stuck test (section 124), unless an escape is on:
    // slower than 2.5 (0x78e928), or than 7.5 (0x78e924) within 5 m of the
    // target (25, 0x78e90c), for 7 updates (+0x42) with the drive summed
    // (+0x44); then a speed changed by less than 1260 / mass (0x78ef18 x
    // +4; 63 with the flag +8) since the first is stuck: summed drive under
    // -0.5 (0x78eabc), near the target straight on, else the follower
    // starts on for 48 updates; over 0.5, near straight back, else it
    // starts back; either way 0x421eb0: the rabbit 0.3125 s ahead
    // (0x78ee4c) with the car's velocity, |speed| and heading, its list
    // cleared, no controls until a new way. Anything else starts the count
    // again from this speed (+0x48)
    if (!c.startsOn && !c.startsBack && !c.pushOut && !c.backOut) {
        const float av = std::fabs(speed);
        bool restart = true;
        if (av < 2.5f || (av < 7.5f && d2t < 25.0f)) {
            if (c.stuckCount <= 6) {
                ++c.stuckCount;
                c.stuckDrive = drive + c.stuckDrive;
                restart = false;
            } else if (std::fabs(speed - c.stuckSpeed) < c.invMass * 1260.0f) {
                if (c.stuckDrive < -0.5f) {
                    if (d2t < 25.0f) c.pushOut = true, c.backOut = false;
                    else c.startsOn = true, c.startsOnLeft = 0xf0;
                } else if (c.stuckDrive > 0.5f) {
                    if (d2t < 25.0f) c.backOut = true, c.pushOut = false;
                    else c.startsBack = true, c.startsBackLeft = 0xf0;
                }
                c.rabbit[0] = body.vel[0] * 0.3125f + pos[0];
                c.rabbit[1] = body.vel[2] * 0.3125f + pos[2];
                c.rabbitVel[0] = body.vel[0], c.rabbitVel[1] = body.vel[2];
                c.rabbitSpeed = av;
                c.rabbitHeading = heading;
                c.path.clear(), c.pathSector.clear(), c.pathAt = 0;
                c.waitPath = true;
                if (log && stuckLog_ < 60) {
                    ++stuckLog_;
                    log("Police: car (vehicle %d) at (%.1f %.1f) is stuck (drive %.1f over 7 updates, %.1f m/s): %s",
                        c.model->data->id, pos[0], pos[2], c.stuckDrive, speed,
                        c.pushOut ? "straight on" : c.backOut ? "straight back" : c.startsOn ? "a way on" :
                        c.startsBack ? "a way back" : "a new way");
                }
            }
        }
        if (restart) c.stuckCount = 0, c.stuckDrive = 0, c.stuckSpeed = speed;
    }
    // 0x423ae3: the start timers, 5 less an update
    if (c.startsOnLeft && (c.startsOnLeft -= 5) == 0) c.startsOn = false;
    if (c.startsBackLeft && (c.startsBackLeft -= 5) == 0) c.startsBack = false;
}

// --------------------------------------------------------------- tick --

void Traffic::PairsWith(CarWorld& car, bool playerIn)
{
    const float r = car.shapes.empty() ? 3.0f : std::sqrt(Dot3(car.shapes[0].size, car.shapes[0].size));
    for (const auto& c : cars) {
        const float d[3] = { c->world.body.pos[0] - car.body.pos[0], c->world.body.pos[1] - car.body.pos[1],
                             c->world.body.pos[2] - car.body.pos[2] };
        const float reach = r + c->model->radius + 1.0f;
        float J[3] = {};
        if (Dot3(d, d) >= reach * reach || !car.PairWith(c->world, J)) continue;
        if (onPlayerHit && playerIn) onPlayerHit(*c, J);
        const bool again = c->age - c->touched < 120;
        c->touched = c->age;
        if (!again && ++hits <= 60 && log)
            log("Traffic: the player's car (%.1f m/s) and vehicle %d (%.1f m/s%s) touch at (%.1f %.1f)",
                std::sqrt(Dot3(car.body.vel, car.body.vel)), c->model->data->id,
                std::sqrt(Dot3(c->world.body.vel, c->world.body.vel)), c->parked ? ", parked" : "",
                c->world.body.pos[0], c->world.body.pos[2]);
    }
}

// The character stands at the seat point (0x4c49a0). Across the bullet's way
// from there: within 0.3 m, from 1 m below to 0.5 m above, or the head, within
// 0.15 m, 0.45 to 0.7 m above and less than 30 m away.
TrafficCar* Traffic::DriverOnRay(const float from[3], const float dir[3], float& distance) const
{
    TrafficCar* who = nullptr;
    for (const auto& c : cars) {
        if (c->driver.character < 0) continue;
        const float* b = &c->world.body.matrix[0][0];
        const float* seat = c->model->data->seat;
        float at[3], to[3];
        for (int k = 0; k < 3; ++k) at[k] = b[12 + k] + seat[0] * b[k] + seat[1] * b[4 + k] + seat[2] * b[8 + k];
        if (c->driver.exit >= 0) {
            float frame[16];
            ExitFrame(*c, b, frame);
            memcpy(at, frame + 12, sizeof(at));
        }
        for (int k = 0; k < 3; ++k) to[k] = at[k] - from[k];
        const float t = Dot3(to, dir);
        if (t < 0 || (who && t >= distance)) continue;
        const float x = from[0] + dir[0] * t - at[0], y = from[1] + dir[1] * t - at[1], z = from[2] + dir[2] * t - at[2];
        const float off = x * x + z * z;
        const bool head = t < 30.0f && y > 0.45f && y < 0.7f && off < 0.0225f;
        if (!head && (y < -1.0f || y > 0.5f || off > 0.09f)) continue;
        who = c.get();
        distance = t;
    }
    return who;
}

void Traffic::Kill(TrafficCar& c, const char* how)
{
    if (c.driver.character < 0 || c.driver.dead || c.driver.safe) return;
    c.driver.dead = true;
    if (log && moodLog_ < 100) {
        ++moodLog_;
        log("Traffic: the driver of vehicle %d is killed by %s at (%.1f %.1f), hardest hit %.0f kg m/s, %.1f m/s", c.model->data->id,
            how, c.world.body.pos[0], c.world.body.pos[2], std::sqrt(c.world.hardest), c.Speed());
    }
    if (c.driver.exit >= 0) FinishExit(c);  // falls beside the car (stand-in)
}

// -------------------------------------------------------- getting out --

// 0x410e10, every 40 ticks. 1: the car stands off its way, or is broken, for
// longer than the driver's patience; 3: somebody 3 to 40 m ahead has a gun in
// hand.
int Traffic::WantsOut(TrafficCar& c) const
{
    const Driver& d = c.driver;
    if (c.police || d.character < 0 || d.dead || d.exit >= 0 || !c.mayLeave) return 0;
    const float speed = std::sqrt(Dot3(c.world.body.vel, c.world.body.vel));
    if (((c.offRoute && !d.special) || c.world.hardest > kStops) && speed < 0.3f) {
        c.patience -= 1.0f / 3.0f;
        if (c.patience <= 0) return 1;
    }
    if (!armed_ || d.special || speed >= 1.0f) return 0;
    const float to[3] = { armedAt_[0] - c.world.body.pos[0], armedAt_[1] - c.world.body.pos[1],
                          armedAt_[2] - c.world.body.pos[2] };
    const float d2 = Dot3(to, to);
    return d2 > kGunNear2 && d2 < kGunFar2 && Dot3(to, &c.world.body.matrix[2][0]) > 0 ? 3 : 0;
}

// 0x4ca4d0 and 0x40be40: the car is no longer one of the driving ones, also
// when its driver cannot open a door and stays inside. (The handbrake of a
// car left alone is a stand-in.)
void Traffic::Leave(TrafficCar& c, int reason, const TrafficPlayer& player)
{
    // 0x4d1370 refuses above 0.8 m/s (here: asked again 40 ticks later)
    if (std::sqrt(Dot3(c.world.body.vel, c.world.body.vel)) > 0.8f) return;
    Block(c, -1);
    c.abandoned = true;
    for (float& x : c.controls) x = 0;
    c.handbrake = true;
    const char* how = ExitWay(c, player);
    const VehicleData& v = *c.model->data;
    Driver& d = c.driver;
    const bool door = d.door;
    if (how) {
        d.exit = 0;
        d.exitTime = 0;
        ++gotOut;
    } else {
        c.door = CarDoor();
    }
    if (log && moodLog_ < 100) {
        ++moodLog_;
        log("Traffic: the driver of vehicle %d %s%s%s at (%.1f %.1f), reason %d (%s), seat kind %d", v.id,
            how ? "gets out " : "finds no way out", how ? how : "", how && !door ? ", without a door" : "",
            c.world.body.pos[0], c.world.body.pos[2], reason,
            reason == 3 ? "a gun ahead" : c.world.hardest > kStops ? "broken" : "off its way", c.model->drive);
    }
}

void Traffic::Take(TrafficCar& c)
{
    Block(c, -1);
    c.player = true;
    c.abandoned = true;
    if (c.mode == 3) {  // the release's factors (0x424d50), as CrewOut
        c.world.car.SetDriveScale(1.0f), c.world.car.SetGripScale(1.0f);
        c.world.car.SetChaseMass(false);
        c.world.car.SetChaseDrive(false);
    }
    if (c.police) c.mode = 5, c.crewOut = true;
    for (float& x : c.controls) x = 0;
    c.handbrake = true;
}

void Traffic::Give(TrafficCar& c)
{
    c.player = false;
    // an officer may come back to his car: it waits for him as after CrewOut
    if (c.police && !c.roadBlock) c.abandoned = false;
    for (float& x : c.controls) x = 0;
    c.handbrake = true;
}

void Traffic::ThrowOut(TrafficCar& c, bool pulled, const TrafficPlayer& player)
{
    Driver& d = c.driver;
    if (d.character < 0 || d.exit >= 0 || !drivers) return;
    d.enter = -1;
    d.own = false;
    d.thrown = true;
    const char* how = pulled ? nullptr : ExitWay(c, player);
    if (!how) {
        d.forced = true;
        d.right = d.roof = d.door = false;
        Room(c, player);  // for the clips' height above the ground only
    }
    d.exit = 0;
    d.exitTime = 0;
    ++gotOut;
    if (log)
        log("Traffic: the %sdriver of vehicle %d is put out by the player at (%.1f %.1f), %s", d.dead ? "dead " : "", c.model->data->id,
            c.world.body.pos[0], c.world.body.pos[2], how ? how : "pulled");
}

// 0x4d2180's way out: on the roof, else by the left side, else the right;
// nullptr: none (no room, or a clip missing). Sets the driver's side, door
// and roof, and the car's door.
const char* Traffic::ExitWay(TrafficCar& c, const TrafficPlayer& player)
{
    const VehicleData& v = *c.model->data;
    Driver& d = c.driver;
    const char* how = nullptr;
    // 0x4d2180: on its roof (the up axis' y below 0.5) one crawls out,
    // 0x61..0x63, not by a side and without the door
    d.roof = c.world.body.matrix[1][1] < 0.5f;
    if (d.roof) {
        d.right = false;
        d.door = false;
        c.door = CarDoor();
        bool whole = true;
        for (int k = 0; Drivers::ExitClip(d, k) >= 0; ++k) whole = whole && drivers->ExitLength(d, c.model->drive, k) > 0;
        if (whole && Room(c, player)) how = "crawling, the car on its roof";
    }
    for (int side = 0; side < 2 && !how && !d.roof; ++side) {
        d.right = side != 0;
        c.door = CarDoor::Find(v, d.right ? CarDoor::kRight : CarDoor::kLeft);
        d.door = c.door.Open(v, c.world.damage.records) <= kDoorGone;
        if (!d.door) c.door = CarDoor();
        bool whole = true;
        for (int k = 0; Drivers::ExitClip(d, k) >= 0; ++k) whole = whole && drivers->ExitLength(d, c.model->drive, k) > 0;
        if (whole && Room(c, player)) how = d.right ? "by the right side" : "by the left side";
    }
    return how;
}

void DisableClock::Tick(float upY, bool wheelDown, float speed)
{
    const float dt = 1.0f / 120.0f;  // 0x78e8d4
    side = upY < 0.17365f ? side + dt : 0.0f;
    if (wheelDown || speed > 1.0f) {
        ground += dt;
        if (ground > 3.0f) strand = 0, ground = 0;  // 0x4b274a (0x78e964)
    } else {
        strand += dt;
        ground = 0;
    }
}

TrafficCar* Traffic::BySerial(int serial) const
{
    for (const auto& c : cars)
        if (c->serial == serial) return c.get();
    return nullptr;
}

bool Traffic::CrewOut(TrafficCar& c, bool driver, const TrafficPlayer& player)
{
    const char* what = nullptr;
    // the exit's tick 0x4d1370 refuses above 0.8 m/s, for every seat (the
    // order comes again: section 129)
    if (std::sqrt(Dot3(c.world.body.vel, c.world.body.vel)) > 0.8f) return false;
    if (driver) {
        Driver& d = c.driver;
        if (c.crewOut || d.character < 0 || d.dead || d.exit >= 0 || !drivers) return false;
        const char* how = ExitWay(c, player);
        if (!how) {
            c.door = CarDoor();
            what = "the driver finds no way out";
        } else {
            d.exit = 0;
            d.exitTime = 0;
            // out of the chase (the release's factors, 0x424d50) and standing
            if (c.mode == 3) {
                c.world.car.SetDriveScale(1.0f), c.world.car.SetGripScale(1.0f);
                c.world.car.SetChaseMass(false);
                c.world.car.SetChaseDrive(false);
            }
            c.mode = 5;
            c.crewOut = true;
            Block(c, -1);
            for (float& x : c.controls) x = 0;
            c.handbrake = true;
            what = how;
        }
    } else {
        // section 129: the second officer (seat 1) by his own door, the
        // right (0x4d2180: door 0x20 for seat 1; seat == the seat sat in, so
        // no shuffle: eAct_ExitVehicle_Rhs_Start, _Reach_Door, _Close_Door,
        // or _No_Door, of eADrive_Passenger_Sedan); the room as the driver's
        // (0x4d25b0). On its roof: none (a stand-in: the crawl from his seat)
        Driver& s = c.passenger;
        if (s.character < 0 || s.dead || s.exit >= 0 || !drivers || !c.model->data->hasPassenger) return false;
        const VehicleData& v = *c.model->data;
        s.right = s.own = true;
        s.roof = false;
        c.door2 = CarDoor::Find(v, CarDoor::kRight);
        s.door = c.door2.Open(v, c.world.damage.records) <= kDoorGone;
        if (!s.door) c.door2 = CarDoor();
        bool whole = c.world.body.matrix[1][1] >= 0.5f;
        for (int k = 0; whole && Drivers::ExitClip(s, k) >= 0; ++k) whole = drivers->ExitLength(s, kDriveSedan, k) > 0;
        if (!whole || !Room(c, player, true)) {
            c.door2 = CarDoor();
            what = "the second officer finds no way out";
        } else {
            s.exit = 0;
            s.exitTime = 0;
            what = s.door ? "the second officer gets out by the right side" : "the second officer gets out by the right side, without a door";
        }
    }
    if (log)
        log("Police: car (vehicle %d) at (%.1f %.1f): %s%s", c.model->data->id, c.world.body.pos[0], c.world.body.pos[2],
            driver && what && c.crewOut ? "the driver gets out " : "", what ? what : "");
    return c.crewOut || !driver;
}

bool Traffic::CrewIn(int serial, int character, const float pos[3], float heading)
{
    TrafficCar* c = BySerial(serial);
    if (!c || c->player || !c->crewOut || c->driver.character >= 0 || c->driver.exit >= 0) return false;
    SitAt(*c, character, pos, heading, false);
    if (log)
        log("Police: an officer gets into his car (vehicle %d)%s, %.2f m and %.2f rad off the clips' start", c->model->data->id,
            c->driver.open ? " by the open door" : "", std::sqrt(Dot3(c->driver.enterFrom, c->driver.enterFrom)),
            c->driver.enterFrom[3]);
    return true;
}

bool Traffic::BackIn(int serial, int character, const float pos[3], float heading, bool seated)
{
    TrafficCar* c = BySerial(serial);
    if (!c || c->driver.character >= 0 || c->driver.exit >= 0) return false;
    SitAt(*c, character, pos, heading, seated);
    c->driver.special = c->driver.tried = true;
    if (log)
        log("Traffic: the special driver gets back into vehicle %d%s, %.2f m and %.2f rad off the clips' start", c->model->data->id,
            seated ? ", the player in it" : c->driver.open ? " by the open door" : "",
            std::sqrt(Dot3(c->driver.enterFrom, c->driver.enterFrom)), c->driver.enterFrom[3]);
    return true;
}

// The first clip of getting in by the left door.
void Traffic::SitAt(TrafficCar& car, int character, const float pos[3], float heading, bool victim)
{
    TrafficCar* c = &car;
    const VehicleData& v = *c->model->data;
    c->driver = Driver();
    Driver& d = c->driver;
    d.character = character;
    d.victim = victim;
    // 0x4cf720: the door hung open (beyond 0.3, 0x78ea00) or gone: from
    // 0x3c, but not when somebody sits there
    c->door = CarDoor::Find(v, CarDoor::kLeft);
    d.open = c->door.Open(v, c->world.damage.records) > kDoorGone;
    if (d.open) c->door = CarDoor();
    d.open = d.open && !victim;
    d.enter = 0;
    d.enterTime = 0;
    // where he stood and his heading, less the clips' start (blended away)
    float seat[16], local[2] = { 0.77f, -0.66f }, yaw = 0;
    SeatFrame(*c, &c->world.body.matrix[0][0], seat);
    if (drivers) drivers->EnterStart(c->model->drive, d.open, local, &yaw);
    for (int k = 0; k < 3; ++k) d.enterFrom[k] = pos[k] - (seat[12 + k] + local[0] * seat[k] + local[1] * seat[8 + k]);
    d.enterFrom[1] = 0;  // the clips keep their own height
    float turn = heading - std::atan2(seat[8], seat[10]) - yaw;
    while (turn > kPi) turn -= 2 * kPi;
    while (turn < -kPi) turn += 2 * kPi;
    d.enterFrom[3] = turn;
    d.enterLeft = 1;
    if (!drivers || drivers->EnterClip(d, c->model->drive, 0) < 0) d.enter = 99;  // no clips: in at once
}

bool Traffic::DoorPoint(int serial, float at[3], float& heading, bool taken) const
{
    const TrafficCar* c = BySerial(serial);
    if (!c || (c->player && !taken)) return false;
    // section 129: the getting-in clips' start in the seat's frame (as
    // OnFoot::DoorPoint), facing along the car as they begin
    const float* b = &c->world.body.matrix[0][0];
    float seat[16], local[2] = { 0.77f, -0.66f }, yaw = 0;
    SeatFrame(*c, b, seat);
    const VehicleData& v = *c->model->data;
    const CarDoor door = CarDoor::Find(v, CarDoor::kLeft);
    if (drivers)
        drivers->EnterStart(c->model->drive, !c->player && door.Open(v, c->world.damage.records) > kDoorGone, local, &yaw);
    for (int k = 0; k < 3; ++k) at[k] = seat[12 + k] + local[0] * seat[k] + local[1] * seat[8 + k];
    const float start[3] = { at[0], at[1] + 2.0f, at[2] }, down[3] = { 0, -1, 0 };
    CollisionWorld::Hit hit;
    if (collision && collision->Cast(ground, start, down, 5.0f, hit)) at[1] = start[1] - hit.distance;
    heading = std::atan2(seat[8], seat[10]) + yaw;
    return true;
}

// The hips after path, along level axes (the car's heading only). k, 0..1:
// how much of the car's lean is lost and of exitShift added. On the roof
// the way starts on the ground below the seat and the axes are level from
// the start (0x4d2ba0 with param 4: no lean to lose).
static void ExitPlace(const TrafficCar& c, const float car[16], const float path[3], float k, float frame[16],
                      bool second = false)
{
    // the second officer from his own seat (section 129)
    const float* s = second ? c.model->data->passenger : c.model->data->seat;
    const float heading = std::atan2(car[8], car[10]), sn = std::sin(heading), cs = std::cos(heading);
    for (int j = 0; j < 3; ++j) frame[12 + j] = car[12 + j] + s[0] * car[j] + s[1] * car[4 + j] + s[2] * car[8 + j];
    if (!second && c.driver.roof) {
        if (c.groundStart) frame[13] = c.startGround;
        k = 1.0f;
    }
    frame[12] += path[0] * cs + path[2] * sn;
    frame[13] += path[1] + c.exitShift * k;
    frame[14] += path[2] * cs - path[0] * sn;
    float up[3] = { car[4] * (1 - k), car[5] * (1 - k) + k, car[6] * (1 - k) };
    const float n = std::sqrt(Dot3(up, up));
    for (float& x : up) x /= n;
    const float ahead[3] = { sn, 0, cs }, along = Dot3(up, ahead);
    float z[3];
    for (int j = 0; j < 3; ++j) z[j] = ahead[j] - up[j] * along;
    const float l = std::sqrt(Dot3(z, z));
    for (float& x : z) x /= l;
    const float x[3] = { up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0] };
    for (int j = 0; j < 3; ++j) frame[j] = x[j], frame[4 + j] = up[j], frame[8 + j] = z[j];
    frame[3] = frame[7] = frame[11] = 0;
    frame[15] = 1;
}

// The way between the seats, to the left, up and ahead.
static void Across(const VehicleData& v, float out[3])
{
    for (int k = 0; k < 3; ++k) out[k] = v.hasPassenger ? v.passenger[k] - v.seat[k] : k == 0 ? -2.0f * v.seat[0] : 0.0f;
}

// 0x4d25b0, a car on its roof (row1.y < 0.5, the kind of exit not 5): after
// the ground ray (0x4d2b00) the person's shape is tried once, then nothing
// else (no place beside the door, no other test).
// - A level frame (0x417d10, 0x41ea80 = b x a, 0x417ea0): row1 = (0, 1, 0);
//   when the car's z axis has y <= 0.9 (0x78e9c4): row0 = up x z, row2 =
//   row0 x up (the car's heading); else row0 = up x z, row2 = up x -x.
// - The place: the person (in the seat) at y = ground + 1.1 (0x78e9c8), plus
//   (-1.238, 0, 0.7875) in that frame (0x605119 = vector x matrix); that is
//   beside the car on the seat's side, a little ahead.
// - The shape (0x4bc480 defaults; 0x4c74e0 -> 0x5a1930, mask 0x17f): a
//   capsule of radius 0.4 and length 1.3 at y + 0.05, swept 1.4125 m down;
//   no room when it starts inside something (result kind 2, +0x28).
// Stand-in for the capsule: rays of that radius (inflate 0.4), started at
// three heights over its length, hit at 0 = inside; and the cars' boxes
// widened by 0.4 at those points.
bool Traffic::RoofRoom(const float car[16], const float seat[3], float groundY, const CarWorld* self,
                       const CarWorld* playerCar, float place[3]) const
{
    const float* x = car;
    const float* z = car + 8;
    auto level = [](float a, float b, float out[3]) {
        const float n = std::sqrt(a * a + b * b);
        out[0] = n > 1e-6f ? a / n : 0.0f, out[1] = 0, out[2] = n > 1e-6f ? b / n : 0.0f;
    };
    float row0[3], row2[3];
    level(z[2], -z[0], row0);  // up x z = (z.z, 0, -z.x)
    if (z[1] <= 0.9f)
        level(-row0[2], row0[0], row2);  // row0 x up = (-row0.z, 0, row0.x)
    else
        level(-x[2], x[0], row2);  // up x -x = (-x.z, 0, x.x)
    for (int k = 0; k < 3; ++k) place[k] = seat[k] - 1.238f * row0[k] + 0.7875f * row2[k];
    place[1] = groundY + 1.1f;
    if (!collision) return true;
    static const float kHeights[3] = { -0.6f, 0.05f, 0.7f };  // over the capsule, about its middle
    const float down[3] = { 0, -1, 0 };
    CollisionWorld::Hit h;
    for (float dy : kHeights) {
        const float from[3] = { place[0], place[1] + dy, place[2] };
        if (collision->Ray(from, down, 0.01f, h, 0.4f) && h.distance <= 0.0f) return false;
    }
    auto inside = [&](const CarWorld& w) {
        for (const VehicleData::Shape& shape : w.shapes) {
            if (shape.type != 0) continue;
            float m[16];
            Mul(shape.local, &w.body.matrix[0][0], m);
            for (float dy : kHeights) {
                const float d[3] = { place[0] - m[12], place[1] + dy - m[13], place[2] - m[14] };
                if (std::fabs(Dot3(d, m)) < shape.size[0] + 0.4f && std::fabs(Dot3(d, m + 4)) < shape.size[1] + 0.4f &&
                    std::fabs(Dot3(d, m + 8)) < shape.size[2] + 0.4f) return true;
            }
        }
        return false;
    };
    for (const auto& o : cars)
        if (inside(o->world)) return false;
    if (playerCar && playerCar != self && inside(*playerCar)) return false;
    if (self && !std::any_of(cars.begin(), cars.end(), [&](const auto& o) { return &o->world == self; }) && inside(*self))
        return false;
    return true;
}

// 0x4d25b0: ground to stand on, nobody and nothing there, and nothing beside
// the door. (Rays and boxes in place of the game's shapes.) The place
// (0x50d4f0) is a fixed one beside the seat and only looked at: nobody is led
// to it.
bool Traffic::Room(TrafficCar& c, const TrafficPlayer& player, bool second) const
{
    if (!collision) return false;
    const Driver& who = second ? c.passenger : c.driver;
    const int kind = second ? int(kDriveSedan) : c.model->drive;  // eADrive_Passenger_Sedan's clips
    int last = 0;
    while (Drivers::ExitClip(who, last + 1) >= 0) ++last;
    const VehicleData& v = *c.model->data;
    const bool right = who.right;
    float across[3], path[3], frame[16];
    Across(v, across);
    c.exitShift = 0;
    const float* b = &c.world.body.matrix[0][0];
    drivers->ExitPath(who, kind, across, last, 1e9f, path);
    // where the clips end: their height comes from the ground there
    const float height = drivers->ExitHeight(who, kind);
    const float down[3] = { 0, -1, 0 };
    CollisionWorld::Hit h;
    c.groundStart = false;
    if (!second && c.driver.roof) {
        // 0x4d25b0 / 0x4d2b00: the ground below the person in the seat, a
        // ray of 100 m (mask 0x17f); none: no way out
        float at[3];
        for (int k = 0; k < 3; ++k) at[k] = b[12 + k] + v.seat[0] * b[k] + v.seat[1] * b[4 + k] + v.seat[2] * b[8 + k];
        if (!collision->Cast(ground, at, down, 100.0f, h)) return false;
        c.groundStart = true;
        c.startGround = at[1] - h.distance;
    }
    ExitPlace(c, b, path, 1.0f, frame, second);
    if (!second && c.driver.roof) {
        // the clips' end onto the ground where it is found (else as they are)
        if (collision->Cast(ground, frame + 12, down, height + 1.5f, h)) c.exitShift = height - h.distance;
        float seatAt[3], place[3];
        for (int k = 0; k < 3; ++k) seatAt[k] = b[12 + k] + v.seat[0] * b[k] + v.seat[1] * b[4 + k] + v.seat[2] * b[8 + k];
        const bool room = RoofRoom(b, seatAt, c.startGround, &c.world, player.car, place);
        if (log)
            log("Traffic: vehicle %d on its roof: the shape tried at (%.1f %.2f %.1f), %s", v.id, place[0], place[1],
                place[2], room ? "room" : "no room");
        return room;
    }
    if (!collision->Cast(ground, frame + 12, down, height + 1.5f, h) || h.distance < height - 0.75f) return false;
    c.exitShift = height - h.distance;
    // the place beside the seat
    static const float kStand[5][3] = { { 1.2f, 0.55f, -0.64f }, { 1.2f, 0.55f, -0.64f }, { 1.2f, 0.55f, -0.64f },
                                        { 1.2f, 0, -0.4f }, { 1.3f, -0.5f, -0.4f } };
    const float* side = kStand[c.model->drive >= 1 && c.model->drive <= 4 ? c.model->drive : 0];
    float seat[3], foot[3];
    const float local[3] = { v.seat[0] + (right ? across[0] : 0.0f), v.seat[1] + (right ? across[1] : 0.0f),
                             v.seat[2] + (right ? across[2] : 0.0f) };
    for (int k = 0; k < 3; ++k) {
        seat[k] = b[12 + k] + local[0] * b[k] + local[1] * b[4 + k] + local[2] * b[8 + k];
        foot[k] = seat[k] + (right ? -side[0] : side[0]) * b[k] + side[1] * b[4 + k] + side[2] * b[8 + k];
    }
    if (!collision->Cast(ground, foot, down, 3.0f, h)) return false;
    foot[1] -= h.distance;
    for (int i = 0; i < 8; ++i) {
        const float a = float(i) * kPi * 0.25f, dir[3] = { std::sin(a), 0, std::cos(a) };
        const float from[3] = { foot[0], foot[1] + (i & 1 ? 1.4f : 0.7f), foot[2] };
        if (collision->Ray(from, dir, 0.3f, h)) return false;
    }
    // the door's way, from the seat out and over
    float out[3] = { foot[0] - seat[0], 0, foot[2] - seat[2] };
    const float reach = std::sqrt(Dot3(out, out));
    if (reach > 0.01f) {
        for (float& x : out) x /= reach;
        const float from[3] = { seat[0], foot[1] + 0.9f, seat[2] };
        if (collision->Ray(from, out, reach + 0.2f, h)) return false;
    }
    auto inside = [&](const CarWorld& car) {
        for (const VehicleData::Shape& shape : car.shapes) {
            if (shape.type != 0) continue;
            float m[16];
            Mul(shape.local, &car.body.matrix[0][0], m);
            const float d[3] = { foot[0] - m[12], foot[1] + 0.9f - m[13], foot[2] - m[14] };
            if (std::fabs(Dot3(d, m)) < shape.size[0] + 0.3f && std::fabs(Dot3(d, m + 4)) < shape.size[1] + 0.8f &&
                std::fabs(Dot3(d, m + 8)) < shape.size[2] + 0.3f) return true;
        }
        return false;
    };
    for (const auto& o : cars)
        if (o.get() != &c && inside(o->world)) return false;
    if (player.car && inside(*player.car)) return false;
    if (player.onFoot) {
        const float d[3] = { player.foot[0] - foot[0], player.foot[1] - foot[1], player.foot[2] - foot[2] };
        if (Dot3(d, d) < 0.16f) return false;
    }
    return !occupied || !occupied(foot);
}

// 0x4d2ba0: all the clips but the first keep their own heights above the
// ground at the end; what the seat is off is made up for during the first.
// (Evenly, and the lean with it: stand-ins.)
void Traffic::ExitFrame(const TrafficCar& c, const float car[16], float frame[16], bool second) const
{
    const Driver& d = second ? c.passenger : c.driver;
    const int kind = second ? int(kDriveSedan) : c.model->drive;
    const float length = drivers->ExitLength(d, kind, 0);
    float across[3], path[3];
    Across(*c.model->data, across);
    drivers->ExitPath(d, kind, across, d.exit, d.exitTime, path);
    ExitPlace(c, car, path, d.exit > 0 || length <= 0 ? 1.0f : Clamp(d.exitTime / length, 0.0f, 1.0f), frame, second);
}

void Traffic::StepExit(TrafficCar& c, bool second)
{
    Driver& d = second ? c.passenger : c.driver;
    CarDoor& door = second ? c.door2 : c.door;
    const int kind = second ? int(kDriveSedan) : c.model->drive;
    if (d.exitTime == 0) {  // a clip begins
        const int clip = Drivers::ExitClip(d, d.exit);
        if (clip == 1) door.Clip(d.right ? 0x55 : 0x43);
        if (clip == 3) door.Clip(d.right ? 0x57 : 0x45);
        // 0x4d1e3e: the opening sound with the door, unless it is missing or
        // open (then the door has no part)
        if (clip == 1 && door.part >= 0 && doorSound) doorSound(c, false);
    }
    d.exitTime += 1.0f / 120.0f;
    if (d.exitTime < drivers->ExitLength(d, kind, d.exit)) return;
    // 0x4d1f7d: the slam when 0x45 / 0x57 ends
    if (Drivers::ExitClip(d, d.exit) == 3 && doorSound) doorSound(c, true);
    if (Drivers::ExitClip(d, d.exit + 1) < 0) {
        FinishExit(c, second);
        return;
    }
    ++d.exit;
    d.exitTime = 0;
}

void Traffic::FinishExit(TrafficCar& c, bool second)
{
    Driver& d = second ? c.passenger : c.driver;
    float frame[16];
    ExitFrame(c, &c.world.body.matrix[0][0], frame, second);
    TrafficLeaver l;
    l.character = d.character;
    l.dead = d.dead;
    for (int k = 0; k < 3; ++k) l.pos[k] = frame[12 + k];
    l.pos[1] -= drivers->ExitHeight(d, second ? int(kDriveSedan) : c.model->drive);
    l.heading = std::atan2(frame[8], frame[10]);
    // section 127: the driver, personality 3; the second officer 4
    if (c.police) l.officer = second ? 4 : 3, l.car = c.serial;
    if (!second) l.script = c.script;
    if (!second && !c.police && d.special) l.special = true, l.thrown = d.thrown, l.tried = d.tried, l.car = c.serial;
    l.lying = drivers->Lying(d, second ? int(kDriveSedan) : c.model->drive);
    left.push_back(l);
    if (log && second)
        log("Police: car (vehicle %d): the second officer is out at (%.1f %.2f %.1f)", c.model->data->id, l.pos[0], l.pos[1],
            l.pos[2]);
    d = Driver();
}

// 0x4cf720's sequence for an officer at his door (section 129): each clip
// to its end; the door opens with 0x3a and shuts with 0x3d (0x4cfa70), the
// opening sound with 0x3a, the slam when 0x3d ends (0x4cfa13). Seated, the
// car patrols again.
void Traffic::StepEnter(TrafficCar& c)
{
    Driver& d = c.driver;
    const int kind = c.model->drive;
    const int clip = drivers->EnterClip(d, kind, d.enter);
    if (d.enterTime == 0) {
        if (clip == 1 || clip == 4) c.door.Clip(0x39 + clip);
        if (clip == 1 && c.door.part >= 0 && doorSound) doorSound(c, false);
        if (clip == 5 && !(onHijack && onHijack(c))) {  // the seat is free by now
            ++d.enter;
            return;
        }
    }
    d.enterTime += 1.0f / 120.0f;
    d.enterLeft = std::max(0.0f, d.enterLeft - 1.0f / 120.0f / 0.3f);
    if (clip >= 0 && d.enterTime < drivers->EnterLength(d, kind, d.enter)) return;
    if (clip == 4 && doorSound) doorSound(c, true);
    if (clip >= 0 && drivers->EnterClip(d, kind, d.enter + 1) >= 0) {
        ++d.enter;
        d.enterTime = 0;
        return;
    }
    d.enter = -1;
    d.victim = false;
    if (!c.police) {
        // Section 140: he sits there and the car stands. 0x4123f0 took it
        // off the driving cars when the player got in, and the one rule that
        // would put it back (0x411119, the car of +0xbadc) is never armed.
        c.handbrake = true;
        if (log) log("Traffic: the special driver sits in vehicle %d again at (%.1f %.1f)", c.model->data->id, c.world.body.pos[0],
                     c.world.body.pos[2]);
        return;
    }
    c.crewOut = false;
    c.handbrake = false;
    c.mode = 5;
    if (log) log("Police: an officer sits in his car (vehicle %d) at (%.1f %.1f) again", c.model->data->id, c.world.body.pos[0],
                 c.world.body.pos[2]);
}

void Traffic::SeatFrame(const TrafficCar& c, const float car[16], float seat[16]) const
{
    memcpy(seat, car, 16 * sizeof(float));
    const float* s = c.model->data->seat;
    const float y = s[1] - 0.57f;  // OnFoot::kSeatRoot
    for (int k = 0; k < 3; ++k) seat[12 + k] = car[12 + k] + s[0] * car[k] + y * car[4 + k] + s[2] * car[8 + k];
}

void Traffic::Step(const float eye[3], const TrafficPlayer& player)
{
    if (!active_) return;
    ++tick_;
    // the camera's motion, every 6 ticks (0x4da150)
    if (tick_ % 6 == 0) {
        if (haveEye_) {
            const float x = (eye[0] - lastEye_[0]) * 20.0f, z = (eye[2] - lastEye_[1]) * 20.0f;
            eyeSpeed_ = std::sqrt(x * x + z * z);
            if (eyeSpeed_ > 1e-5f) motion_[0] = x / eyeSpeed_, motion_[1] = z / eyeSpeed_;
        }
        lastEye_[0] = eye[0], lastEye_[1] = eye[2];
        haveEye_ = true;
    }
    if (tick_ % 480 == 0) roads_.TickLights(4.0f);
    for (size_t k = cars.size(); k-- > 0;) {
        const TrafficCar& c = *cars[k];
        if (c.script >= 0 || c.player) continue;  // its trigger's (scriptvehicles.cpp); the player's
        // police cars: 430 m (+0x3fc, 0x4384e0; 0x43a0e0). A crewed one is
        // taken out of the world beyond 200 m (+0x414) and made again within
        // 180 m (+0x408) at its officers' place (0x43a3c0 / 0x43a2b0): not
        // here, it stays a car (section 126)
        const float x = c.world.body.pos[0] - eye[0], z = c.world.body.pos[2] - eye[2],
                    r = (c.police ? 430.0f : density_.out) + c.model->radius;
        if (x * x + z * z > r * r || c.world.body.pos[1] < -60.0f) Remove(k);
    }
    if (tick_ % 30 == 0) Place(eye, player, false);

    cursor_ = (cursor_ + 1) % kThinkTicks;
    // 0x4255c0's cycle: +0x289 counts 0..10, then +0x28a 0..4. Chaser
    // +0x28a plans when +0x289 is 0, the next one follows then, and each
    // drives when +0x289 % 5 is its index
    const int sub = chaseTick_, turn = chaseTurn_;
    if (++chaseTick_ > 10) chaseTick_ = 0, chaseTurn_ = (chaseTurn_ + 1) % 5;
    for (const auto& c : cars) {
        if (c->parked || c->abandoned) continue;
        if (c->crewOut) {  // its driver out on foot (section 127)
            for (float& x : c->controls) x = 0;
            c->handbrake = true;
            continue;
        }
        if (c->mode == 4) {  // released: stops where it is (stand-in)
            c->controls[0] = c->Speed() > 0.5f ? -1.0f : 0.0f;
            c->controls[1] = 0;
            c->handbrake = c->Speed() <= 0.5f;
            continue;
        }
        if (c->mode == 3) {
            const int i = c->chaseIndex;
            Pursue(*c, player, sub == 0 && i == turn, sub == 0 && i == (turn + 1) % 5, i == sub % 5);
            continue;
        }
        if (((tick_ + c->slot) & 1) == 0) Track(*c);
        if (c->slot == cursor_) Drive(*c, player);
    }
    // 0x410e10 after the drivers: who is dead, and who has a gun in hand
    // (the player; nobody else carries one here). The character's place is
    // taken as 1 m above the feet.
    if (tick_ % 40 == 0) {
        for (const auto& c : cars) {
            if (c->parked) continue;
            // 0x410e10 finds the record through the 9 traffic lists
            // (0x412240, +0x724 stride 0x644); the police cars are in the
            // special list (+0x3fac, 0x4127a0), so their drivers are never
            // killed by a crash here (section 123)
            if (c->world.hardest > kKills && !c->police) Kill(*c, "the crash");
            c->dead = c->driver.dead;
            if (c->abandoned || !drivers || c->mode == 3) continue;
            if (const int reason = WantsOut(*c)) Leave(*c, reason, player);
        }
        armed_ = player.onFoot && player.armed;
        for (int k = 0; k < 3; ++k) armedAt_[k] = player.foot[k] + (k == 1 ? 1.0f : 0.0f);
    }
    for (size_t k = 0; k < cars.size(); ++k) {
        TrafficCar& c = *cars[k];
        ++c.age;
        if (c.police) {
            bool down = false;
            for (float x : c.world.wheelVis.compression) down = down || x > 0;
            c.disable.Tick(c.world.body.matrix[1][1], down, std::sqrt(Dot3(c.world.body.vel, c.world.body.vel)));
        }
        // 0x4fca10 (slot pre-tick): the light phase, +0.025 a tick, back to 0 at 2
        c.flash += 0.025f;
        if (c.flash >= 2.0f) c.flash = 0;
        c.world.debrisOwner = player.car;
        // the cars after it in the list (the player's car met them all in
        // its own step)
        c.world.onPairs = [this, k] {
            TrafficCar& a = *cars[k];
            for (size_t j = k + 1; j < cars.size(); ++j) {
                TrafficCar& b = *cars[j];
                const float d[3] = { a.world.body.pos[0] - b.world.body.pos[0], a.world.body.pos[1] - b.world.body.pos[1],
                                     a.world.body.pos[2] - b.world.body.pos[2] };
                const float reach = a.model->radius + b.model->radius + 1.0f;
                float J[3] = {};
                if (Dot3(d, d) >= reach * reach || !a.world.PairWith(b.world, J)) continue;
                if (onPlayerHit && a.player != b.player) onPlayerHit(a.player ? b : a, J);
                const bool again = b.age - b.touched < 120;
                b.touched = b.age;
                if (!again && ++hits <= 60 && log)
                    log("Traffic: vehicles %d and %d touch at (%.1f %.1f)", a.model->data->id, b.model->data->id,
                        a.world.body.pos[0], a.world.body.pos[2]);
            }
        };
        c.world.Step(c.controls, c.handbrake);
        c.world.onPairs = nullptr;
        c.door.Tick();
        c.door2.Tick();
        if (c.passenger.exit >= 0) StepExit(c, true);
        if (c.driver.exit >= 0) {
            StepExit(c);
        } else if (c.driver.enter >= 0) {
            StepEnter(c);
        } else if (c.driver.character >= 0) {
            bool grounded = false;
            for (float x : c.world.wheelVis.compression) grounded = grounded || x > 0;
            c.driver.Tick(c.world.car.OF(0x574) * 0.00153398083f, c.Speed(), c.controls[0], grounded);
        }
    }
}
