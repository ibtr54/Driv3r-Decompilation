#include "police.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

// A crime's record: the timer while off (the delay before it counts) and on
// (how long it stays on after its source stops), how often it raises the
// felony while on, and the raise: up to min at once, else by add, never past
// max (all in hundredths; ticks at 120 Hz).
struct CrimeRule
{
    int delay, hold, repeat, min, add, max;
};
// 0x7a2e10: table A (+0x1c / +0x20). The sources (section 120): 0..2 the
// player's car hits a car (0x433180), 4 / 6 a civilian / an officer
// (0x4337c0), 7 / 8 the world (0x4336b0); 11 / 15 speeding, seen in a car
// (over 50 / 60 mph, 70 / 80 on a fast road: 0x78f314..0x78f320); 12 a red
// light (leaving a road whose end light is red); 13 (+0xfc, not wired: the
// car's vtbl+0x44 -> +0x24(0 / 1), meaning unknown); 14 (0x433df0, from the
// traffic code: not wired); 16 the wrong way; 17 above the limit (+0x2a).
const CrimeRule kA[18] = {
    { 0, 240, 480, 5, 1, 60 },    { 0, 240, 480, 10, 1, 80 },     { 0, 240, 480, 15, 4, 90 },
    { 0, 120, 480, 30, 4, 100 },  { 0, 120, 480, 40, 4, 100 },    { 0, 120, 480, 35, 4, 100 },
    { 0, 120, 480, 50, 10, 100 }, { 0, 240, 480, 10, 2, 80 },     { 0, 240, 480, 15, 4, 90 },
    { 0, 120, 240, 5, 2, 60 },    { 240, 30, 480, 5, 2, 60 },     { 120, 30, 480, 5, 2, 60 },
    { 0, 120, 432000, 5, 5, 60 }, { 240, 30, 240, 5, 2, 60 },     { 0, 60, 240, 10, 2, 80 },
    { 120, 30, 480, 10, 2, 80 },  { 300, 30, 480, 10, 2, 80 },    { 0, 432000, 120, 0, 2, 20 },
};
// 0x7a2fc0: table B (+0x24). 0 (+0x138): seen on foot with a gun in hand;
// 1 a shot fired; 2 a shot hit something; 3 / 4 a civilian / an officer
// hurt, 5 / 6 killed; 7 the grenade launcher; 8 (0x433d20: a car of a
// police unit, maybe taken) and 9..11 not wired.
const CrimeRule kB[12] = {
    { 0, 432000, 432000, 25, 0, 25 }, { 0, 120, 360, 25, 2, 40 },        { 0, 120, 360, 25, 2, 60 },
    { 0, 120, 120, 30, 2, 80 },       { 0, 120, 120, 35, 4, 90 },        { 0, 120, 120, 40, 4, 100 },
    { 0, 120, 120, 50, 5, 100 },      { 0, 120, 120, 40, 5, 100 },       { 0, 240, 480, 5, 2, 10 },
    { 0, 2400, 432000, 20, 2, 40 },   { 0, 2400, 432000, 20, 3, 50 },    { 0, 2400, 432000, 30, 4, 60 },
};

const char* const kNamesA[18] = { "a car touched", "a car hit", "a car rammed", "3", "a civilian run over", "5",
                                  "an officer run over", "a crash", "a hard crash", "9", "10", "speeding",
                                  "a red light", "13", "14", "fast speeding", "the wrong way", "above the limit" };
const char* const kNamesB[12] = { "a gun seen", "a shot fired", "a shot hit", "a civilian hurt", "an officer hurt",
                                  "a civilian killed", "an officer killed", "a grenade", "8", "9", "10", "11" };

// 0x434230 with 0x71b514..0x71b530, index +0x1350 (somebody wanted): seen
// within 75 / 100 m in a cone of 45 / 90 degrees either side, heard within
// 30 / 50 m, both within 25 m (0x78ede8).
const float kSee2[2] = { 5625.0f, 10000.0f };
const float kCone[2] = { 0.70710677f, 0.0f };
const float kSteep[2] = { 0.70710677f, 0.70710677f };
const float kHear2[2] = { 900.0f, 2500.0f };
const float kNear2 = 625.0f;

const int kDispatchEvery = 2880;  // 0x430860: 1440 (0x78e9d4) / density 0.5 (0x4384e0)
// The patrol's limit: at most 2 units (officers), so two cars of two; the
// program's units are cars. (+0x2642 = 2, 4 in levels 0x38..0x3a, is the cap
// of chased targets, section 126.)
const int kPoliceCars = 2;

}  // namespace

void Police::Reset(bool cops)
{
    auto keep = log;
    auto road = roadAt;
    auto light = lightState;
    *this = Police();
    log = keep;
    roadAt = road;
    lightState = light;
    cops_ = cops;
}

// 0x431bb0, the records of one table: see CrimeRule.
void Police::Crimes(PoliceCrime* list, int count, bool tableB)
{
    const CrimeRule* rules = tableB ? kB : kA;
    for (int i = 0; i < count; ++i) {
        PoliceCrime& c = list[i];
        const CrimeRule& r = rules[i];
        bool raise = false;
        if (c.now == c.on) {
            c.timer = c.on ? r.hold : r.delay;
        } else if (c.timer != 0) {
            --c.timer;
        } else {
            c.on = c.now;
            c.timer = c.on ? r.hold : r.delay;
            if (c.on) raise = true;
            if (c.on && log && crimeLog_ < 100) {
                ++crimeLog_;
                log("Police: crime %c%d (%s)", tableB ? 'B' : 'A', i, tableB ? kNamesB[i] : kNamesA[i]);
            }
        }
        if (c.on && !raise) {
            if (c.repeat == 0) raise = true;
            else --c.repeat;
        }
        if (raise) {
            raised_ = true;  // +0x34 (read by 0x434230)
            if (tableB) afterB_ = true;
            float& f = tableB ? raiseC_ : afterB_ ? raiseB_ : raiseA_;
            const long level = std::lround(f * 100.0f);
            if (level < r.max) {
                if (level < r.min) f = float(r.min) * 0.01f;
                else f = std::min(f + float(r.add) * 0.01f, 1.0f);
            }
            c.repeat = r.repeat;
        }
        c.now = false;
    }
}

// 0x434230 (every second round of 13 ticks): whether each police unit sees
// or hears the player, and its score for his chase. The steepness test reads
// the direction's height part (inferred from the decompile). A unit scores
// when it sees him, or hears him while a crime was just raised (+0x34) or a
// car was in his chase last round (+0x33): 1 / (f x d^2), d the distance
// (4D, the w parts 1), f = 2.5 - 1.5 x its forward . his (0x78e928 /
// 0x78ea20: 1 the same way, 4 head on), halved for a car with a second
// officer; then +0x2e = 2400 (0x960). The scores are shared out as the
// officers wanted, n = int(felony x 3) + 1 (+0x16f4 = 3, 0x431747), times
// each one's part of their sum (11, 0x41300000, for the only one); no
// felony: his entry takes no cars. (A unit on foot while he moves faster
// than 5 m/s, 0x78e954, would score nothing: none here.)
void Police::Look(const float player[3], const float* forward, std::vector<PoliceUnit>& units)
{
    seen_ = heard_ = false;
    const int w = wanted_ ? 1 : 0;
    const float ahead[3] = { forward ? forward[0] : 0.0f, forward ? forward[1] : 0.0f, forward ? forward[2] : 1.0f };
    float sum = 0;
    for (PoliceUnit& u : units) {
        const float d[3] = { player[0] - u.pos[0], player[1] - u.pos[1], player[2] - u.pos[2] };
        const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        bool see = false, hear = false;
        if (d2 < kSee2[w]) {
            const float inv = d2 > 1e-6f ? 1.0f / std::sqrt(d2) : 0.0f;
            const float facing = (u.front[0] * d[0] + u.front[1] * d[1] + u.front[2] * d[2]) * inv;
            if (facing >= kCone[w] && std::fabs(d[1] * inv) < kSteep[w]) see = true;
            if (d2 < kHear2[w]) hear = true;
            if (d2 < kNear2) see = hear = true;
        }
        seen_ = seen_ || see, heard_ = heard_ || hear;
        if (!u.available || !(see || (hear && (raised_ || chased_)))) continue;
        // a unit on foot does not score a target faster than 5 m/s (0x78e954;
        // the entry's +0x1cc taken as clear)
        if (u.onFoot && targetSpeed_ > 5.0f) continue;
        lost_ = 2400;
        float f = 2.5f - 1.5f * (u.front[0] * ahead[0] + u.front[1] * ahead[1] + u.front[2] * ahead[2]);
        if (u.twoOfficers) f *= 0.5f;  // 0x78e864
        u.score = 1.0f / (f * std::max(d2, 1e-6f));
        sum += u.score;
    }
    raised_ = false;
    const int n = felony_ == 0.0f ? 0 : int(felony_ * 3.0f) + 1;
    open_ = n != 0;
    want_ = uint8_t(n);
    if (!open_) return;
    for (PoliceUnit& u : units) {
        if (u.score == 0.0f) continue;
        if (u.score == sum) { u.score = 11.0f; break; }
        u.score = float(n) * u.score * (1.0f / sum);
    }
}

// 0x434dd0, after the scores (section 125). A unit in his chase that scores
// nothing stays in it while he is wanted and some unit scored him within
// 2400 ticks (+0x2e), taking one officer off the wanted count; else it leaves
// (chase vtbl+0x60 with no target: 0x424f10 -> vtbl+0x2c). Then the units
// that scored, the best first: while his entry is open each goes into the
// chase (or stays: the group's time 1800 again), its officers off the count
// (the second without a check, then one more while not 0: a byte), the entry
// closed when it reaches 0; once closed, the others leave. A17's limit is
// set at each order while he has been wanted under 60 ticks.
void Police::Allocate(std::vector<PoliceUnit>& units, float speed)
{
    chased_ = false;
    std::vector<PoliceUnit*> left;
    for (PoliceUnit& u : units) {
        if (u.score != 0.0f) {
            left.push_back(&u);
        } else if (u.available && u.chasing) {
            if (felony_ == 0.0f || lost_ == 0) {
                u.order = -1;
            } else {
                chased_ = true;
                --want_;
            }
        }
    }
    while (!left.empty()) {
        size_t best = 0;
        for (size_t i = 1; i < left.size(); ++i)
            if (left[best]->score < left[i]->score) best = i;
        PoliceUnit& u = *left[best];
        left.erase(left.begin() + ptrdiff_t(best));
        if (open_) {
            u.order = 1;
            chased_ = true;
            if (wantedTicks_ < 60) ChaseJoined(speed);
        } else {
            u.order = -1;
        }
        if (u.order == 1) Tail(u);
        if (u.twoOfficers) --want_;
        if (want_ != 0) --want_;
        if (want_ == 0) open_ = false;
    }
}

// 0x434dd0's tail (0x435796..0x435ac9) for a unit given to the open entry
// (section 127). d: the target less the unit (4D, w 1 - 1). A driver in his
// car (+4 == 0, not yet sent out): its car out of action and slower than
// 0.1 m/s, or stopped on the target (+0x19) within 50 m (2500, 0x78ede4):
// with the target on foot, without a car or with one out of action, or the
// car out of action and slow, the driver gets out (brain +4 vtbl+4(0, 0),
// +0x14 = 1, 0x52a730); else the second officer, if there is one alive
// (record +8, 0x4c1140). One on foot (+4 == 2, not getting in, +8 clear: a
// driver) with a car not out of action (record +0xd clear): when the target
// drives a car not out of action, or is more than 50 m away, into it as its
// driver (brain +8 vtbl+4(car, 0, 0), record +4 = unit, +0x13 = 1).
void Police::Tail(PoliceUnit& u)
{
    const float d[3] = { target_[0] - u.pos[0], target_[1] - u.pos[1], target_[2] - u.pos[2] };
    const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if (!u.onFoot) {
        const bool slow = u.carDisabled && u.carSlow;
        if (!((u.arrived && d2 < 2500.0f) || slow)) return;
        if (targetOnFoot_ || !targetCar_ || slow) u.action = PoliceUnit::kOut;
        else if (u.passenger) u.action = PoliceUnit::kSecondOut;
    } else if (!u.gettingIn && u.mayDrive && u.hasCar && !u.carDisabled) {
        if ((!targetOnFoot_ && targetCar_) || d2 > 2500.0f) u.action = PoliceUnit::kGetIn;
    }
}

int Police::Tick(const float player[3], bool inVehicle, bool gunInHand, std::vector<PoliceUnit>& units,
                 int policeCars, float speed, const float* forward, const float* viewVel)
{
    ++tick_;
    // 0x431bb0, each entry first: A17's limit counts down to 0x140 (10 m/s)
    // while wanted, but only from below 0xc80 (100 m/s), where it starts:
    // it moves once the chase sets it (ChaseJoined); the contact crimes' wait.
    wantedTicks_ = felony_ <= 0 ? 0 : std::min(wantedTicks_ + 1, 0xffff);
    if (felony_ <= 0) limit_ = 0xc80;
    else if (limit_ > 0x140 && limit_ < 0xc80) --limit_;
    if (wait_ > 0) --wait_;
    if (lost_ > 0) --lost_;  // 0x431c4b
    for (PoliceUnit& u : units) u.score = 0, u.order = 0, u.action = PoliceUnit::kNone;
    memcpy(target_, player, sizeof(target_));
    targetSpeed_ = std::fabs(speed);
    // the sources, before the records
    const float v = std::fabs(speed);
    if (inVehicle && float(limit_ >> 5) < v) a_[17].now = true;
    if (seen_) {
        if (!inVehicle) {
            if (gunInHand) b_[0].now = true;
        } else {
            // +0x33 / +0x1cf (unknown, 0 here) would stop these
            if (v > (fastRoad_ ? 35.762f : 26.822f)) a_[15].now = true;
            else if (v > (fastRoad_ ? 31.292f : 22.351f)) a_[11].now = true;
            // every 13 ticks: the road (0x4172e0). On a lane (within 5 m,
            // t inside the road): the road's speed class is taken when it is
            // entered, and the wrong way is checked above 5 m/s (cos 45
            // degrees). Off it, after being on one: a red light at the road's
            // nearer end is a red light run (A12).
            if (every13_ == 0) {
                wrongWay_ = false;
                const PoliceRoad r = roadAt ? roadAt(player) : PoliceRoad();
                bool stay = false;
                if (r.found && r.distance < 5.0f) {
                    if (r.t > 0.0f && r.t < 1.0f) {
                        if (!onRoad_) fastRoad_ = r.fast, onRoad_ = true;
                        if (v > 5.0f && forward) {
                            float dot = r.dir[0] * forward[0] + r.dir[1] * forward[1] + r.dir[2] * forward[2];
                            if (r.reversed) dot = -dot;
                            if (dot < 0.70710677f) wrongWay_ = true;
                        }
                        stay = true;
                    } else if (onRoad_) {
                        const int end = r.t >= 0.5f ? 1 : 0;
                        if (r.light[end] >= 0 && lightState && lightState(r.light[end], r.lightIndex[end]) == 0) {
                            a_[12].now = true;
                            if (log) log("Police: a red light run (light group %d)", r.light[end]);
                        }
                    }
                }
                if (!stay) onRoad_ = false;
            }
            if (wrongWay_) a_[16].now = true;
        }
    }
    Crimes(a_, 18, false);
    Crimes(b_, 12, true);
    int send = kSendNone;
    if (dispatch_ > 0) --dispatch_;
    if (every13_ != 0) {
        --every13_;
        return kSendNone;
    }
    every13_ = 12;
    // 0x433fd0, every round: the view's velocity smoothed, a tenth of the
    // way at a time while either is faster than 1 m/s
    if (viewVel) {
        const float w2 = drift_[0] * drift_[0] + drift_[1] * drift_[1];
        const float v2 = viewVel[0] * viewVel[0] + viewVel[1] * viewVel[1];
        if (w2 > 1.0f || v2 > 1.0f) {
            drift_[0] += (viewVel[0] - drift_[0]) * 0.1f;  // 0x78e9ac
            drift_[1] += (viewVel[1] - drift_[1]) * 0.1f;
        }
    }
    // +0x1358 alternates: group 0 has every second round
    group_ ^= 1;
    if (group_ != 0) return kSendNone;
    felony_ = std::min(std::max(raiseA_, raiseB_) + raiseC_, 1.0f);
    Look(player, forward, units);
    // 0x434d37..0x434dae (section 128): seen by somebody (+0x31) -> the
    // officers' gun list gets 4 for 1 (0x4307f0 / 0x437660), +0x2640 set;
    // unseen again -> 1 for 4
    if (seen_ != shotgun_) {
        shotgun_ = seen_;
        if (log) log("Police: officers now get gun %d", OfficerGun());
    }
    wanted_ = felony_ > 0;
    Allocate(units, speed);
    // 0x435db0 (section 126), when its time is up (+0x3a4, set again at
    // once): a felon whose chase still wants officers (+0x2170 and +0x217a,
    // after the allocator) gets a car for it, or, in a car (+0x2178 clear,
    // inferred) faster than 20 m/s (0x78ec50) and with a draw (0x409060,
    // 0..1) under his felony (+0x2174), a road block first; with none, a
    // patrol car while there are at most 2 units (the program's: fewer
    // than kPoliceCars, its units being cars). The cap of chased targets
    // (+0x2642 less chase vtbl+0x44 = +0x281) is never met by one.
    if (cops_ && dispatch_ == 0) {
        dispatch_ = kDispatchEvery;
        if (open_ && want_ != 0) {
            seed_ = seed_ * 1664525u + 1013904223u;
            const float draw = float(seed_ >> 8) * (1.0f / 16777216.0f);
            send = inVehicle && speed > 20.0f && draw < felony_ ? kSendRoadBlock : kSendChaser;
        } else if (units.size() <= 2 && policeCars < kPoliceCars) {
            send = kSendPatrol;
        }
    }
    if (log && (felony_ != logged_ || send)) {
        static const char* const kSends[4] = { "", ": a patrol car is sent", ": a car is sent for the chase",
                                               ": a road block is tried" };
        log("Police: felony %.2f (A %.2f, after B %.2f, B %.2f), %s%s, %zu units%s", felony_, raiseA_, raiseB_, raiseC_,
            seen_ ? "seen" : "not seen", heard_ ? ", heard" : "", units.size(), kSends[send]);
        logged_ = felony_;
    }
    return send;
}

// The events. 0x437940 finds the player's entry; every handler wants it seen
// or heard (0x433ad0 also takes an attack on an officer unseen).
namespace {
float Strength(const float J[3])
{
    const float x = J[0] * 0.01f, y = J[1] * 0.01f, z = J[2] * 0.01f;  // 0x78e8dc
    return x * x + y * y + z * z;
}
}  // namespace

void Police::CarHit(const float J[3], float ownSpeed, float otherSpeed, bool otherPolice, bool chasing)
{
    if (!seen_ && !heard_) return;
    const float f = Strength(J);
    if (otherPolice) {
        // the police car's side: the player is the culprit; a chasing one
        // makes a wait instead (0x433623: the strength x 0.025, ftol)
        if (chasing) {
            wait_ = int(f * 0.025f);
            return;
        }
    } else if (std::fabs(ownSpeed) < std::fabs(otherSpeed)) {
        return;  // the other car is the faster: its fault (called both ways)
    }
    if (wait_ != 0) return;
    if (f > 2000.0f) (f <= 10000.0f ? a_[1] : a_[2]).now = true;  // 0x78ea28, 0x78ea3c
    else a_[0].now = true;
}

void Police::WorldHit(const float J[3])
{
    const float f = Strength(J);
    if (f <= 1000.0f || (!seen_ && !heard_) || wait_ != 0) return;  // 0x78e8cc
    (f <= 10000.0f ? a_[7] : a_[8]).now = true;
}

void Police::PersonHit(bool officer)
{
    if ((!seen_ && !heard_) || wait_ != 0) return;
    (officer ? a_[6] : a_[4]).now = true;
}

void Police::ShotFired()
{
    if (seen_ || heard_) b_[1].now = true;
}

void Police::ShotHit()
{
    if (seen_ || heard_) b_[2].now = true;
}

void Police::Attack(bool officer, bool dead)
{
    if (!seen_ && !heard_ && !officer) return;
    if (dead) (officer ? b_[6] : b_[5]).now = true;
    else (officer ? b_[4] : b_[3]).now = true;
}

void Police::ChaseJoined(float speed)
{
    if (wantedTicks_ >= 60) return;
    limit_ = std::max(0x140, ((int(speed) * 2) & 0xffff) * 32);
}

void Police::Grenade()
{
    if (seen_ || heard_) b_[7].now = true;
}
