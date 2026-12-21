#include "chase.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>
#include <unordered_map>

namespace {

const float kOrigin = -9600.0f;  // a multiple of 480 below every city: the tiles' cells line up (200 a tile, even)
const int kTileCells = 200;
const size_t kRow = 0x4b;

float F32(const std::vector<uint8_t>& d, size_t o) { float v; memcpy(&v, &d[o], 4); return v; }

// 0x7e5d84: a cell's value -> the class a mover takes there (0x42d310)
const int kClassOf[8] = { 0, 1, 2, 0, 4, 5, 0, 0 };
// 0x7e5d94 (u16): per mover class the values it may enter
const int kEnter[8] = { 0, 3, 7, 0, 6, 0, 0, 7 };
// 0x7e5d8c: the entered bits -> the mover's new class
const int kNext[8] = { 0, 1, 2, 0, 4, 7, 0, 0 };
// 0x71b4b0 / 0x71b4c4: per direction (column, row) to the neighbour, from
// an even / an odd column
const int kStep[2][6][2] = { { { -1, 0 }, { -1, -1 }, { 0, -1 }, { 1, -1 }, { 1, 0 }, { 0, 1 } },
                             { { -1, 1 }, { -1, 0 }, { 0, -1 }, { 1, 0 }, { 1, 1 }, { 0, 1 } } };

// The sector's direction: sector 5 = +z, 4 = 60 degrees towards +x, ...
void SectorDir(int s, float& x, float& z)
{
    const float a = float(5 - s) * 1.04719755f;
    x = std::sin(a), z = std::cos(a);
}

}  // namespace

void ChaseGrid::Clear()
{
    tiles_.clear();
    at_.clear();
}

bool ChaseGrid::Add(const std::vector<uint8_t>& d, size_t off, size_t size)
{
    if (size < 12 + kTileCells * kRow || off + size > d.size()) return false;
    Tile t;
    t.x = F32(d, off + 4), t.z = F32(d, off + 8);
    t.rows.assign(d.begin() + ptrdiff_t(off + 12), d.begin() + ptrdiff_t(off + 12 + kTileCells * kRow));
    const int tx = int(std::floor((t.x - kOrigin) / 480.0f + 0.5f)), tz = int(std::floor((t.z - kOrigin) / 480.0f + 0.5f));
    at_[{ tx, tz }] = tiles_.size();
    tiles_.push_back(std::move(t));
    return true;
}

void ChaseGrid::CellOf(float x, float z, int& col, int& row) const
{
    col = int(std::floor((x - kOrigin) * 0.416666657f));
    row = int(std::floor((z - kOrigin) * 0.416666657f - float(col & 1) * 0.5f));
}

void ChaseGrid::Centre(int col, int row, float& x, float& z) const
{
    x = (float(col) + 0.5f) * kCell + kOrigin;
    z = (float(row) + float((col & 1) + 1) * 0.5f) * kCell + kOrigin;
}

int ChaseGrid::Value(int col, int row) const
{
    const int tx = col >= 0 ? col / kTileCells : -1, tz = row >= 0 ? row / kTileCells : -1;
    const auto it = at_.find({ tx, tz });
    if (it == at_.end()) return -1;
    const int c = col - tx * kTileCells, r = row - tz * kTileCells;
    // a line of 0x4b bytes per column (x), its 200 cells along z (rows)
    const uint8_t* p = tiles_[it->second].rows.data() + size_t(c) * kRow;
    const int bit = r * 3;
    const unsigned v = unsigned(p[bit >> 3]) | (size_t(bit >> 3) + 1 < kRow ? unsigned(p[(bit >> 3) + 1]) << 8 : 0u);
    return int((v >> (bit & 7)) & 7);
}

int ChaseGrid::Sector(float a)
{
    if (a > 2.61799383f) return 2;
    if (a > 1.57079637f) return 3;
    if (a > 0.52359879f) return 4;
    if (a > -0.52359879f) return 5;
    if (a > -1.57079637f) return 0;
    if (a > -2.61799383f) return 1;
    return 2;
}

int ChaseGrid::StartClass(int col, int row) const
{
    const int v = Value(col, row);
    if (v < 0) return 1;
    const int c = kClassOf[v];
    return c == 5 ? 4 : c;
}

float ChaseGrid::Cost(int col, int row, int cls, int& next) const
{
    const int v = Value(col, row);
    if (v < 0) {  // 0x42d030: no tile -> class 1
        next = 1;
        return kCell;
    }
    const int bits = kEnter[cls & 7] & v;
    if (!bits) return kBlocked;
    next = kNext[bits];
    return kCell;
}

float ChaseGrid::Movers(const ChaseObstacles& o, float x, float z, float along)
{
    // each box moved on by its velocity x (0.5 x own speed + along) / own
    // speed (0x7a146c), then the point's square across its way against
    // ((own + its width) x 0.5)^2 (0x78e864) and along it against ((own + its
    // length) x 0.6)^2 (0x78e8e4)
    const float inv = o.speed != 0.0f ? std::fabs(1.0f / o.speed) : 0.0f;
    float m = 1.0f;
    for (const ChaseObstacles::Box& b : o.boxes) {
        const float t = (0.5f * o.speed + along) * inv;
        const float ox = x - (t * b.vx + b.x), oz = z - (t * b.vz + b.z);
        const float vv = b.vx * b.vx + b.vz * b.vz;
        const float p = vv == 0.0f ? 0.0f : (oz * b.vz + ox * b.vx) / vv;
        const float along2 = p * b.vx * p * b.vx + p * b.vz * p * b.vz;
        const float across2 = ox * ox + oz * oz - along2;
        float w = (o.width + b.width) * 0.5f, l = (o.length + b.length) * 0.6f;
        w *= w, l *= l;
        if (across2 < w && along2 < l) return kBlocked;
        if (across2 < w * 1.22474492f && along2 < l * 1.22474492f) m += m;
    }
    return m;
}

bool ChaseGrid::Search(const float from[2], float heading, float speed, const float to[2], float toHeading, float toSpeed,
                       std::vector<float>& path, int* expanded, const ChaseObstacles* movers,
                       std::vector<int>* sectors) const
{
    path.clear();
    if (expanded) *expanded = 0;
    if (tiles_.empty()) return false;
    struct Node
    {
        int col, row, cls, dir, turn;
        float g, f;
        int parent;
    };
    std::vector<Node> nodes;
    auto key = [](int col, int row, int cls, int dir) {
        return (uint64_t(uint32_t(col)) << 32) ^ (uint64_t(uint32_t(row)) << 8) ^ uint64_t(cls << 4 | dir);
    };
    // the goals (0x42a2f0): the target's cell with its heading's sector, the
    // second the opposite one when it is slower than 5 (0x78e954), the
    // first again when faster than 10 (0x78e9b8); class 7 matches any
    int gc, gr;
    CellOf(to[0], to[1], gc, gr);
    const int g1 = Sector(toHeading);
    const int g2 = std::fabs(toSpeed) > 10.0f ? g1 : std::fabs(toSpeed) < 5.0f ? (g1 + 3) % 6 : g1;
    float gx, gz;
    Centre(gc, gr, gx, gz);
    // 0x42d3a0 with the grid's mode 0 (+0xa8 = 0, the view at +0x29c that
    // the car's chaser uses): the squared distance plus the turns to face
    // the goal and to take its heading, each (1 - cos) x pi / 2 x 2.118
    auto estimate = [&](const Node& n, int goalDir) {
        float cx, cz, dx, dz, hx, hz;
        Centre(n.col, n.row, cx, cz);
        SectorDir(n.dir, dx, dz);
        SectorDir(goalDir, hx, hz);
        const float ox = gx - cx, oz = gz - cz, d2 = ox * ox + oz * oz, d = std::sqrt(d2);
        const float face = d > 0 ? 1.0f - (dx * ox + dz * oz) / d : 0.0f;
        const float take = 1.0f - (dx * hx + dz * hz);
        return d2 + (face + take) * 1.57079637f * 2.11803389f;
    };
    auto h = [&](const Node& n) { return std::min(estimate(n, g1), estimate(n, g2)); };
    auto isGoal = [&](const Node& n) { return n.col == gc && n.row == gr && (n.dir == g1 || n.dir == g2); };
    struct Open
    {
        float f;
        int i;
        bool operator<(const Open& o) const { return f > o.f; }
    };
    std::priority_queue<Open> open;
    std::unordered_map<uint64_t, float> best;
    // the starts: the car's cell with its heading's sector, and the
    // opposite one below 5 (0x42a2f0 on the car's own record)
    int sc, sr;
    CellOf(from[0], from[1], sc, sr);
    const int s1 = Sector(heading), s2 = std::fabs(speed) < 5.0f ? (s1 + 3) % 6 : s1;
    for (int s : { s1, s2 }) {
        Node n{ sc, sr, StartClass(sc, sr), s, 0, 0, 0, -1 };
        if (best.count(key(n.col, n.row, n.cls, n.dir))) continue;
        n.f = h(n);
        best[key(n.col, n.row, n.cls, n.dir)] = 0;
        nodes.push_back(n);
        open.push({ n.f, int(nodes.size()) - 1 });
    }
    int found = -1, steps = 0;
    while (!open.empty() && steps < 4000) {
        const Open o = open.top();
        open.pop();
        const Node cur = nodes[size_t(o.i)];
        const auto bk = best.find(key(cur.col, cur.row, cur.cls, cur.dir));
        if (bk != best.end() && bk->second + 0.005f < cur.g) continue;  // a better way was found (0x78ec34)
        ++steps;
        if (isGoal(cur)) {
            found = o.i;
            break;
        }
        // 0x42cbf0: the five neighbours from two sectors left to two right
        float cost[5];
        Node next[5];
        bool any = false;
        for (int k = 0; k < 5; ++k) {
            const int dir = (cur.dir + 4 + k) % 6;
            const int* st = kStep[cur.col & 1][dir];
            Node n{ cur.col + st[0], cur.row + st[1], 7, dir, k - 2, 0, 0, o.i };
            int cls = cur.cls;
            cost[k] = Cost(n.col, n.row, cur.cls, cls);
            if (movers && cost[k] < kBlocked) {
                float x, z;
                Centre(n.col, n.row, x, z);
                cost[k] *= Movers(*movers, x, z, cur.g);
            }
            n.cls = cls;
            if (st[0] != 0) cost[k] *= 1.11803401f;  // 0x78ecd4
            next[k] = n;
            any = any || cost[k] > 999998.0f;      // 0x78ef10
        }
        // beside a blocked one the costs double; anything blocked: x 3
        float twice[5];
        memcpy(twice, cost, sizeof(cost));
        for (int k = 0; k < 5; ++k)
            if (cost[k] > 999998.0f) {
                if (k != 0) twice[k - 1] += twice[k - 1];
                if (k != 4) twice[k + 1] += twice[k + 1];
            }
        const float many = any ? 3.0f : 1.0f;
        // only a turn of one sector, and not twice the same way (+0x16)
        const int lo = cur.turn == -1 ? 2 : 1, hi = cur.turn != 1 ? 3 : 2;
        for (int k = lo; k <= hi; ++k) {
            if (cost[k] > 999998.0f) continue;
            Node n = next[k];
            n.g = cur.g + (k == 2 ? 1.0f : 0.863390f) * twice[k] * many;  // 0x78ef0c
            const uint64_t nk = key(n.col, n.row, n.cls, n.dir);
            const auto it = best.find(nk);
            if (it != best.end() && it->second <= n.g + 0.005f) continue;
            if (open.size() >= 600) break;  // 0x42ad20: state 5
            best[nk] = n.g;
            n.f = n.g + h(n);
            nodes.push_back(n);
            open.push({ n.f, int(nodes.size()) - 1 });
        }
    }
    if (expanded) *expanded = steps;
    if (found < 0) return false;
    std::vector<int> chain;
    for (int i = found; i >= 0; i = nodes[size_t(i)].parent) chain.push_back(i);
    for (size_t k = chain.size() - 1; k-- > 0;) {  // without the start
        float x, z;
        Centre(nodes[size_t(chain[k])].col, nodes[size_t(chain[k])].row, x, z);
        path.push_back(x);
        path.push_back(z);
        if (sectors) sectors->push_back(nodes[size_t(chain[k])].dir);
    }
    return true;
}

void ChaseGrid::SectorWay(int sector, float& x, float& z)
{
    static const float kWay[6][2] = { { -0.866025f, 0.5f }, { -0.866025f, -0.5f }, { 0.0f, -1.0f },
                                      { 0.866025f, -0.5f }, { 0.866025f, 0.5f },   { 0.0f, 1.0f } };
    if (sector < 0 || sector > 5) { x = z = 0; return; }
    x = kWay[sector][0], z = kWay[sector][1];
}

float ChaseGrid::SectorHeading(int sector)
{
    float x, z;
    SectorWay(sector, x, z);
    return std::atan2(x, z);
}
