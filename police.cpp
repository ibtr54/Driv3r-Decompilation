#include "police.h"

#include <algorithm>
#include <cmath>

namespace {

// A crime's record: the timer while off (the delay before it counts) and on
// (how long it stays on after its source stops), how often it raises the
// felony while on, and the raise: up to min at once, else by add, never past
// max (all in hundredths; ticks at 120 Hz).
struct CrimeRule
{
    int delay, hold, repeat, min, add, max;
};
// 0x7a2e10: table A (+0x1c / +0x20). Sources found so far: 11 (+0xe4) and
// 15 (+0x114), a speed in a car (0x78f314..0x78f320); 12 (+0xf0), a way;
// 13 (+0xfc); 16 (+0x120), against the way; 17 (+0x12c), above the limit.
// None of them is wired here yet.
const CrimeRule kA[18] = {
    { 0, 240, 480, 5, 1, 60 },    { 0, 240, 480, 10, 1, 80 },     { 0, 240, 480, 15, 4, 90 },
    { 0, 120, 480, 30, 4, 100 },  { 0, 120, 480, 40, 4, 100 },    { 0, 120, 480, 35, 4, 100 },
    { 0, 120, 480, 50, 10, 100 }, { 0, 240, 480, 10, 2, 80 },     { 0, 240, 480, 15, 4, 90 },
    { 0, 120, 240, 5, 2, 60 },    { 240, 30, 480, 5, 2, 60 },     { 120, 30, 480, 5, 2, 60 },
    { 0, 120, 432000, 5, 5, 60 }, { 240, 30, 240, 5, 2, 60 },     { 0, 60, 240, 10, 2, 80 },
    { 120, 30, 480, 10, 2, 80 },  { 300, 30, 480, 10, 2, 80 },    { 0, 432000, 120, 0, 2, 20 },
};
// 0x7a2fc0: table B (+0x24). 0 (+0x138): seen on foot with a gun in hand.
const CrimeRule kB[12] = {
    { 0, 432000, 432000, 25, 0, 25 }, { 0, 120, 360, 25, 2, 40 },        { 0, 120, 360, 25, 2, 60 },
    { 0, 120, 120, 30, 2, 80 },       { 0, 120, 120, 35, 4, 90 },        { 0, 120, 120, 40, 4, 100 },
    { 0, 120, 120, 50, 5, 100 },      { 0, 120, 120, 40, 5, 100 },       { 0, 240, 480, 5, 2, 10 },
    { 0, 2400, 432000, 20, 2, 40 },   { 0, 2400, 432000, 20, 3, 50 },    { 0, 2400, 432000, 30, 4, 60 },
};

// 0x434230 with 0x71b514..0x71b530, index +0x1350 (somebody wanted): seen
// within 75 / 100 m in a cone of 45 / 90 degrees either side, heard within
// 30 / 50 m, both within 25 m (0x78ede8).
const float kSee2[2] = { 5625.0f, 10000.0f };
const float kCone[2] = { 0.70710677f, 0.0f };
const float kSteep[2] = { 0.70710677f, 0.70710677f };
const float kHear2[2] = { 900.0f, 2500.0f };
const float kNear2 = 625.0f;

const int kDispatchEvery = 2880;  // 0x430860: 1440 (0x78e9d4) / density 0.5 (0x4384e0)
const int kPoliceCars = 2;        // +0x2642 (4 in levels 0x38..0x3a)

}  // namespace

void Police::Reset(bool cops)
{
    auto keep = log;
    *this = Police();
    log = keep;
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
        }
        if (c.on && !raise) {
            if (c.repeat == 0) raise = true;
            else --c.repeat;
        }
        if (raise) {
            // +0x34 is set too (read by 0x434230; not used here)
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

// 0x434230: whether a police unit sees or hears the player (every second
// round of 13 ticks). The steepness test reads the direction's height part
// (inferred from the decompile).
void Police::Look(const float player[3], const std::vector<PoliceUnit>& units)
{
    seen_ = heard_ = false;
    const int w = wanted_ ? 1 : 0;
    for (const PoliceUnit& u : units) {
        const float d[3] = { player[0] - u.pos[0], player[1] - u.pos[1], player[2] - u.pos[2] };
        const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (d2 < kSee2[w]) {
            const float inv = d2 > 1e-6f ? 1.0f / std::sqrt(d2) : 0.0f;
            const float facing = (u.front[0] * d[0] + u.front[1] * d[1] + u.front[2] * d[2]) * inv;
            if (facing >= kCone[w] && std::fabs(d[1] * inv) < kSteep[w]) seen_ = true;
            if (d2 < kHear2[w]) heard_ = true;
            if (d2 < kNear2) seen_ = heard_ = true;
        }
    }
}

bool Police::Tick(const float player[3], bool inVehicle, bool gunInHand, const std::vector<PoliceUnit>& units,
                  int policeCars)
{
    ++tick_;
    // the sources (0x431bb0, before the records): seen on foot, gun in hand
    if (seen_ && !inVehicle && gunInHand) b_[0].now = true;
    Crimes(a_, 18, false);
    Crimes(b_, 12, true);
    bool send = false;
    if (dispatch_ > 0) --dispatch_;
    if (every13_ != 0) {
        --every13_;
        return false;
    }
    every13_ = 12;
    // +0x1358 alternates: group 0 has every second round
    group_ ^= 1;
    if (group_ != 0) return false;
    felony_ = std::min(std::max(raiseA_, raiseB_) + raiseC_, 1.0f);
    Look(player, units);
    wanted_ = felony_ > 0;
    // 0x435db0: a patrol car, while there are at most 2 units and fewer
    // than kPoliceCars police cars (the pursuit's own dispatch, when a felon
    // is known, is not here)
    if (cops_ && dispatch_ == 0) {
        dispatch_ = kDispatchEvery;
        send = units.size() <= 2 && policeCars < kPoliceCars;
    }
    if (log && (felony_ != logged_ || send)) {
        log("Police: felony %.2f (A %.2f, after B %.2f, B %.2f), %s%s, %zu units%s", felony_, raiseA_, raiseB_, raiseC_,
            seen_ ? "seen" : "not seen", heard_ ? ", heard" : "", units.size(), send ? ": a patrol car is sent" : "");
        logged_ = felony_;
    }
    return send;
}
