// The chase's road route: see route.h.
#include "route.h"

#include <algorithm>
#include <cmath>

namespace Route
{

RoutePiece Piece(int road, float t0, float t1)
{
    RoutePiece p;
    p.road = road, p.t0 = t0, p.t1 = t1;
    p.reversed = !(t0 < t1);
    return p;
}

RoutePiece Whole(int road, bool reversed)
{
    RoutePiece p;
    p.road = road, p.reversed = reversed;
    p.t0 = reversed ? 1.0f : 0.0f, p.t1 = reversed ? 0.0f : 1.0f;
    return p;
}

void Way(const RoadNetwork& net, int road, float t, bool reversed, float& x, float& z)
{
    const RoadPoint q = net.RoadCentre(road, t);
    x = q.dir[0], z = q.dir[2];
    if (reversed) x = -x, z = -z;
}

float PieceCost(const RoadNetwork& net, const RoutePiece& p)
{
    float ax, az, bx, bz;
    Way(net, p.road, p.t0, p.reversed, ax, az);
    Way(net, p.road, p.t1, p.reversed, bx, bz);
    return std::fabs(p.t0 - p.t1) * net.roads[size_t(p.road)].length + (2.0f - (ax * bx + az * bz)) * 30.0f;
}

float Estimate(const RoadNetwork& net, const RoutePiece& a, const RoutePiece& b)
{
    // 0x408160 -> 0x403fe0: the road's centre at t = 1 driven forward, 0 back
    const RoadPoint p = net.RoadCentre(a.road, a.reversed ? 0.0f : 1.0f);
    const RoadPoint q = net.RoadCentre(b.road, b.reversed ? 0.0f : 1.0f);
    const float d[3] = { p.pos[0] - q.pos[0], p.pos[1] - q.pos[1], p.pos[2] - q.pos[2] };
    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
}

float LinkCost(const RoadNetwork& net, const RoutePiece& from, const RoutePiece& to)
{
    for (const RoadNetwork::Next& n : net.entries[size_t(from.road)].link[from.reversed ? 0 : 1])
        if (n.ref == to.road && n.reversed == to.reversed) return PieceCost(net, to);
    return 999999.875f;
}

int Search(const RoadNetwork& net, const RoutePiece start[2], const RoutePiece goal[2], std::vector<RoutePiece>& out,
           int* steps)
{
    struct Node
    {
        RoutePiece p;
        float g = 0, h = 0, f = 0;
        int parent = -1;
        bool open = false, closed = false;
    };
    std::vector<Node> nodes;
    std::vector<int> open;  // a heap on f (0x42efb0 / 0x42b550)
    auto less = [&](int a, int b) { return nodes[size_t(a)].f > nodes[size_t(b)].f; };
    const bool twoGoals = !goal[1].Same(goal[0]);
    auto estimate = [&](const RoutePiece& p) {
        const float a = Estimate(net, p, goal[0]);
        const float b = twoGoals ? Estimate(net, p, goal[1]) : 999999.0f;  // 0x78eccc
        return std::min(a, b);
    };
    auto push = [&](int i) {
        nodes[size_t(i)].open = true;
        open.push_back(i);
        std::push_heap(open.begin(), open.end(), less);
    };
    // 0x42e470: the starts, g 0, h the nearer goal's estimate
    for (int s = 0; s < 2; ++s) {
        if (s == 1 && start[1].Same(start[0])) break;
        Node n;
        n.p = start[s];
        n.h = n.f = estimate(n.p);
        nodes.push_back(n);
        push(int(nodes.size()) - 1);
    }
    // +0xe78: duplicates are looked for only when the start is further than
    // 500000 (707 m) from the goal, squared
    const bool far = nodes[0].h > 500000.0f;
    int state = 2, found = -1, n = 0;
    for (; n < 100 && state == 2; ++n) {  // 0x42e250's 100 steps
        if (open.empty()) { state = 4; break; }
        std::pop_heap(open.begin(), open.end(), less);
        const int cur = open.back();
        open.pop_back();
        nodes[size_t(cur)].open = false;
        const RoutePiece cp = nodes[size_t(cur)].p;
        if (cp.Same(goal[0]) || cp.Same(goal[1])) {
            found = cur;
            state = 3;
            break;
        }
        // 0x42f020: the successors, each g = the parent's + its own cost
        std::vector<RoutePiece> next;
        if (cp.t1 != 1.0f && cp.t1 != 0.0f) {
            next.push_back(Piece(cp.road, cp.t1, cp.reversed ? 0.0f : 1.0f));
        } else {
            for (const RoadNetwork::Next& l : net.entries[size_t(cp.road)].link[cp.reversed ? 0 : 1]) {
                if (l.ref == cp.road && l.reversed == cp.reversed) continue;
                next.push_back(Whole(l.ref, l.reversed));
            }
        }
        const float g0 = nodes[size_t(cur)].g;
        for (const RoutePiece& q : next) {
            const float g = g0 + PieceCost(net, q);
            if (far) {
                int same = -1;
                for (int o : open)
                    if (nodes[size_t(o)].p.Same(q)) { same = o; break; }
                if (same < 0) {
                    int shut = -1;
                    for (size_t c = 0; c < nodes.size(); ++c)
                        if (nodes[c].closed && nodes[c].p.Same(q)) { shut = int(c); break; }
                    if (shut >= 0) {
                        if (nodes[size_t(shut)].g < g + 0.005f) continue;  // 0x78ec34
                        nodes[size_t(shut)].closed = false;                 // 0x42b500
                    }
                } else {
                    if (!(g < nodes[size_t(same)].g)) continue;
                    open.erase(std::find(open.begin(), open.end(), same));  // 0x42eeb0
                    std::make_heap(open.begin(), open.end(), less);
                    nodes[size_t(same)].open = false;
                }
            }
            if (open.size() >= 600) { state = 5; break; }
            Node m;
            m.p = q;
            m.g = g;
            m.h = estimate(q);
            m.f = m.h + g;
            m.parent = cur;
            nodes.push_back(m);
            push(int(nodes.size()) - 1);
        }
        nodes[size_t(cur)].closed = true;
    }
    if (steps) *steps = n;
    out.clear();
    if (state == 3) {
        std::vector<int> chain;
        for (int i = found; i >= 0; i = nodes[size_t(i)].parent) chain.push_back(i);
        for (size_t k = chain.size(); k-- > 0;) out.push_back(nodes[size_t(chain[k])].p);
    } else {
        out.push_back(start[0]);
    }
    return state;
}

RoadPoint Point(const RoadNetwork& net, int road, bool reversed, float t)
{
    const RoadNetwork::Entry& e = net.entries[size_t(road)];
    const std::vector<int>* lanes = reversed ? &e.back : &e.forward;
    if (lanes->empty()) lanes = reversed ? &e.forward : &e.back;
    if (lanes->empty()) return net.RoadCentre(road, t);
    return net.RefPoint(lanes->back(), t);
}

}  // namespace Route
