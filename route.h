#pragma once
// The chase's road route (BOOT_TO_MENU.md section 122): the search over the
// road network's roads (the AIEX entries, +0x4c, each driven one way or the
// other) that a chaser makes from itself to its target (0x42dd20 starts it,
// 0x42e250 runs it: 0x42e470 sets it up, 0x42e7b0 steps it, up to 100
// steps, 0x42e330 copies the way out).
//
// A piece is {road, driven from its end, t0, t1} (0x42f5c0: reversed when
// t0 is not below t1). Costs (0x42f300): the piece's length plus 30 x
// (2 - the dot of the road's way (x, z) at t0 and at t1); the estimate
// (0x42f380): the squared distance between the two pieces' exit ends
// (t = 1 driven forward, 0 reversed). The successors (0x42f020): a piece
// ending inside its road goes on to the road's end; else every road met at
// the exit end ({entry, reversed}: t0 1 and t1 0 when reversed), but the
// same road the same way.
#include "roads.h"
#include <vector>

struct RoutePiece
{
    int road = -1;
    bool reversed = false;
    float t0 = 0, t1 = 1;
    bool Same(const RoutePiece& o) const { return road == o.road && reversed == o.reversed; }
};

namespace Route
{
// 0x42f5c0: the piece {road, t0, t1}.
RoutePiece Piece(int road, float t0, float t1);
// 0x42f590: the whole road one way.
RoutePiece Whole(int road, bool reversed);
// 0x4082f0 (x, z), negated when reversed (0x417d10).
void Way(const RoadNetwork& net, int road, float t, bool reversed, float& x, float& z);
float PieceCost(const RoadNetwork& net, const RoutePiece& p);                  // 0x42f300
float Estimate(const RoadNetwork& net, const RoutePiece& a, const RoutePiece& b);  // 0x42f380
// 0x42f200: the cost of `to` when it is met at `from`'s exit end, else
// 999999.875.
float LinkCost(const RoadNetwork& net, const RoutePiece& from, const RoutePiece& to);
// 0x42e470 + 0x42e7b0 x 100 + 0x42e330: from start[0] (and start[1] when it
// is another road or way) to goal[0] or goal[1]. out: the way, start first.
// Returns the search's state: 3 found, 4 no more open nodes, 5 the open
// list full (600), 2 still searching after 100 steps; on all but 3 the way
// is the first start alone (as 0x42e330 copies it).
int Search(const RoadNetwork& net, const RoutePiece start[2], const RoutePiece goal[2], std::vector<RoutePiece>& out,
           int* steps = nullptr);
// 0x40fc60 / 0x40fcc0 / 0x407970 / 0x408040: the point a chaser aims at on
// a road at t: the last lane of the way it is driven (+0xc forward, +0x14
// back), else the last of the other way, else the centre line.
RoadPoint Point(const RoadNetwork& net, int road, bool reversed, float t);
}  // namespace Route
