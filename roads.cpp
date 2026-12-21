// The city's road network: see roads.h.
#include "roads.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

// The AIEX chunk, every read checked.
struct Block
{
    const uint8_t* d = nullptr;
    size_t size = 0;
    bool ok = true;
    template <class T> T Get(size_t o)
    {
        T v = {};
        if (o + sizeof(T) > size) ok = false;
        else memcpy(&v, d + o, sizeof(T));
        return v;
    }
    uint32_t U32(size_t o) { return Get<uint32_t>(o); }
    uint16_t U16(size_t o) { return Get<uint16_t>(o); }
    uint8_t U8(size_t o) { return Get<uint8_t>(o); }
    float F32(size_t o) { return Get<float>(o); }
    void Vec(size_t o, float out[3]) { for (int k = 0; k < 3; ++k) out[k] = F32(o + 4 * size_t(k)); }
    // A pair {count, offset from the pair}, the records inside the block.
    size_t Table(size_t o, size_t stride, size_t& count)
    {
        count = U32(o);
        const size_t at = o + U32(o + 4);
        if (count > size || at > size || count * stride > size - at) ok = false, count = 0;
        return at;
    }
};

bool FindChild(const std::vector<uint8_t>& d, size_t chunk, const char* tag, size_t& off, size_t& size)
{
    auto u32 = [&](size_t o) { uint32_t v = 0; if (o + 4 <= d.size()) memcpy(&v, &d[o], 4); return v; };
    if (chunk + 16 > d.size() || memcmp(&d[chunk], "CHNK", 4) != 0) return false;
    const uint32_t n = u32(chunk + 8);
    for (uint32_t k = 0; k < n; ++k) {
        const size_t e = chunk + 16 + size_t(k) * 16;
        if (e + 16 > d.size()) return false;
        if (memcmp(&d[e], tag, 4) != 0) continue;
        off = chunk + u32(e + 4);
        size = u32(e + 12);
        return off < d.size() && size <= d.size() - off;
    }
    return false;
}

}  // namespace

bool RoadNetwork::Load(const std::vector<uint8_t>& d)
{
    *this = RoadNetwork();
    size_t gesr = 0, gerd = 0, off = 0, size = 0, n = 0;
    if (!FindChild(d, 0, "GESR", gesr, size) || !FindChild(d, gesr, "GERD", gerd, size) ||
        !FindChild(d, gerd, "AIEX", off, size)) {
        error_ = "no AIEX chunk";
        return false;
    }
    Block b;
    b.d = &d[off];
    b.size = size;

    size_t at = b.Table(0x00, 8, n);
    for (size_t i = 0; i < n; ++i) offsets_.push_back({ b.F32(at + 8 * i), b.F32(at + 8 * i + 4) });

    at = b.Table(0x10, 0x30, n);
    for (size_t i = 0; i < n && b.ok; ++i) {
        const size_t p = at + 0x30 * i;
        Segment s;
        b.Vec(p, s.pos);
        s.length = b.F32(p + 0x0c);
        s.count = int(b.U32(p + 0x14));
        s.first = int(pieces_.size());
        s.kind = int(b.U32(p + 0x1c));
        s.fraction = b.F32(p + 0x20);
        const size_t list = p + 0x14 + b.U32(p + 0x18);
        if (s.count < 1 || s.count > 4096) { b.ok = false; break; }
        for (int k = 0; k < s.count && b.ok; ++k) {
            Piece q;
            b.Vec(list + 16 * size_t(k), q.dir);
            q.length = b.F32(list + 16 * size_t(k) + 12);
            pieces_.push_back(q);
        }
        segments.push_back(s);
    }

    at = b.Table(0x18, 0x1c, n);
    for (size_t i = 0; i < n; ++i) {
        const size_t p = at + 0x1c * i;
        Road r;
        r.length = b.F32(p);
        r.inverse = b.F32(p + 4);
        r.first = b.U16(p + 0x0e);
        r.count = b.U8(p + 0x18);
        for (int k = 0; k < 2; ++k) {
            const int g = b.U8(p + 0x14 + size_t(k));
            r.light[k] = g == 0xff ? -1 : g;
            r.lightIndex[k] = b.U8(p + 0x16 + size_t(k));
        }
        r.fast = (b.U8(p + 0x1b) & 1) != 0;
        if (r.count < 1 || size_t(r.first + r.count) > segments.size() || !(r.length > 0)) b.ok = false;
        roads.push_back(r);
    }

    at = b.Table(0x20, 0x0c, n);
    for (size_t i = 0; i < n; ++i) {
        const size_t p = at + 0x0c * i;
        Lane l;
        l.lateral = b.F32(p);
        l.vertical = b.F32(p + 4);
        l.firstOffset = b.U16(p + 8);
        const uint16_t w = b.U16(p + 0x0a);
        l.road = w & 0x1ff;
        l.offsets = w >> 9;
        if (size_t(l.road) >= roads.size() || size_t(l.offsets ? l.firstOffset + l.offsets : 0) > offsets_.size()) b.ok = false;
        lanes.push_back(l);
    }

    at = b.Table(0x28, 0x10, n);
    for (size_t i = 0; i < n; ++i) {
        const size_t p = at + 0x10 * i;
        Lights g;
        const size_t count = b.U32(p), list = p + 4 + b.U32(p + 4);
        if (count < 1 || count > 64) { b.ok = false; break; }
        for (size_t k = 0; k < count; ++k) g.state.push_back(int(b.U32(list + 4 * k)));
        g.current = int(b.U32(p + 8) % count);
        g.timer = b.F32(p + 0x0c);
        lights.push_back(g);
    }
    for (const Road& r : roads)
        for (int k = 0; k < 2; ++k)
            if (r.light[k] >= 0 && (size_t(r.light[k]) >= lights.size() ||
                                    size_t(r.lightIndex[k]) >= lights[size_t(r.light[k])].state.size())) b.ok = false;

    size_t refCount = 0;
    const size_t refAt = b.Table(0x50, 0x10, refCount);
    size_t entryCount = 0;
    const size_t entryAt = b.Table(0x48, 0x2c, entryCount);
    size_t connCount = 0;
    const size_t connAt = b.Table(0x40, 0x20, connCount);
    const size_t index = 0x78 + b.U32(0x78);  // relative to its own place

    size_t used = 0;
    for (size_t i = 0; i < refCount && b.ok; ++i) {
        const size_t p = refAt + 0x10 * i;
        LaneRef r;
        r.lane = b.U16(p + 0x0a);
        r.firstConn = b.U16(p + 0x0c);
        const uint16_t w = b.U16(p + 0x0e);
        r.road = w & 0x3ff;
        r.conns = w >> 10;
        for (size_t s = 0; s < 2; ++s) {
            const size_t count = b.U8(p + 8 + s), list = p + 4 * s + b.U32(p + 4 * s);
            for (size_t k = 0; k < count; ++k) {
                const uint16_t v = b.U16(list + 2 * k);
                if (size_t(v & 0x7fff) >= refCount) b.ok = false;
                r.next[s].push_back({ v & 0x7fff, (v & 0x8000) != 0 });
            }
        }
        if (size_t(r.lane) >= lanes.size() || size_t(r.road) >= entryCount) b.ok = false;
        used = std::max(used, size_t(r.firstConn + r.conns));
        refs.push_back(std::move(r));
    }

    for (size_t i = 0; i < connCount && b.ok; ++i) {
        const size_t p = connAt + 0x20 * i;
        Conn c = {};
        b.Vec(p, c.p[1]);
        b.Vec(p + 0x10, c.p[2]);
        c.to = b.U16(p + 0x0c);
        c.from = b.U16(p + 0x0e);
        c.firstConflict = b.U16(p + 0x1c);
        const uint8_t e = b.U8(p + 0x1e), f = b.U8(p + 0x1f);
        c.conflicts = e & 0x7f;
        c.speedClass = (e & 0x80) ? 2 : (f & 0x80) ? 1 : 0;
        c.reversed = (f & 1) != 0;
        c.priority = (f >> 2) & 3;
        c.turn = (f >> 4) & 3;
        if (size_t(c.to) >= refs.size() || size_t(c.from) >= refs.size()) { b.ok = false; break; }
        memcpy(c.p[0], RefPoint(c.from, (f & 2) ? 1.0f : 0.0f).pos, sizeof(c.p[0]));
        memcpy(c.p[3], RefPoint(c.to, (f & 1) ? 1.0f : 0.0f).pos, sizeof(c.p[3]));
        used = std::max(used, size_t(c.firstConflict + c.conflicts));
        conns.push_back(c);
    }
    for (size_t k = 0; k < used && b.ok; ++k) {
        const int c = b.U16(index + 2 * k);
        if (size_t(c) >= conns.size()) b.ok = false;
        connIndex.push_back(c);
    }

    for (size_t i = 0; i < entryCount && b.ok; ++i) {
        const size_t p = entryAt + 0x2c * i;
        Entry e;
        auto list = [&](size_t o, std::vector<int>& out) {
            size_t count = 0;
            const size_t t = b.Table(p + o, 4, count);
            for (size_t k = 0; k < count; ++k) {
                const size_t r = t + 4 * k + size_t(int32_t(b.U32(t + 4 * k)));
                if (r < refAt || (r - refAt) % 0x10 || (r - refAt) / 0x10 >= refCount) b.ok = false;
                else out.push_back(int((r - refAt) / 0x10));
            }
        };
        list(0x0c, e.forward);
        list(0x14, e.back);
        list(0x1c, e.walk);
        list(0x24, e.parking);
        for (size_t s = 0; s < 2; ++s) {
            const size_t count = b.U8(p + 8 + s), at2 = p + 4 * s + size_t(int32_t(b.U32(p + 4 * s)));
            for (size_t k = 0; k < count; ++k) {
                const uint16_t v = b.U16(at2 + 2 * k);
                if (size_t(v & 0x7fff) >= entryCount) b.ok = false;
                e.link[s].push_back({ v & 0x7fff, (v & 0x8000) != 0 });
            }
        }
        entries.push_back(std::move(e));
    }
    parkingOffset[0] = b.F32(0xc0);
    parkingOffset[1] = b.F32(0xc4);
    if (b.ok && entries.size() == roads.size()) return true;
    *this = RoadNetwork();
    error_ = "AIEX tables out of range";
    return false;
}

RoadPoint RoadNetwork::LanePoint(int lane, float t) const
{
    const Lane& l = lanes[size_t(lane)];
    const Road& r = roads[size_t(l.road)];
    t = std::min(1.0f, std::max(0.0f, t));
    float lateral = l.lateral, vertical = l.vertical, u = 0;
    int k = 0;
    for (;; ++k) {
        const Segment& s = segments[size_t(r.first + k)];
        const bool last = k + 1 == r.count;
        if (t <= s.fraction || last) {
            u = s.fraction > 0 ? std::min(1.0f, t / s.fraction) : 0.0f;
            if (k < l.offsets) {
                const Offset& o = offsets_[size_t(l.firstOffset + k)];
                lateral += o.lateral * u, vertical += o.vertical * u;
            }
            break;
        }
        if (k < l.offsets) {
            const Offset& o = offsets_[size_t(l.firstOffset + k)];
            lateral += o.lateral, vertical += o.vertical;
        }
        t -= s.fraction;
    }
    const Segment& s = segments[size_t(r.first + k)];
    RoadPoint out;
    out.segment = k;
    for (int c = 0; c < 3; ++c) out.pos[c] = s.pos[c];
    float want = u * s.length;
    for (int i = 0; i < s.count; ++i) {
        const Piece& q = pieces_[size_t(s.first + i)];
        const bool end = want <= q.length || i + 1 == s.count;
        const float w = end ? want : q.length;
        for (int c = 0; c < 3; ++c) out.pos[c] += q.dir[c] * w, out.dir[c] = q.dir[c];
        out.piece = q.length;
        if (end) break;
        want -= w;
    }
    // right = (-dir.z, 0, dir.x)
    out.pos[0] += -out.dir[2] * lateral;
    out.pos[1] += vertical;
    out.pos[2] += out.dir[0] * lateral;
    return out;
}

RoadPoint RoadNetwork::RoadCentre(int road, float t) const
{
    const Road& r = roads[size_t(road)];
    t = std::min(1.0f, std::max(0.0f, t));
    float u = 0;
    int k = 0;
    for (;; ++k) {
        const Segment& s = segments[size_t(r.first + k)];
        if (t <= s.fraction || k + 1 == r.count) {
            u = s.fraction > 0 ? std::min(1.0f, t / s.fraction) : 0.0f;
            break;
        }
        t -= s.fraction;
    }
    const Segment& s = segments[size_t(r.first + k)];
    RoadPoint out;
    out.segment = k;
    for (int c = 0; c < 3; ++c) out.pos[c] = s.pos[c];
    float want = u * s.length;
    for (int i = 0; i < s.count; ++i) {
        const Piece& q = pieces_[size_t(s.first + i)];
        const bool end = want <= q.length || i + 1 == s.count;
        const float w = end ? want : q.length;
        for (int c = 0; c < 3; ++c) out.pos[c] += q.dir[c] * w, out.dir[c] = q.dir[c];
        out.piece = q.length;
        if (end) break;
        want -= w;
    }
    return out;
}

float RoadNetwork::Project(int road, const float p[3], float& dist2, float point[3]) const
{
    const Road& r = roads[size_t(road)];
    dist2 = 3.4028235e38f;
    float best = 0.5f, start = 0;
    for (int k = 0; k < r.count; ++k) {
        const Segment& s = segments[size_t(r.first + k)];
        float a[3] = { s.pos[0], s.pos[1], s.pos[2] }, along = 0;
        for (int i = 0; i < s.count; ++i) {
            const Piece& q = pieces_[size_t(s.first + i)];
            const float d[3] = { p[0] - a[0], p[1] - a[1], p[2] - a[2] };
            float w = d[0] * q.dir[0] + d[1] * q.dir[1] + d[2] * q.dir[2];
            w = std::min(q.length, std::max(0.0f, w));
            const float c[3] = { a[0] + q.dir[0] * w, a[1] + q.dir[1] * w, a[2] + q.dir[2] * w };
            const float e2 = (p[0] - c[0]) * (p[0] - c[0]) + (p[1] - c[1]) * (p[1] - c[1]) + (p[2] - c[2]) * (p[2] - c[2]);
            if (e2 < dist2) {
                dist2 = e2;
                memcpy(point, c, sizeof(c));
                best = start + (s.length > 0 ? (along + w) / s.length : 0.0f) * s.fraction;
            }
            for (int j = 0; j < 3; ++j) a[j] += q.dir[j] * q.length;
            along += q.length;
        }
        start += s.fraction;
    }
    return best;
}

int RoadNetwork::NearestRoad(const float p[3], float& dist2, float& t) const
{
    int best = -1;
    dist2 = 3.4028235e38f;
    t = 0.5f;
    for (size_t r = 0; r < roads.size(); ++r) {
        float d2, point[3];
        const float u = Project(int(r), p, d2, point);
        if (d2 < dist2) dist2 = d2, t = u, best = int(r);
    }
    return best;
}

RoadPoint RoadNetwork::CurvePoint(int conn, float t) const
{
    const Conn& c = conns[size_t(conn)];
    t = std::min(1.0f, std::max(0.0f, t));
    const float s = 1.0f - t;
    RoadPoint out;
    out.segment = -1;
    float n = 0;
    for (int k = 0; k < 3; ++k) {
        const float a = c.p[0][k], b = c.p[1][k], e = c.p[2][k], f = c.p[3][k];
        out.pos[k] = s * s * s * a + 3 * s * s * t * b + 3 * s * t * t * e + t * t * t * f;
        out.dir[k] = s * s * (b - a) + 2 * s * t * (e - b) + t * t * (f - e);
        n += out.dir[k] * out.dir[k];
    }
    if (n > 1e-8f) {
        n = std::sqrt(n);
        for (float& x : out.dir) x /= n;
    } else {
        for (int k = 0; k < 3; ++k) out.dir[k] = k == 2 ? 1.0f : 0.0f;
    }
    return out;
}

int RoadNetwork::Bend(int road, float t0, float t1) const
{
    const Road& r = roads[size_t(road)];
    if (t0 > t1) std::swap(t0, t1);
    float at = 0;
    int bend = 0;
    const Piece* before = nullptr;
    for (int k = 0; k < r.count; ++k) {
        const Segment& s = segments[size_t(r.first + k)];
        const float end = at + s.fraction;
        if (end >= t0 && at <= t1) {
            if (s.kind == 2) return 2;
            const Piece& a = pieces_[size_t(s.first)];
            if (before && before->dir[0] * a.dir[0] + before->dir[1] * a.dir[1] + before->dir[2] * a.dir[2] < 0.85f) return 2;
            if (s.kind == 1) bend = 1;
            before = &pieces_[size_t(s.first + s.count - 1)];
        }
        at = end;
    }
    return bend;
}

void RoadNetwork::PieceAt(int road, float t, bool reversed, float& length, float& along, float& next) const
{
    const Road& r = roads[size_t(road)];
    t = std::min(1.0f, std::max(0.0f, t));
    int k = 0;
    while (k + 1 < r.count && t > segments[size_t(r.first + k)].fraction) t -= segments[size_t(r.first + k++)].fraction;
    const Segment& s = segments[size_t(r.first + k)];
    float want = s.fraction > 0 ? std::min(1.0f, t / s.fraction) * s.length : 0.0f;
    int i = 0;
    while (i + 1 < s.count && want > pieces_[size_t(s.first + i)].length) want -= pieces_[size_t(s.first + i++)].length;
    length = pieces_[size_t(s.first + i)].length;
    along = std::min(length, std::max(0.0f, reversed ? length - want : want));
    next = 0;
    if (!reversed) {
        if (i + 1 < s.count) next = pieces_[size_t(s.first + i + 1)].length;
        else if (k + 1 < r.count) next = pieces_[size_t(segments[size_t(r.first + k + 1)].first)].length;
    } else {
        if (i > 0) next = pieces_[size_t(s.first + i - 1)].length;
        else if (k > 0) {
            const Segment& b = segments[size_t(r.first + k - 1)];
            next = pieces_[size_t(b.first + b.count - 1)].length;
        }
    }
}

void RoadNetwork::TickLights(float seconds)
{
    for (Lights& g : lights) {
        int& s = g.state[size_t(g.current)];
        if (s == 0) {
            s = 1;
            g.timer = 0;
            continue;
        }
        g.timer += seconds;
        if (s == 1 && g.timer >= 16.0f) {
            s = 2;
            g.timer = 0;
        } else if (s == 2 && g.timer >= 4.0f) {
            s = 0;
            g.timer = 0;
            g.current = (g.current + 1) % int(g.state.size());
            g.state[size_t(g.current)] = 1;
        }
    }
}

RoadNetwork::NearLane RoadNetwork::Nearest(const float p[3]) const
{
    NearLane best;
    auto d2 = [&](const RoadPoint& q) {
        const float x = q.pos[0] - p[0], y = q.pos[1] - p[1], z = q.pos[2] - p[2];
        return x * x + y * y + z * z;
    };
    for (size_t e = 0; e < entries.size() && e < roads.size(); ++e) {
        const Road& r = roads[e];
        // near enough: a segment's start within its length (+ 10 m) of p
        bool near = false;
        for (int k = 0; k < r.count && !near; ++k) {
            const Segment& s = segments[size_t(r.first + k)];
            const float x = s.pos[0] - p[0], z = s.pos[2] - p[2], reach = s.length + 10.0f;
            near = x * x + z * z < reach * reach;
        }
        if (!near) continue;
        for (int side = 0; side < 2; ++side) {
            for (int ref : side == 0 ? entries[e].forward : entries[e].back) {
                const int n = std::max(4, int(r.length / 3.0f));
                auto far2 = [&](float t) { return d2(RefPoint(ref, t)); };
                int at = 0;
                float least = far2(0);
                for (int i = 1; i <= n; ++i) {
                    const float d = far2(float(i) / float(n));
                    if (d < least) least = d, at = i;
                }
                float lo = std::max(0.0f, float(at - 1) / float(n)), hi = std::min(1.0f, float(at + 1) / float(n));
                for (int k = 0; k < 14; ++k) {
                    const float a = lo + (hi - lo) / 3.0f, b = hi - (hi - lo) / 3.0f;
                    if (far2(a) <= far2(b)) hi = b;
                    else lo = a;
                }
                float t = 0.5f * (lo + hi);
                if (far2(0) <= far2(t)) t = 0;
                if (far2(1) <= far2(t)) t = 1;
                const float d = far2(t);
                if (d < best.distance * best.distance) {
                    best.ref = ref, best.road = int(e), best.t = t, best.reversed = side == 1;
                    best.distance = std::sqrt(d);
                    best.point = RefPoint(ref, t);
                }
            }
        }
    }
    return best;
}
