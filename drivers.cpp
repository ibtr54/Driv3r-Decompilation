#include "drivers.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

// The characters who drive: 0x4c6800(crc32 of the name), the bits 0x10 a
// car, 0x20 a heavy one, 0x10000 a motorbike, 0x20000 the special driver.
// Of all the mission files' characters, those with any of them.
const struct { uint32_t crc, flags; } kDriverFlags[] = {
    { 0x021af0c1, 0x10020 }, { 0x076eb88c, 0x10020 }, { 0x07807d16, 0x10020 }, { 0x09b548db, 0x10020 },
    { 0x10b0d246, 0x10020 }, { 0x11c25cd5, 0x10020 }, { 0x12f16281, 0x10020 }, { 0x135e6f23, 0x10020 },
    { 0x1517b105, 0x10020 }, { 0x18346b98, 0x10020 }, { 0x1944fde4, 0x10020 }, { 0x1d624ae8, 0x10020 },
    { 0x21e44478, 0x20010 }, { 0x24dd9e57, 0x30030 }, { 0x26898061, 0x30030 }, { 0x2d363e2d, 0x30030 },
    { 0x2d6bd27c, 0x10 }, { 0x3094dfdc, 0x10020 }, { 0x3340cb75, 0x10 }, { 0x342d0f6c, 0x30030 },
    { 0x3470e33d, 0x30030 }, { 0x3aab6b0f, 0x20030 }, { 0x3f92b120, 0x20030 }, { 0x432a3ffa, 0x10 },
    { 0x4447fbe3, 0x30 }, { 0x4793ef4a, 0x10020 }, { 0x518eb0f7, 0x30030 }, { 0x53874290, 0x10 },
    { 0x53daaec1, 0x20030 }, { 0x54b76ad8, 0x30030 }, { 0x5a310ebb, 0x30030 }, { 0x5a6ce2ea, 0x10 },
    { 0x5d5ccaa2, 0x20030 }, { 0x613c6bd2, 0x10020 }, { 0x629b960e, 0x10020 }, { 0x65f65217, 0x10020 },
    { 0x681351a6, 0x10020 }, { 0x685e9f17, 0x10020 }, { 0x6c72a42e, 0x10020 }, { 0x6f335b0e, 0x10020 },
    { 0x70874d80, 0x10020 }, { 0x751dc057, 0x10020 }, { 0x759c10b3, 0x10020 }, { 0x804dac5e, 0x10020 },
    { 0x861d308a, 0x10020 }, { 0x8650fe3b, 0x10020 }, { 0x8a573e99, 0x10020 }, { 0x8c95f722, 0x10020 },
    { 0x9c7e6562, 0x10020 }, { 0x9e892cac, 0x10020 }, { 0xa1f62483, 0x10020 }, { 0xa3a23ab5, 0x20030 },
    { 0xa4cffeac, 0x20010 }, { 0xa69be09a, 0x20030 }, { 0xa8ead1ae, 0x10020 }, { 0xa99d8e66, 0x10020 },
    { 0xac1cd5a4, 0x10020 }, { 0xb352ab8e, 0x30030 }, { 0xb43f6f97, 0x30 }, { 0xb8ed15c2, 0x20010 },
    { 0xba125961, 0x10020 }, { 0xbab90bf4, 0x30030 }, { 0xbc02c0ad, 0x10020 }, { 0xbdd4cfed, 0x10 },
    { 0xbf80d1db, 0x30030 }, { 0xc3385f01, 0x10 }, { 0xc4559b18, 0x30030 }, { 0xc65c697f, 0x10 },
    { 0xcad3ff7b, 0x10 }, { 0xcdbe3b62, 0x30030 }, { 0xcfea2554, 0x30030 }, { 0xd19cd00c, 0x20010 },
    { 0xd3c8ce3a, 0x30030 }, { 0xd4a50a23, 0x20010 }, { 0xd6f11415, 0x20030 }, { 0xdce0d782, 0x10020 },
    { 0xdd4eaa59, 0x20030 }, { 0xe52a26ea, 0x10020 }, { 0xeb7955f4, 0x10020 }, { 0xec1491ed, 0x10020 },
    { 0xf11a001c, 0x10020 }, { 0xf157cead, 0x10020 }, { 0xf52db73b, 0x10020 }, { 0xf74a9cc8, 0x10020 },
    { 0xfb92c7b4, 0x10020 }, { 0xfd500e0f, 0x10020 },
};
// The characters with the bit 4 of 0x4c6800 (the police officers): all
// with 0x101a5. Found by running 0x4c6800 (unicorn) on every name crc it
// tests (BOOT_TO_MENU section 117).
const uint32_t kOfficers[] = { 0x021af0c1, 0x12f16281, 0x18346b98, 0x629b960e, 0x65f65217,
                               0x685e9f17, 0x6f335b0e, 0x751dc057, 0x8650fe3b, 0x8c95f722,
                               0x9c7e6562, 0xeb7955f4, 0xec1491ed, 0xf157cead, 0xfb92c7b4 };
constexpr float kSlumpFade = 0.15f;
constexpr uint32_t kOfficer = 0x4, kCar = 0x10, kHeavy = 0x20, kSpecial = 0x20000;

uint32_t FlagsOf(uint32_t crc)
{
    uint32_t officer = 0;
    for (uint32_t o : kOfficers) officer = officer | (o == crc ? kOfficer : 0);
    for (const auto& f : kDriverFlags)
        if (f.crc == crc) return f.flags | officer;
    return officer;
}

// 0x44f080, by vehicle id.
const uint8_t kKinds[104] = {
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 2, 2, 1, 2, 4, 1, 2, 2, 4, 2, 2, 2, 3, 3, 2, 2, 2, 1, 2, 3, 6, 3, 1, 2,
    2, 4, 1, 2, 3, 2, 2, 2, 1, 7, 5, 5, 5, 5, 2, 1, 2, 2, 2, 4, 2, 2, 2, 3, 3, 4, 2, 2, 2, 4, 3, 1, 6, 8, 5,
    5, 5, 2, 3, 1, 2, 4, 1, 2, 1, 1, 6, 8, 5, 5, 5, 2, 2, 2, 5, 5, 5, 2, 2, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2,
};

void Mul(const float a[16], const float b[16], float out[16])
{
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            out[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
}

}  // namespace

int DriveKindOf(int vehicle)
{
    return vehicle >= 0 && vehicle < 104 ? kKinds[vehicle] : int(kDriveSedan);
}

void Driver::Tick(float angle, float speed, float drive, bool grounded)
{
    if (dead) {
        ++deadTicks;
        return;
    }
    if (ticks++ % 4 != 0) return;
    // 30 degrees (x 1.90986) is the clip's end; the car's full lock is 31
    steer = (std::clamp(angle * 1.90985932f, -1.0f, 1.0f) + 1.0f) * 0.5f;
    // car vtbl+0x44 (standing: below 0.1 m/s) and +0x38 (0x4b04c0)
    reverse = speed <= -0.1f && drive < 0 && grounded;
}

bool Drivers::Init(const CharacterFile& file, const AnimBank& bank, const AnimLookup& lookup)
{
    static const char* const kNames[5] = { "", "SportsCar", "Sedan", "FWD", "Truck" };  // 0x44f310
    file_ = nullptr;
    bool any = false;
    // dead: eAct_Drive under the condition Dead
    for (int kind = 1; kind <= 4; ++kind) {
        slump_[kind].assign(file.skeletons.size(), ClipBinding());
        const AnimLookup::Entry* e = lookup.Find("male", "Dead", kNames[kind], "Default", "Drive");
        for (size_t s = 0; e && s < file.skeletons.size(); ++s) slump_[kind][s].Bind(bank.Find(e->clip), file.skeletons[s]);
    }
    for (int kind = 1; kind <= 4; ++kind)
        for (int back = 0; back < 2; ++back) {
            clips_[kind][back].assign(file.skeletons.size(), Clips());
            const std::string action = back ? "Reverse" : "Drive";
            for (size_t s = 0; s < file.skeletons.size(); ++s) {
                // The female skeleton has no seated clips of its own: the
                // search ends at the male one's (0x4ba530).
                const std::string own = file.skeletons[s].name.compare(0, 6, "female") == 0 ? "female" : "male";
                auto find = [&](const std::string& a) -> const AnimClip* {
                    const AnimLookup::Entry* e = lookup.Find(own, "Default", kNames[kind], "Default", a);
                    if (!e) e = lookup.Find("male", "Default", kNames[kind], "Default", a);
                    return e ? bank.Find(e->clip) : nullptr;
                };
                Clips& c = clips_[kind][back][s];
                if (c.pose.Bind(find(action), file.skeletons[s])) any = true;
                c.steer.Bind(find(action + "#2"), file.skeletons[s]);
            }
        }
    if (!any || file.characters.empty()) return false;
    // The second officer (0x439090 with 1 gives DRIVE 10 = eADrive_Passenger_Sedan,
    // 0x4ba9c0's list +0x15060): eAct_Drive = male_sedan_passenger_pose; dead
    // (condition Dead): male_sedan_passenger_slump.
    passenger_.assign(file.skeletons.size(), ClipBinding());
    passengerSlump_.assign(file.skeletons.size(), ClipBinding());
    for (size_t s = 0; s < file.skeletons.size(); ++s) {
        const std::string own = file.skeletons[s].name.compare(0, 6, "female") == 0 ? "female" : "male";
        const AnimLookup::Entry* e = lookup.Find(own, "Default", "Passenger_Sedan", "Default", "Drive");
        if (!e) e = lookup.Find("male", "Default", "Passenger_Sedan", "Default", "Drive");
        if (e) passenger_[s].Bind(bank.Find(e->clip), file.skeletons[s]);
        const AnimLookup::Entry* d = lookup.Find("male", "Dead", "Passenger_Sedan", "Default", "Drive");
        if (d) passengerSlump_[s].Bind(bank.Find(d->clip), file.skeletons[s]);
    }
    // male_crawl twice and male_get_up_back in every seat kind
    static const char* const kOut[2][13] = {
        { "", "Exit_Vehicle_StartExit", "Exit_Vehicle_ReachForDoor", "Exit_Vehicle_SlamDoorShut", "Exit_Vehicle_NoDoor",
          "ExitVehicleUpsideDown1", "ExitVehicleUpsideDown2", "ExitVehicleUpsideDown3", "Exit_Vehicle_Forced_One",
          "Exit_Vehicle_Forced_Two", "Exit_Vehicle_Forced_Three", "Exit_Vehicle_Forced_Four", "Exit_Vehicle_Forced_One" },
        { "ExitVehicle_Rhs_Shuffle", "ExitVehicle_Rhs_Start", "ExitVehicle_Rhs_Reach_Door", "ExitVehicle_Rhs_Close_Door",
          "ExitVehicle_Rhs_No_Door", "ExitVehicleUpsideDown1", "ExitVehicleUpsideDown2", "ExitVehicleUpsideDown3",
          "", "", "", "", "" } };  // pulled out: only by the driver's door
    for (int kind = 1; kind <= 4; ++kind)
        for (int right = 0; right < 2; ++right)
            for (int k = 0; k < 13; ++k) {
                exit_[kind][right][k].assign(file.skeletons.size(), ExitPart());
                const AnimLookup::Entry* e = lookup.Find("male", k == 12 ? "Dead" : "Default", kNames[kind], "Default", kOut[right][k]);
                for (size_t s = 0; e && s < file.skeletons.size(); ++s) {
                    exit_[kind][right][k][s].clip.Bind(bank.Find(e->clip), file.skeletons[s]);
                    exit_[kind][right][k][s].reverse = (e->flags & kAnimReverse) != 0;
                }
            }
    // getting in (0x4cf720): eAct_Enter_Vehicle_ReachForDoor (0x39) ..
    // EndGettingIn (0x3d), the male's
    static const char* const kIn[6] = { "Enter_Vehicle_ReachForDoor", "Enter_Vehicle_OpenDoor", "Enter_Vehicle_ReadyToEnter",
                                        "Enter_Vehicle_StartGettingIn", "Enter_Vehicle_EndGettingIn", "Hijack" };
    for (int kind = 1; kind <= 4; ++kind)
        for (int k = 0; k < 6; ++k) {
            enter_[kind][k].assign(file.skeletons.size(), ClipBinding());
            const AnimLookup::Entry* e = lookup.Find("male", "Default", kNames[kind], "Default", kIn[k]);
            for (size_t s = 0; e && s < file.skeletons.size(); ++s) enter_[kind][k][s].Bind(bank.Find(e->clip), file.skeletons[s]);
        }
    file_ = &file;
    return true;
}

int Drivers::EnterClip(const Driver& d, int kind, int at) const
{
    if (!file_ || kind < 1 || kind > 4 || d.character < 0) return -1;
    const size_t s = SkeletonOf(d);
    static const int kPlain[] = { 0, 1, 2, 3, 4, -1 }, kPulls[] = { 0, 1, 5, 2, 3, 4, -1 };
    for (const int* k = d.victim ? kPulls : kPlain + (d.open ? 3 : 0); *k >= 0; ++k)
        if (enter_[kind][*k][s].clip && at-- == 0) return *k;
    return -1;
}

float Drivers::EnterLength(const Driver& d, int kind, int at) const
{
    const int k = EnterClip(d, kind, at);
    return k < 0 ? -1.0f : enter_[kind][k][SkeletonOf(d)].clip->duration;
}

bool Drivers::EnterStart(int kind, bool open, float local[2], float* yaw) const
{
    if (!file_ || kind < 1 || kind > 4 || file_->skeletons.empty()) return false;
    const Skeleton& s = file_->skeletons[0];
    auto facing = [&](const Pose& q) {
        float m[16];
        ClipQuatMatrix(q.rot[0], q.pos[0], m);
        return std::atan2(m[8], m[10]);
    };
    for (int k = open ? 3 : 0; k < 5; ++k) {
        const ClipBinding& b = enter_[kind][k][0];
        if (!b.clip) continue;
        Pose q;
        RestPose(s, q);
        SamplePose(b, 0, q);
        local[0] = q.rootPos[0], local[1] = q.rootPos[2];
        if (yaw) {
            *yaw = 0;
            const ClipBinding& e = enter_[kind][4][0];
            if (e.clip) {
                Pose r;
                RestPose(s, r);
                SamplePose(e, e.clip->duration, r);
                float a = facing(q) - facing(r);
                while (a > 3.14159265f) a -= 6.28318531f;
                while (a < -3.14159265f) a += 6.28318531f;
                *yaw = a;
            }
        }
        return true;
    }
    return false;
}

bool Drivers::DrawEnter(const Driver& d, int kind, const float seat[16], float world[16], std::vector<float>& skin) const
{
    const int clip = EnterClip(d, kind, d.enter);
    if (clip < 0) return false;
    const size_t s = SkeletonOf(d);
    const Skeleton& k = file_->skeletons[s];
    if (k.bones.size() > size_t(kMaxBones)) return false;
    const ClipBinding& b = enter_[kind][clip][s];
    Pose p;
    RestPose(k, p);
    SamplePose(b, std::min(d.enterTime, b.clip->duration), p);
    float bones[kMaxBones * 16];
    PoseMatrices(k, p, bones);
    // as OnFoot::Commit: the seat's frame, the root's x and z along it; at
    // first the way from where he stood blended in
    memcpy(world, seat, 16 * sizeof(float));
    for (int j = 0; j < 3; ++j) world[12 + j] += p.rootPos[0] * seat[j] + p.rootPos[2] * seat[8 + j];
    if (d.enterLeft > 0) {
        const float a = d.enterFrom[3] * d.enterLeft, sn = std::sin(a), cs = std::cos(a);
        for (int r = 0; r < 3; ++r) {  // the rows times HeadingMatrix(a), as onfoot.cpp's
            const float x = world[r * 4], z = world[r * 4 + 2];
            world[r * 4] = x * cs + z * sn, world[r * 4 + 2] = z * cs - x * sn;
        }
        for (int j = 0; j < 3; ++j) world[12 + j] += d.enterFrom[j] * d.enterLeft;
    }
    skin.resize(k.bones.size() * 16);
    for (size_t i = 0; i < k.bones.size(); ++i) Mul(&k.bindInverse[i * 16], bones + i * 16, &skin[i * 16]);
    return true;
}

size_t Drivers::SkeletonOf(const Driver& d) const
{
    return std::min(size_t(std::max(0, int(Character(d.character).skeleton))), file_->skeletons.size() - 1);
}

int Drivers::ExitClip(const Driver& d, int at)
{
    // 0x4d22e9 (not in water, 0x526290): the car's up axis y < 0.5 -> 0x61,
    // 0x62, 0x63, by no side, the door left as it is
    if (d.forced) return at < 0 || at >= (d.dead ? 1 : 4) ? -1 : d.dead ? 12 : 8 + at;
    if (d.roof) return at >= 0 && at < 3 ? 5 + at : -1;
    if (d.right && !d.own && at-- == 0) return 0;
    if (at == 0) return 1;
    if (!d.door) return at == 1 ? 4 : -1;
    return at == 1 ? 2 : at == 2 ? 3 : -1;
}

const Drivers::ExitPart* Drivers::PartOf(const Driver& d, int kind, int at) const
{
    const int clip = ExitClip(d, at);
    if (!file_ || d.character < 0 || kind < 1 || kind > 4 || clip < 0) return nullptr;
    const ExitPart& p = exit_[kind][d.right][clip][SkeletonOf(d)];
    return p.clip.clip ? &p : nullptr;
}

float Drivers::ExitLength(const Driver& d, int kind, int at) const
{
    const ExitPart* p = PartOf(d, kind, at);
    return p ? p->clip.clip->duration : -1.0f;
}

void Drivers::ExitPath(const Driver& d, int kind, const float across[3], int at, float t, float out[3]) const
{
    out[0] = out[1] = out[2] = 0;
    for (int k = 0; k <= at; ++k) {
        const ExitPart* p = PartOf(d, kind, k);
        if (!p) continue;
        const float length = p->clip.clip->duration, now = k < at ? length : std::min(t, length);
        Pose a, b;
        RestPose(file_->skeletons[SkeletonOf(d)], a);
        b = a;
        SamplePose(p->clip, p->reverse ? length : 0.0f, a);
        SamplePose(p->clip, p->reverse ? length - now : now, b);
        if (ExitClip(d, k) == 0) {
            Pose e = a;
            SamplePose(p->clip, p->reverse ? 0.0f : length, e);
            const float all = e.rootPos[0] - a.rootPos[0];
            const float part = std::fabs(all) > 0.01f ? (b.rootPos[0] - a.rootPos[0]) / all : now / length;
            for (int j = 0; j < 3; ++j) out[j] += across[j] * part;
            continue;
        }
        for (int j = 0; j < 3; ++j) out[j] += b.rootPos[j] - a.rootPos[j];
    }
}

float Drivers::ExitHeight(const Driver& d, int kind) const
{
    int last = 0;
    while (ExitClip(d, last + 1) >= 0) ++last;
    const ExitPart* p = PartOf(d, kind, last);
    if (!p) return 1.0625f;
    Pose q;
    RestPose(file_->skeletons[SkeletonOf(d)], q);
    SamplePose(p->clip, p->clip.clip->duration, q);
    return q.rootPos[1];
}

const AnimClip* Drivers::Lying(const Driver& d, int kind) const
{
    const ExitPart* p = d.forced && d.dead ? PartOf(d, kind, 0) : nullptr;
    return p ? p->clip.clip : nullptr;
}

bool Drivers::DrawExit(const Driver& d, int kind, const float frame[16], float world[16], std::vector<float>& skin) const
{
    const ExitPart* part = PartOf(d, kind, d.exit);
    if (!part) return false;
    const Skeleton& k = file_->skeletons[SkeletonOf(d)];
    if (k.bones.size() > size_t(kMaxBones)) return false;
    const float length = part->clip.clip->duration, t = std::min(d.exitTime, length);
    Pose p;
    RestPose(k, p);
    SamplePose(part->clip, part->reverse ? length - t : t, p);
    const float fade = 0.15f;  // stand-in, as onfoot.cpp
    const ClipBinding& seated = d.own && SkeletonOf(d) < passenger_.size() ? passenger_[SkeletonOf(d)] : clips_[kind][0][SkeletonOf(d)].pose;
    if (d.exit == 0 && seated.clip && t < fade) {
        Pose q;
        RestPose(k, q);
        SamplePose(seated, 0, q);
        BlendPose(k, p, q, 1.0f - t / fade, nullptr, false);
    }
    float bones[kMaxBones * 16];
    PoseMatrices(k, p, bones);
    memcpy(world, frame, 16 * sizeof(float));
    for (int j = 0; j < 3; ++j) world[12 + j] -= p.rootPos[1] * frame[4 + j];
    skin.resize(k.bones.size() * 16);
    for (size_t b = 0; b < k.bones.size(); ++b) Mul(&k.bindInverse[b * 16], bones + b * 16, &skin[b * 16]);
    return true;
}

int Drivers::Pick(bool heavy, bool special, uint32_t random) const
{
    return PickFlags((special ? kSpecial : kCar) | (heavy ? kHeavy : 0), random);
}

// 0x4385d0 (the police group, +4 = 0): 0x4c6f30(0, 0, 0) with the bits 4,
// then 0x4c7050 with the group's own random number (+0x3a8 / +0x3ac).
int Drivers::PickOfficer(uint32_t random) const { return PickFlags(kOfficer, random); }

int Drivers::PickFlags(uint32_t mask, uint32_t random) const
{
    if (!file_) return -1;
    std::vector<int> list;
    int best = 0;
    for (size_t i = 0; i < file_->characters.size(); ++i) {
        const uint32_t f = FlagsOf(file_->characters[i].nameCrc) & mask;
        if (f == mask) list.push_back(int(i));
        if (f > (FlagsOf(file_->characters[size_t(best)].nameCrc) & mask)) best = int(i);
    }
    if (list.empty()) return best;
    // The same number picks where to start and how far to go on, so some
    // come twice as often and, of an odd count, the last one never does.
    const uint32_t n = uint32_t(list.size()), at = random % n;
    return list[(at + std::max(at, 1u) - 1) % n];
}

bool Drivers::DrawPassenger(const Driver& d, const float car[16], const float seat[3], float world[16],
                            std::vector<float>& skin) const
{
    if (!file_ || d.character < 0 || size_t(d.character) >= file_->characters.size()) return false;
    const size_t s = SkeletonOf(d);
    const Skeleton& k = file_->skeletons[s];
    if (s >= passenger_.size() || !passenger_[s].clip || k.bones.size() > size_t(kMaxBones)) return false;
    Pose p;
    RestPose(k, p);
    SamplePose(passenger_[s], 0, p);
    if (d.dead && passengerSlump_[s].clip) {
        Pose q;
        RestPose(k, q);
        const float t = float(d.deadTicks) / 120.0f, w = std::min(1.0f, t / kSlumpFade);
        SamplePose(passengerSlump_[s], std::min(t, passengerSlump_[s].clip->duration), q);
        BlendPose(k, p, q, w * w * (3.0f - 2.0f * w));
    }
    float bones[kMaxBones * 16];
    PoseMatrices(k, p, bones);
    memcpy(world, car, 16 * sizeof(float));
    const float y = seat[1] - p.rootPos[1];
    for (int j = 0; j < 3; ++j) world[12 + j] = car[12 + j] + seat[0] * car[j] + y * car[4 + j] + seat[2] * car[8 + j];
    skin.resize(k.bones.size() * 16);
    for (size_t b = 0; b < k.bones.size(); ++b) Mul(&k.bindInverse[b * 16], bones + b * 16, &skin[b * 16]);
    return true;
}

bool Drivers::Draw(const Driver& d, int kind, const float car[16], const float seat[3], float world[16],
                   std::vector<float>& skin) const
{
    if (!file_ || d.character < 0 || size_t(d.character) >= file_->characters.size() || kind < 1 || kind > 4) return false;
    const size_t s = std::min(size_t(std::max(0, Character(d.character).skeleton)), file_->skeletons.size() - 1);
    const Skeleton& k = file_->skeletons[s];
    const Clips& c = clips_[kind][d.reverse][s];
    if (!c.pose.clip || k.bones.size() > size_t(kMaxBones)) return false;
    Pose p;
    RestPose(k, p);
    SamplePose(c.pose, 0, p);
    if (c.steer.clip) SamplePose(c.steer, d.steer * c.steer.clip->duration, p);
    if (d.dead && slump_[kind][s].clip) {
        // from the pose they died in (the time to blend is a stand-in)
        Pose q;
        RestPose(k, q);
        const float t = float(d.deadTicks) / 120.0f, w = std::min(1.0f, t / kSlumpFade);
        SamplePose(slump_[kind][s], std::min(t, slump_[kind][s].clip->duration), q);
        BlendPose(k, p, q, w * w * (3.0f - 2.0f * w));
    }
    float bones[kMaxBones * 16];
    PoseMatrices(k, p, bones);
    // 0x4c49a0: the car's axes, the pelvis (the root track's height) on the
    // seat point
    memcpy(world, car, 16 * sizeof(float));
    const float y = seat[1] - p.rootPos[1];
    for (int j = 0; j < 3; ++j) world[12 + j] = car[12 + j] + seat[0] * car[j] + y * car[4 + j] + seat[2] * car[8 + j];
    skin.resize(k.bones.size() * 16);
    for (size_t b = 0; b < k.bones.size(); ++b) Mul(&k.bindInverse[b * 16], bones + b * 16, &skin[b * 16]);
    return true;
}
