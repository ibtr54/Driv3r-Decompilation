// The city's road network (BOOT_TO_MENU.md section 107): the AIEX chunk of
// the .d3c (first GESR -> GERD -> AIEX), read by the traffic (0x410290..)
// through the pointers the loader relocates at [0x8af9dc]. Every table is a
// pair {count, offset from the pair}. Miami: 391 roads of 1043 segments,
// 2106 lanes, 2045 lane references (a lane as a car can drive it), 1843
// junction curves, 90 groups of traffic lights.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct RoadPoint
{
    float pos[3] = {};
    float dir[3] = { 0, 0, 1 };  // along the road, or the curve
    float piece = 0;             // the length of the straight piece it lies on
    int segment = 0;             // index into the road's segments, -1 on a curve
};

class RoadNetwork
{
public:
    struct Piece { float dir[3]; float length; };
    struct Segment  // +0x10, 0x30 bytes
    {
        float pos[3];
        float length;
        int kind;            // +0x1c: 0 straight, 1 bend, 2 sharp bend
        float fraction;      // +0x20: of the road's length
        int first, count;    // pieces_
    };
    struct Road  // +0x18, 0x1c bytes
    {
        float length;
        float inverse;       // +4: 1 / length (0x42dd20, 0x429140)
        int first, count;    // segments
        int light[2];        // +0x14 / +0x15: the group at the road's start / end (-1: none)
        int lightIndex[2];   // +0x16 / +0x17: which light of the group
        bool fast;           // +0x1b bit 0: 27 m/s instead of 18
    };
    struct Lane  // +0x20, 0xc bytes
    {
        float lateral, vertical;  // from the road's line
        int firstOffset, offsets; // +0x00's {lateral, vertical} added segment by segment
        int road;
    };
    struct Next { int ref; bool reversed; };
    struct LaneRef  // +0x50, 0x10 bytes
    {
        int lane, road;           // road: the entry of +0x48 (the same index)
        int firstConn, conns;     // into connIndex_
        std::vector<Next> next[2];// the continuation without a junction: [0] at the lane's start, [1] at its end
    };
    struct Conn  // +0x40, 0x20 bytes: a cubic Bezier between two lanes' ends
    {
        float p[4][3];
        int from, to;             // lane references
        bool reversed;            // the target is driven from its end (t = 1) down
        int speedClass;           // 0, 1, 2 (2: give way)
        int priority;             // +0x1f bits 2-3
        int turn;                 // bits 4-5: 0 / 1 a turn, 2 straight on
        int firstConflict, conflicts;  // into connIndex_: curves that cross this one
    };
    struct Entry  // +0x48, 0x2c bytes: the lanes of a road
    {
        std::vector<int> forward, back, parking;  // lane references
        std::vector<int> walk;                    // +0x1c: the footpaths (peds.h)
        // +0 / +4 (counts +8 / +9), as a lane reference's: the roads met at
        // the road's start ([0]) and end ([1]), each {entry, driven from
        // its end}; +0xa the road itself (0x42f020, 0x42f200)
        std::vector<Next> link[2];
    };
    struct Lights  // +0x28: states 0 red, 1 green, 2 amber
    {
        std::vector<int> state;
        int current = 0;
        float timer = 0;
    };

    // The AIEX chunk of a .d3c. False: none, or a table out of range.
    bool Load(const std::vector<uint8_t>& d3c);
    const char* Error() const { return error_; }
    bool Ready() const { return !refs.empty(); }

    std::vector<Segment> segments;
    std::vector<Road> roads;
    std::vector<Lane> lanes;
    std::vector<LaneRef> refs;
    std::vector<Conn> conns;
    std::vector<Entry> entries;
    std::vector<Lights> lights;
    std::vector<int> connIndex;   // +0x78: connection numbers
    float parkingOffset[2] = {};  // +0xc0, +0xc4: 0.1 + 0.9 x random

    float Length(int ref) const { return roads[size_t(lanes[size_t(refs[size_t(ref)].lane)].road)].length; }
    // 0x407970: the lane's point at t (0..1 of the road's length).
    RoadPoint LanePoint(int lane, float t) const;
    RoadPoint RefPoint(int ref, float t) const { return LanePoint(refs[size_t(ref)].lane, t); }
    RoadPoint CurvePoint(int conn, float t) const;
    // 0x408040 / 0x4082f0: the road's centre line at t and its direction.
    RoadPoint RoadCentre(int road, float t) const;
    // 0x408b40: the nearest point of the road's centre line to p (per
    // segment its pieces, 0x404920): t, the squared distance and the point.
    float Project(int road, const float p[3], float& dist2, float point[3]) const;
    // 0x42f450 -> 0x417270 -> 0x40ec40: the nearest road to p, its squared
    // distance and t; -1: none. Stand-in for the world grid's walk: every
    // road.
    int NearestRoad(const float p[3], float& dist2, float& t) const;
    // 0x408920: how the road bends between t0 and t1: 0 not, 1, 2 sharply
    // (a segment of that kind, or two whose directions' dot is below 0.85).
    int Bend(int road, float t0, float t1) const;
    // The straight piece of the road at t as a car driving it meets it: its
    // length, how far along it is, and the next piece's length (0: the last).
    void PieceAt(int road, float t, bool reversed, float& length, float& along, float& next) const;
    // 0x4305e0: the lights' clock: red -> green, 16 s, amber, 4 s, then the
    // next of the group.
    void TickLights(float seconds);
    // 0x4172e0 -> 0x4121a0 -> 0x403010, as the police's crimes call it (with
    // 1, 1: the driving lanes): the nearest lane to p, how far (3D), t on
    // its road and the point there; reversed: a back lane (driven from t = 1).
    // Stand-in for the walk of the graph's cells outwards from p's (0x403170):
    // every road whose segments come near.
    struct NearLane { int ref = -1, road = -1; float distance = 1e6f, t = 0.5f; bool reversed = false; RoadPoint point; };
    NearLane Nearest(const float p[3]) const;
    // A light's state (Lights::state; 0 red, 1 green, 2 amber), -1: none.
    int LightState(int group, int index) const
    {
        if (group < 0 || size_t(group) >= lights.size() || index < 0 || size_t(index) >= lights[size_t(group)].state.size())
            return -1;
        return lights[size_t(group)].state[size_t(index)];
    }

private:
    std::vector<Piece> pieces_;
    struct Offset { float lateral, vertical; };
    std::vector<Offset> offsets_;
    const char* error_ = "";
};
