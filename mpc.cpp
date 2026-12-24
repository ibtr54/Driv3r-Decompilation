// Missions\MissionNN.mpc: see mpc.h.
#include "mpc.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace {

uint32_t U32(const std::vector<uint8_t>& d, size_t o) { uint32_t v; memcpy(&v, &d[o], 4); return v; }

struct Chunk { char tag[5]; size_t off, size; };

// The entries of a CHNK {"CHNK", size, count, version, {tag, offset,
// flags, size}[count]}: offsets from the CHNK.
bool Entries(const std::vector<uint8_t>& d, size_t base, size_t limit, std::vector<Chunk>& out)
{
    out.clear();
    if (base + 16 > limit || memcmp(&d[base], "CHNK", 4) != 0) return false;
    const uint32_t n = U32(d, base + 8);
    if (base + 16 + size_t(n) * 16 > limit) return false;
    for (uint32_t i = 0; i < n; ++i) {
        const size_t e = base + 16 + size_t(i) * 16;
        Chunk c;
        memcpy(c.tag, &d[e], 4);
        c.tag[4] = 0;
        c.off = base + U32(d, e + 4);
        c.size = U32(d, e + 12);
        if (c.off + c.size > limit) return false;
        out.push_back(c);
    }
    return true;
}

const Chunk* Get(const std::vector<Chunk>& cs, const char* tag)
{
    for (const Chunk& c : cs)
        if (memcmp(c.tag, tag, 4) == 0) return &c;
    return nullptr;
}

}  // namespace

int MissionScript::Property::Int() const
{
    int v = 0;
    if (data.size() >= 4) memcpy(&v, data.data(), 4);
    return v;
}

float MissionScript::Property::Float() const
{
    float v = 0;
    if (data.size() >= 4) memcpy(&v, data.data(), 4);
    return v;
}

const MissionScript::Property* MissionScript::Find(const std::vector<Property>& props, const char* name)
{
    for (const Property& p : props)
        if (_stricmp(p.name.c_str(), name) == 0) return &p;  // 0x59e7f0 -> 0x5f1e3e
    return nullptr;
}

size_t MissionScript::Wires() const
{
    size_t n = 0;
    for (const Node& node : nodes) n += node.wires.size();
    return n;
}

bool MissionScript::Load(const std::vector<uint8_t>& d)
{
    *this = MissionScript();
    std::vector<Chunk> top, inner, em, leld, sub;
    // The file: CHNK { CHNK { EM__ }, EMMS } (0x4630e0 wants EMMS).
    if (!Entries(d, 0, d.size(), top) || !Get(top, "EMMS")) return error_ = "no CHNK with EMMS", false;
    const Chunk* emChunk = nullptr;
    for (const Chunk& c : top)
        if (Entries(d, c.off, c.off + c.size, inner) && (emChunk = Get(inner, "EM__"))) break;
    if (!emChunk || !Entries(d, emChunk->off, emChunk->off + emChunk->size, em)) return error_ = "no EM__", false;
    const Chunk* ld = Get(em, "LELD");
    if (!ld || !Entries(d, ld->off, ld->off + ld->size, leld)) return error_ = "no LELD", false;

    auto name = [this](int i) { return i >= 0 && size_t(i) < strings.size() ? strings[i] : std::string(); };
    auto i16 = [&d](size_t o) { int16_t v; memcpy(&v, &d[o], 2); return int(v); };

    // LESC (0x59ecd0)
    if (const Chunk* c = Get(leld, "LESC")) {
        const uint32_t n = c->size >= 4 ? U32(d, c->off) : 0;
        if (4 + size_t(n) * 4 > c->size) return error_ = "LESC too short", false;
        for (uint32_t i = 0; i < n; ++i) {
            const size_t o = c->off + U32(d, c->off + 4 + i * 4);
            size_t e = o;
            while (e < c->off + c->size && d[e]) ++e;
            if (o > e) return error_ = "LESC string outside", false;
            strings.emplace_back(reinterpret_cast<const char*>(&d[o]), e - o);
        }
    }
    // LESB (0x59f370)
    if (const Chunk* c = Get(leld, "LESB")) {
        const uint32_t n = c->size >= 4 ? U32(d, c->off) : 0;
        for (uint32_t i = 0; i < n && 8 + i * 4 <= c->size; ++i) soundBanks.push_back(U32(d, c->off + 4 + i * 4));
    }
    // LEPR (0x59e760 / 0x59e7b0)
    auto props = [&](const Chunk& c, size_t owners, std::vector<std::vector<Property>>& out) {
        const size_t end = c.off + c.size;
        if (c.size < 4 || U32(d, c.off) != owners) return false;
        size_t o = c.off + 4;
        out.resize(owners);
        for (size_t k = 0; k < owners; ++k) {
            if (o + 4 > end) return false;
            const uint32_t n = U32(d, o);
            o += 4;
            for (uint32_t j = 0; j < n; ++j) {
                if (o + 8 > end) return false;
                const uint32_t size = U32(d, o + 4);
                if (o + 8 + size > end) return false;
                Property p;
                p.type = d[o];
                p.name = name(i16(o + 2));
                p.data.assign(d.begin() + o + 8, d.begin() + o + 8 + size);
                out[k].push_back(std::move(p));
                o = (o + 8 + size + 3) & ~size_t(3);
            }
        }
        return true;
    };
    // LEAC { LEAD, LEPR } (0x45b9d0; 0x59c340)
    if (const Chunk* c = Get(leld, "LEAC")) {
        if (!Entries(d, c->off, c->off + c->size, sub)) return error_ = "LEAC is not a CHNK", false;
        const Chunk* a = Get(sub, "LEAD");
        const Chunk* p = Get(sub, "LEPR");
        if (!a || a->size < 4) return error_ = "no LEAD", false;
        const uint32_t n = U32(d, a->off);
        if (4 + size_t(n) * 16 > a->size) return error_ = "LEAD too short", false;
        std::vector<std::vector<Property>> pr;
        if (!p || !props(*p, n, pr)) return error_ = "bad actor LEPR", false;
        for (uint32_t i = 0; i < n; ++i) {
            const size_t r = a->off + 4 + size_t(i) * 16;
            actors.push_back({ d[r], name(i16(r + 2)), std::move(pr[i]), U32(d, r + 4), -1 });
        }
    }
    // LENC { LEND, LEPR } (0x45b830; 0x59ca70)
    if (const Chunk* c = Get(leld, "LENC")) {
        if (!Entries(d, c->off, c->off + c->size, sub)) return error_ = "LENC is not a CHNK", false;
        const Chunk* a = Get(sub, "LEND");
        const Chunk* p = Get(sub, "LEPR");
        if (!a || a->size < 4) return error_ = "no LEND", false;
        const uint32_t n = U32(d, a->off);
        if (4 + size_t(n) * 12 > a->size) return error_ = "LEND too short", false;
        std::vector<std::vector<Property>> pr;
        if (!p || !props(*p, n, pr)) return error_ = "bad node LEPR", false;
        for (uint32_t i = 0; i < n; ++i) {
            const size_t r = a->off + 4 + size_t(i) * 12;
            nodes.push_back({ d[r], name(i16(r + 2)), std::move(pr[i]), {} });
        }
    }
    // LEWC (0x59f1c0): one collection per node, chosen by the node's
    // pWireCollection (type 0x13).
    if (const Chunk* c = Get(leld, "LEWC")) {
        const size_t end = c->off + c->size;
        const uint32_t n = c->size >= 4 ? U32(d, c->off) : 0;
        std::vector<std::vector<Wire>> coll(n);
        size_t o = c->off + 4;
        for (uint32_t i = 0; i < n; ++i) {
            if (o + 4 > end) return error_ = "LEWC too short", false;
            const uint32_t k = U32(d, o);
            o += 4;
            if (o + size_t(k) * 4 > end) return error_ = "LEWC too short", false;
            for (uint32_t j = 0; j < k; ++j, o += 4) {
                Wire w;
                w.kind = d[o];
                w.targetType = d[o + 1];
                memcpy(&w.target, &d[o + 2], 2);
                coll[i].push_back(w);
            }
        }
        for (Node& node : nodes)
            if (const Property* w = Find(node.props, "pWireCollection"))
                if (w->type == 0x13 && w->Int() >= 0 && uint32_t(w->Int()) < n) node.wires = coll[w->Int()];
    }
    // EMOB (0x45bfe0): the actors' objects, in slot order.
    if (const Chunk* c = Get(em, "EMOB")) {
        const size_t end = c->off + c->size;
        const uint32_t n = c->size >= 4 ? U32(d, c->off) : 0;
        size_t o = c->off + 4;
        auto fail = [&](const char* what, uint32_t k) {
            char b[96];
            snprintf(b, sizeof(b), "%s at slot %u of %u", what, k, n);
            objectsError = b;
        };
        for (uint32_t k = 0; k < n; ++k) {
            o = (o + 3) & ~size_t(3);
            if (o + 4 > end) { fail("past the end", k); break; }
            Object ob;
            ob.id = U32(d, o);
            o += 4;
            size_t size = 0;
            if (ob.id == 1 || ob.id == 2 || ob.id == 4 || ob.id == 5) {  // class 0xde first (0x46b730)
                if (o + 4 > end) { fail("past the end", k); break; }
                const uint32_t h = U32(d, o);
                o += 4;
                const size_t align = h >> 24;
                if (align) o = (o + align - 1) & ~(align - 1);
                size = (h & 0xffff) + (ob.id == 1 ? 16 : ob.id == 2 ? 20 : 0);
            } else {
                static const int kSize[13] = { -1, -1, -1, 16, -1, -1, 24, 52, 24, 32, 20, 12, 24 };
                if (ob.id > 12 || kSize[ob.id] < 0) { fail("unknown object id", k); break; }
                size = size_t(kSize[ob.id]);
            }
            if (o + size > end) { fail("past the end", k); break; }
            ob.data.assign(d.begin() + o, d.begin() + o + size);
            o += size;
            objects.push_back(std::move(ob));
        }
        for (Actor& a : actors)
            if (a.slot < objects.size()) a.object = int(a.slot);
    }
    // LECO (0x59f250 zeroes the second half of each)
    if (const Chunk* c = Get(leld, "LECO")) {
        const uint32_t n = c->size >= 4 ? U32(d, c->off) : 0;
        for (uint32_t i = 0; i < n && 8 + i * 4 <= c->size; ++i) {
            uint16_t v;
            memcpy(&v, &d[c->off + 4 + i * 4], 2);
            counters.push_back(v);
        }
    }
    return true;
}

// ------------------------------------------------------------ the engine ----

void ScriptEngine::Event(const char* fmt, ...)
{
    if (!log || events_ >= 200) return;
    ++events_;
    char buf[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf(buf, sizeof(buf), fmt, a);
    va_end(a);
    log("Script: %s", buf);
}

void ScriptEngine::Start(const MissionScript* script)
{
    script_ = script;
    nodes_.assign(script->nodes.size(), State());
    run_.clear();
    queue_.clear();
    loggedType_.assign(256, false);
    result_ = 0, events_ = 0, resultNew_ = false, ended_ = false, delay_ = 0, message_ = -1, ticks_ = 0;
    messages = ScriptMessages();
    for (size_t i = 0; i < nodes_.size(); ++i) {
        const auto& n = script->nodes[i];
        State& s = nodes_[i];
        if (n.type == 0x13) {  // Init 0x4877f0
            const auto* k = MissionScript::Find(n.props, "pWatchover");
            const auto* a = MissionScript::Find(n.props, "pCharacter");
            const auto* o = MissionScript::Find(n.props, "pObject");
            const auto* v = MissionScript::Find(n.props, "pValue");
            const auto* f = MissionScript::Find(n.props, "pFlags");
            s.kind = k ? k->Int() : 0;
            s.actor = a && a->type == 7 ? a->Int() : -1;
            s.object = o && o->type == 7 ? o->Int() : -1;
            s.value = v ? v->Float() : 1.0f;
            s.flags = f ? f->Int() : 0;
            s.first = (~s.flags >> 1) & 1;
        } else if (n.type == 3) {
            const auto* iv = MissionScript::Find(n.props, "pInterval");
            const auto* f = MissionScript::Find(n.props, "pFlags");
            s.interval = iv ? iv->Float() : -1;  // none: the node stays unset (+0xc 0)
            s.flags = f ? f->Int() : 0;
            s.first = (~s.flags >> 1) & 1;
        } else if (n.type == 0x65) {  // 0x484860: pActor needed
            const auto* a = MissionScript::Find(n.props, "pActor");
            const auto* v = MissionScript::Find(n.props, "pActivity");
            const auto* f = MissionScript::Find(n.props, "pFlags");
            if (a) {
                s.actor = a->Int();
                s.activate = (v ? v->Int() : 1) == 1;
                s.uses = (f && (f->Int() & 2)) ? 1 : 2;
            }
        } else if (n.type == 0x68) {  // 0x488670
            const auto* d = MissionScript::Find(n.props, "pDensity");
            const auto* p = MissionScript::Find(n.props, "pParkedCarDensity");
            const auto* in = MissionScript::Find(n.props, "pPingInRadius");
            const auto* out = MissionScript::Find(n.props, "pPingOutRadius");
            const auto* f = MissionScript::Find(n.props, "pFlags");
            const int fl = f ? f->Int() : 2;
            if (d) s.density = d->Int();
            if (p) s.parked = p->Int();
            if (in) s.in = in->Float();
            if (out) s.out = out->Float();
            s.again = ((fl >> 1) & 1) != 0, s.clear = ((fl >> 16) & 1) != 0;
        } else if (n.type == 0xc) {  // 0x4850f0: both pArea and pActor, or unset
            const auto* a = MissionScript::Find(n.props, "pArea");
            const auto* c = MissionScript::Find(n.props, "pActor");
            const auto* f = MissionScript::Find(n.props, "pFlags");
            if (a && c) {
                const int fl = f ? f->Int() : 0;
                s.area = a->Int(), s.actor = c->Int(), s.where = 0;
                s.fireIn = (fl >> 2) & 1, s.fireOut = (fl >> 3) & 1, s.offAfter = fl & 1;
                s.first = (~fl >> 1) & 1;
            }
        } else if (n.type == 0xb) {
            const auto* d = MissionScript::Find(n.props, "pFrameDelay");
            const auto* f = MissionScript::Find(n.props, "pFlags");
            s.delay = d ? d->Int() : 0;
            s.mode = (f ? f->Int() : 2) == 2 ? 2 : 0;
        } else if (n.type == 0x18) {
            const auto* m = MissionScript::Find(n.props, "pMessage");
            const auto* p = MissionScript::Find(n.props, "pPriority");
            const auto* t = MissionScript::Find(n.props, "pTimer");
            const auto* f = MissionScript::Find(n.props, "pFlags");
            s.message = m ? m->Int() : -1;  // no message: the node stays unset (+0xc 0)
            s.priority = p ? p->Int() : 0;
            s.timer = t ? float(t->Int()) : 0;
            s.flags = f ? f->Int() : 0;
            s.headline = ((s.flags >> 16) & 1) != 0;
            s.first = (~s.flags >> 1) & 1;
        }
    }
    if (!nodes_.empty()) {
        Event("start: node 0 (type %x) on", script->nodes[0].type);
        On(0);
    }
}

void ScriptEngine::Flush()  // 0x59bee0
{
    for (const auto& q : queue_) {
        if (q.first == 0) {
            run_.push_back({ 0, 1, q.second });
        } else {
            for (size_t k = 0; k < run_.size(); ++k)
                if (run_[k].node == q.second) {
                    run_[k] = run_.back();  // 0x59e460
                    run_.pop_back();
                    break;
                }
        }
    }
    queue_.clear();
}

void ScriptEngine::On(int i)
{
    if (i < 0 || size_t(i) >= nodes_.size()) return;
    const auto& n = script_->nodes[i];
    State& s = nodes_[i];
    switch (n.type) {
    case 1:  // 0x59e6c0
        Fire(i, true);  // 0x59efa0 only
        return;
    case 8:  // 0x48a540: 0x59f0b0 only
        Event("node %d (relay) on", i);
        for (const auto& w : n.wires)
            if (w.kind == 11) On(w.target);
            else if (w.kind == 12) Off(w.target);
        return;
    case 6: {  // 0x48a360
        const auto* m = MissionScript::Find(n.props, "pMessage");
        if (!m) return;  // Init 0x48a300: no message, flags -1
        const auto* f = MissionScript::Find(n.props, "pFlags");
        const auto* d = MissionScript::Find(n.props, "pFailDelay");
        // flags bit 1: vtbl+0x20 with pFailDelay; else vtbl+0x24 (0x45c750: 1.5 s)
        const float delay = f && (f->Int() & 1) ? (d ? d->Float() : 0.0f) : 1.5f;
        Event("node %d (failure) on: message %d, %.2f s", i, m->Int(), delay);
        result_ = 1, delay_ = delay, resultNew_ = true, message_ = m->Int();
        if (onResult) onResult(1, m->Int(), delay);
        return;
    }
    case 0x13:  // 0x4878c0
        if (s.actor < 0) return;
        {
            const bool fire = !s.active && s.first != 2;
            if (s.first == 1) s.first = 2;
            if (!fire) return;
            s.active = true;
            queue_.push_back({ 0, i });
            Event("node %d (watch %d on actor %d) on", i, s.kind, s.actor);
            s.evaluating = true;
            Run(i);
            s.evaluating = false;
        }
        return;
    case 3:  // 0x48d100
    case 0x18: {  // 0x489d10
        if (n.type == 0x18 ? s.message < 0 : s.interval < 0) return;
        const bool fire = !s.active && s.first != 2;
        if (s.first == 1) s.first = 2;
        if (!fire) return;
        if (n.type == 0x18) {  // never on the active list
            Event("node %d (message) on: message %d, %.0f s%s", i, s.message, s.timer, s.headline ? ", headline" : "");
            if (s.headline) messages.Headline(s.message, s.timer);  // [0x8ac2c8] vtbl+0x1c
            else messages.Add(s.message, s.timer, s.priority);    // vtbl+0x14
            return;
        }
        s.since = ticks_ / 120.0f;  // the clock [0x8ac434] +4 x 1/120
        if (!s.active) {
            s.active = true;
            queue_.push_back({ 0, i });
        }
        Event("node %d (timer %.2f s) on", i, s.interval);
        return;
    }
    case 0xb:  // 0x488d30
        Delay(i, true);
        return;
    case 0x65: {  // 0x4848f0: never on the active list (Off 0x59c300 finds it off)
        if (s.uses == 0 || s.uses == 3) return;
        const bool done = activity && activity(s.actor, s.activate);
        Event("node %d (activity) on: actor %d (type %x) %s%s", i, s.actor,
              s.actor >= 0 && size_t(s.actor) < script_->actors.size() ? script_->actors[s.actor].type : 0,
              s.activate ? "on" : "off", done ? "" : ", not ported (nothing)");
        if (s.uses == 2) s.uses = 3;
        return;
    }
    case 0x68: {  // 0x488730: no wires, never on the active list
        if (!s.again && s.used) return;
        s.used = true;
        // -3 the usual number; else unsigned, at most 12
        auto count = [](int v, int usual) { return v == -3 ? usual : int(std::min(uint32_t(v), 12u)); };
        TrafficSetting t{ s.clear, count(s.density, 7), count(s.parked, 1), 0, 0 };
        if (s.in > 10.0f && s.out > 10.0f) t.in = s.in, t.out = s.out;
        const bool done = traffic && traffic(t);
        Event("node %d (traffic) on: %d moving, %d parked, radii %.0f / %.0f%s%s", i, t.moving, t.parked, t.in, t.out,
              t.clear ? ", those there go" : "", done ? "" : ", no traffic here");
        return;
    }
    case 0xe: {  // 0x486130
        auto num = [&n](const char* name, float usual) {
            const auto* p = MissionScript::Find(n.props, name);
            return p ? p->Float() : usual;
        };
        const auto* t = MissionScript::Find(n.props, "pTarget");
        const auto* k = MissionScript::Find(n.props, "pCameraType");
        const auto* f = MissionScript::Find(n.props, "pFlags");
        if (s.active || (s.used && !(f && (f->Int() & 2)))) return;
        s.active = true;
        s.passed = 0;
        s.duration = int(std::lround(num("pDuration", 0) * 120.0f));
        queue_.push_back({ 0, i });
        const CameraShot c{ t ? t->Int() : -1, k ? k->Int() : 1, num("pThrillCamZoom", 1), num("pThrillCamBlur", 0),
                            num("pThrillCamSpeed", 1) };
        const bool done = camera && camera(c);
        Event("node %d (camera) on: actor %d, type %d, %.2f s%s", i, c.actor, c.type, s.duration / 120.0f,
              done ? "" : ", not ported (nothing)");
        return;
    }
    case 0x64: {  // 0x48a710
        if (s.active) return;
        s.active = true;
        queue_.push_back({ 0, i });
        const auto* e = MissionScript::Find(n.props, "pDisableCivs");
        const bool empty = e && e->Int();
        Event("node %d (scene) on%s", i, empty ? ", the streets cleared" : "");
        if (scene) scene(true, empty);
        return;
    }
    case 0x87: {  // 0x48baf0: no wires, never on the active list
        const auto* e = MissionScript::Find(n.props, "pElements");
        const int elements = e ? e->Int() : 0;
        Event("node %d (HUD) on: elements %x", i, elements);
        if (hud) hud(elements);
        return;
    }
    case 0x76: {  // 0x48adc0: pFlags is not read, no wires, never on the active list
        const auto* t = MissionScript::Find(n.props, "pMusicType");  // Init 0x48ada0
        const int asked = t ? t->Int() : 0, type = asked >= 1 && asked <= 3 ? asked : 0;
        Event("node %d (music) on: %s", i,
              type == 1 ? "the usual" : type == 2 ? "the chase's" : type == 3 ? "a cutscene's" : "none");
        if (music) music(type);
        return;
    }
    case 0x81: {  // 0x485480: wires by 0x59efa0 / 0x59f030 only; never active
        auto num = [&n](const char* name) {
            const auto* p = MissionScript::Find(n.props, name);
            return p ? p->Int() : 0;
        };
        const int item = num("pItem"), weapon = num("pWeapon"), action = num("pAction");
        auto ask = [&](int kind, int number) {
            if (action & 2) {
                const int is = found ? found(kind, number, false) : -1;
                Event("node %d (found?) on: %s %d: %s", i, kind == 2 ? "gun" : kind ? "vehicle" : "character", number,
                      is < 0 ? "not known" : is ? "yes" : "no");
                if (is >= 0) FireStart(i, is != 0);
            } else if ((action & 1) && kind != 2) {
                const bool done = found && found(kind, number, true) >= 0;
                Event("node %d (found) on: %s %d%s", i, kind ? "vehicle" : "character", number, done ? "" : ", not kept");
            }
        };
        if (item >= 100 && item <= 109) ask(0, item - 100);
        if (item >= 1 && item <= 15) ask(1, item - 1);
        if (weapon >= 1 && weapon <= 9) ask(2, weapon - 1);
        return;
    }
    case 0xc: {  // 0x4851d0
        if (s.where == 3) return;
        const bool fire = !s.active && s.first != 2;
        if (s.first == 1) s.first = 2;
        if (!fire) return;
        const int in = AreaTest(i);
        if (in < 0) return;
        s.where = in ? 1 : 2;
        Event("node %d (area %d) on: %s", i, s.area, in ? "inside" : "outside");
        if (in ? s.fireIn : s.fireOut) {
            Fire(i, in != 0);  // 0x59efa0 + 0x59f0b0 / 0x59f030 + 0x59f120
            if (s.offAfter) return;
        }
        if (!s.active) {  // 0x59c2c0
            s.active = true;
            queue_.push_back({ 0, i });
        }
        return;
    }
    default:
        if (!loggedType_[n.type]) {
            loggedType_[n.type] = true;
            Event("node %d: type %x on, not ported (does nothing)", i, n.type);
        }
        return;
    }
}

void ScriptEngine::Off(int i)
{
    if (i < 0 || size_t(i) >= nodes_.size()) return;
    const auto& n = script_->nodes[i];
    State& s = nodes_[i];
    if (n.type == 8) {  // 0x48a550: 0x59f120 only
        for (const auto& w : n.wires)
            if (w.kind == 11) Off(w.target);
            else if (w.kind == 12) On(w.target);
        return;
    }
    if (n.type == 0x18) {  // 0x489d80: [0x8ac2c8] vtbl+0x18
        if (s.message >= 0) messages.Remove(s.message);
        return;
    }
    if (n.type == 0xb) {  // 0x488db0
        Delay(i, false);
        return;
    }
    if (n.type == 0xc) {  // 0x485260
        if (s.where == 3) return;
        s.where = 0;
    }
    if (n.type == 0xe) s.used = true;  // 0x486330: the camera stays
    if (n.type == 0x64 && s.active && scene) scene(false, false);  // 0x48a970
    Deactivate(i);  // 0x487940 / 0x59c300 / 0x48bdc0
}

// Off the active list ([0x8ac2e8] vtbl+8 (1, node)).
void ScriptEngine::Deactivate(int i)
{
    State& s = nodes_[i];
    if (!s.active) return;
    s.active = false;
    queue_.push_back({ 1, i });
    Event("node %d off", i);
}

// 0x487a60(node, mode). The object asked for must be the one he sits in
// (brain +0x18, while the state's vtbl+0xc says he is in it: not while
// getting in, nor once the way out has begun); none asked for: any. Then
// interface 1: +8 (0x476f10) drives, +0xc (0x476f90) a passenger, +0x10
// (0x476fb0) on foot.
bool ScriptEngine::WatchSeat(int kind, int object, int seat, int vehicle)
{
    const bool drives = seat == 4, rides = seat == 5;
    const bool match = object < 0 || ((drives || rides) && vehicle == object);
    switch (kind) {
    case 4: return match && drives;                // mode 2
    case 6: return match && rides;                 // mode 3
    case 7: return match && (drives || rides);     // mode 0
    case 8: return !match || seat == 1;            // mode 1: not in it
    }
    return false;
}

int ScriptEngine::Run(int i)
{
    State& s = nodes_[i];
    if (script_->nodes[i].type == 0x13) {  // 0x487980: switch on pWatchover - 1
        const int r = watch ? watch(s.actor, s.kind, s.value, s.object) : -1;
        if (r >= 0) Outcome(i, r != 0);
        return 10;
    }
    if (script_->nodes[i].type == 3) {  // 0x48d180
        const float now = ticks_ / 120.0f;
        if (now > s.since + s.interval) {
            Event("node %d (timer) fires", i);
            if (s.flags & 1) Deactivate(i);  // once
            else s.since = now;
            FireStart(i, true);  // 0x59efa0 only
        }
        return 1;
    }
    if (script_->nodes[i].type == 0xe) {  // 0x486370
        if (++s.passed >= s.duration) {
            Off(i);
            FireStart(i, true);  // 0x59efa0 only
        }
        return 1;
    }
    if (script_->nodes[i].type == 0xc) {  // 0x4852a0
        if (s.where == 3) return 1;
        if (s.wait) {
            --s.wait;
            return 1;
        }
        if (s.where == 0) return 1;
        const int in = AreaTest(i);
        if (in < 0 || (in != 0) != (s.where == 2)) return 1;
        Event("node %d (area %d): %s", i, s.area, in ? "entered" : "left");
        Fire(i, in != 0);
        s.where = in ? 1 : 2;
        if (s.offAfter) Off(i);
        return 1;
    }
    if (script_->nodes[i].type == 0xb) {  // 0x488e30
        bool done = true;
        for (int k = 0; k < 5; ++k) {
            if (--s.slot[k] == 0) {
                Event("node %d (delay) fires %s", i, s.sense[k] ? "true" : "false");
                FireStart(i, s.sense[k]);  // 0x59efa0 / 0x59f030
            }
            if (s.slot[k] > 0) done = false;
        }
        if (done) Deactivate(i);
        return 1;
    }
    return 1;  // 0x464cc0
}

void ScriptEngine::Outcome(int i, bool value)  // 0x487df0 / 0x487e50
{
    State& s = nodes_[i];
    const bool once = (s.flags & 1) != 0;
    if (s.evaluating) {
        s.state = value;
        if (!(s.flags & (value ? 4 : 8))) return;
    } else {
        if (s.state == value) return;
        s.state = value;
    }
    Event("node %d (watch %d) %s", i, s.kind, value ? "true" : "false");
    Fire(i, value);
    if (once) Off(i);
}

void ScriptEngine::Fire(int i, bool value)
{
    // a copy: a target may end the mission and the wires stay as they are
    const std::vector<MissionScript::Wire> wires = script_->nodes[i].wires;
    const bool start = script_->nodes[i].type == 1;
    for (const auto& w : wires) {  // 0x59efa0 / 0x59f030
        if (value ? (w.kind == 1 || w.kind == 5) : (w.kind == 3 || w.kind == 5)) On(w.target);
        else if (value ? (w.kind == 2 || w.kind == 6) : (w.kind == 4 || w.kind == 6)) Off(w.target);
    }
    if (start) return;
    for (const auto& w : wires) {  // 0x59f0b0 / 0x59f120
        if (w.kind == 11) value ? On(w.target) : Off(w.target);
        else if (w.kind == 12) value ? Off(w.target) : On(w.target);
    }
}

// 0x485320: is the node's actor inside its area? Outside, the distance
// (whole metres, at most 120) is the ticks before the next test. -1: the
// program cannot tell (no place for the actor, or no area object).
int ScriptEngine::AreaTest(int i)
{
    State& s = nodes_[i];
    float p[3], d = 0;
    if (!position || !position(s.actor, p) || !AreaDistance(s.area, p, d)) {
        if (!loggedType_[0xc]) {
            loggedType_[0xc] = true;
            Event("node %d (area %d, actor %d): cannot test here", i, s.area, s.actor);
        }
        return -1;
    }
    if (d <= 0) {
        s.wait = 0;
        return 1;
    }
    s.wait = d >= 120 ? 120 : int(d);  // 0x6d0c10 truncates
    return 0;
}

bool ScriptEngine::AreaDistance(int areaActor, const float p[3], float& d) const
{
    if (!script_ || areaActor < 0 || size_t(areaActor) >= script_->actors.size()) return false;
    const MissionScript::Actor& a = script_->actors[areaActor];
    if (a.object < 0) return false;
    const MissionScript::Object& ob = script_->objects[a.object];
    auto f = [&ob](size_t o) {
        float v = 0;
        if (o + 4 <= ob.data.size()) memcpy(&v, &ob.data[o], 4);
        return v;
    };
    auto u = [&ob](size_t o) {
        uint32_t v = 0;
        if (o + 4 <= ob.data.size()) memcpy(&v, &ob.data[o], 4);
        return v;
    };
    if (ob.id == 3) {  // 0x4744a0 / 0x474650 / 0x4745c0
        if (u(0)) {
            d = 0;
            return true;
        }
        const MissionScript::Property* pr = MissionScript::Find(a.props, "pRadius");
        float r = pr && pr->Float() != 0 ? pr->Float() : f(12);
        if (!(r >= 0.3f)) r = 2;
        const float dx = f(4) - p[0], dz = f(8) - p[2];
        d = std::sqrt(dx * dx + dz * dz + 1) - r;
        return true;
    }
    if (ob.id != 4) return false;
    const uint32_t kind = u(0x30);
    const float c[3] = { f(0x20), f(0x24), f(0x28) };
    if (kind == 0) {  // a cylinder
        const float dx = c[0] - p[0], dz = c[2] - p[2];
        d = std::sqrt(dx * dx + dz * dz + 1) - f(0x10);
        if (d <= 0 && (p[1] - c[1] < 0 || c[1] + f(0x14) < p[1])) d = 1;
        return true;
    }
    if (kind != 1) {
        d = 0;
        return true;
    }
    // a box: the point less the centre, turned into the box's frame (the
    // inverse of the yaw matrix {cos, 0, -sin; 0, 1, 0; sin, 0, cos})
    const float yaw = f(0x1c), cs = std::cos(yaw), sn = std::sin(yaw);
    const float w[3] = { p[0] - c[0], p[1] - (c[1] + f(0x14) * 0.5f), p[2] - c[2] };
    const float l[3] = { std::fabs(w[0] * cs - w[2] * sn), std::fabs(w[1]), std::fabs(w[0] * sn + w[2] * cs) };
    const float h[3] = { f(0x10) * 0.5f, f(0x14), f(0x18) * 0.5f };
    if (l[0] <= h[0] && l[1] <= h[1] && l[2] <= h[2]) {
        d = 0;
        return true;
    }
    float e2 = 0;
    for (int k = 0; k < 3; ++k)
        if (l[k] > h[k]) e2 += (l[k] - h[k]) * (l[k] - h[k]);
    d = std::sqrt(e2);
    return true;
}

// 0x488d30 / 0x488db0: a frame delay turned on (true) or off (false).
void ScriptEngine::Delay(int i, bool value)
{
    State& s = nodes_[i];
    if (s.mode == 1) return;
    if (s.mode == 0) s.mode = 1;
    if (s.delay == 0) {
        FireStart(i, value);
        return;
    }
    for (int k = 0; k < 5; ++k)
        if (s.slot[k] < 0) {
            s.slot[k] = s.delay, s.sense[k] = value;
            break;
        }
    if (!s.active) {
        s.active = true;
        queue_.push_back({ 0, i });
    }
    Event("node %d (delay %d ticks) %s", i, s.delay, value ? "on" : "off");
}

// 0x59efa0 / 0x59f030 only (not the kinds 11 / 12).
void ScriptEngine::FireStart(int i, bool value)
{
    const std::vector<MissionScript::Wire> wires = script_->nodes[i].wires;
    for (const auto& w : wires) {
        if (value ? (w.kind == 1 || w.kind == 5) : (w.kind == 3 || w.kind == 5)) On(w.target);
        else if (value ? (w.kind == 2 || w.kind == 6) : (w.kind == 4 || w.kind == 6)) Off(w.target);
    }
}

void ScriptMessages::Add(int message, float timer, int priority)  // 0x4713b0
{
    if (queue.size() == 5) queue.erase(queue.begin());
    queue.insert(queue.begin(), { message, timer, priority });
}

void ScriptMessages::Remove(int message)  // 0x4714b0
{
    for (size_t k = queue.size(); k-- > 0;)
        if (queue[k].message == message) queue.erase(queue.begin() + k);
}

void ScriptMessages::Update()  // 0x471340
{
    headlineTime -= 1.0f / 120.0f;
    if (!queue.empty()) {
        queue.back().timer -= 1.0f / 120.0f;
        if (queue.back().timer <= 0) queue.pop_back();
    }
}

bool ScriptEngine::Tick()  // 0x45c550
{
    if (!script_) return false;
    ++ticks_;
    Flush();
    messages.Update();  // [0x8ac2c8] vtbl+8
    for (Entry& e : run_) {
        if (++e.counter != e.period) continue;
        if (nodes_[e.node].active) e.period = Run(e.node);
        e.counter = 0;
    }
    Flush();
    bool end = false;
    if (resultNew_) {
        resultNew_ = false;
        Flush();  // 0x45c7f0: the active list emptied
        run_.clear();
        if (delay_ <= 0 && !ended_) end = true;
    }
    if (delay_ > 0) {
        delay_ -= 1.0f / 120.0f;  // 0.00833333
        if (delay_ <= 0 && !ended_) end = true;
    }
    if (end) {
        ended_ = true;
        Event("MissionEnd (result %d)", result_);
    }
    return end;
}
