#include "anim.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "mec.h"

namespace {

std::string Lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

template <class T> T Get(const std::vector<uint8_t>& d, size_t o)
{
    T v = {};
    if (o + sizeof(T) <= d.size()) memcpy(&v, &d[o], sizeof(T));
    return v;
}

std::string CString(const std::vector<uint8_t>& d, size_t o, size_t limit)
{
    std::string s;
    for (size_t k = 0; k < limit && o + k < d.size() && d[o + k]; ++k) s += static_cast<char>(d[o + k]);
    return s;
}

void MatMul(const float* a, const float* b, float* out)
{
    float r[16];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            r[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
    memcpy(out, r, sizeof(r));
}

void RigidInverse(const float* m, float* out)
{
    float r[16] = { m[0], m[4], m[8], 0, m[1], m[5], m[9], 0, m[2], m[6], m[10], 0, 0, 0, 0, 1 };
    for (int k = 0; k < 3; ++k) r[12 + k] = -(m[12] * r[k] + m[13] * r[4 + k] + m[14] * r[8 + k]);
    memcpy(out, r, sizeof(r));
}

// A rigid matrix's rotation as a quaternion.
void MatrixQuat(const float* m, float q[4])
{
    const float t = m[0] + m[5] + m[10];
    if (t > 0) {
        const float s = std::sqrt(t + 1.0f) * 2.0f;
        q[3] = 0.25f * s;
        q[0] = (m[6] - m[9]) / s;
        q[1] = (m[8] - m[2]) / s;
        q[2] = (m[1] - m[4]) / s;
    } else if (m[0] > m[5] && m[0] > m[10]) {
        const float s = std::sqrt(1.0f + m[0] - m[5] - m[10]) * 2.0f;
        q[3] = (m[6] - m[9]) / s;
        q[0] = 0.25f * s;
        q[1] = (m[4] + m[1]) / s;
        q[2] = (m[8] + m[2]) / s;
    } else if (m[5] > m[10]) {
        const float s = std::sqrt(1.0f + m[5] - m[0] - m[10]) * 2.0f;
        q[3] = (m[8] - m[2]) / s;
        q[0] = (m[4] + m[1]) / s;
        q[1] = 0.25f * s;
        q[2] = (m[9] + m[6]) / s;
    } else {
        const float s = std::sqrt(1.0f + m[10] - m[0] - m[5]) * 2.0f;
        q[3] = (m[1] - m[4]) / s;
        q[0] = (m[8] + m[2]) / s;
        q[1] = (m[9] + m[6]) / s;
        q[2] = 0.25f * s;
    }
}

// The keys either side of time (1/256 s) and the fraction between them.
void Keys(const std::vector<uint16_t>& times, float time, size_t& a, size_t& b, float& f)
{
    const size_t n = times.size();
    size_t i = size_t(std::upper_bound(times.begin(), times.end(), time,
                                       [](float t, uint16_t k) { return t < float(k); }) - times.begin());
    if (i == 0 || i >= n) {
        a = b = i == 0 ? 0 : n - 1;
        f = 0;
        return;
    }
    a = i - 1;
    b = i;
    f = (time - float(times[a])) / float(times[b] - times[a]);
}

void TrackRotation(const AnimTrack& t, float time, float q[4])
{
    size_t a, b;
    float f;
    Keys(t.rotTime, time, a, b, f);
    ClipQuatSlerp(&t.rot[a * 4], &t.rot[b * 4], f, q);
}

void TrackPosition(const AnimTrack& t, float time, float p[3])
{
    size_t a, b;
    float f;
    Keys(t.posTime, time, a, b, f);
    for (int k = 0; k < 3; ++k) p[k] = t.pos[a * 3 + k] + (t.pos[b * 3 + k] - t.pos[a * 3 + k]) * f;
}

}  // namespace

uint32_t Crc32(const char* s)
{
    uint32_t c = 0xffffffffu;
    for (; *s; ++s) {
        c ^= static_cast<uint8_t>(*s);
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
    }
    return ~c;
}

int Skeleton::Find(const char* bone) const
{
    for (size_t i = 0; i < bones.size(); ++i)
        if (bones[i].name == bone) return static_cast<int>(i);
    return -1;
}

bool CharacterFile::Load(const std::vector<uint8_t>& dam)
{
    skeletons.clear();
    characters.clear();
    size_t off, size;
    if (!FindChunk(dam, 0, "UPCB", off, size) || off + size > dam.size()) return false;
    const uint32_t count = Get<uint32_t>(dam, off);
    size_t p = off + 0x10;
    for (uint32_t i = 0; i < count && i < 8; ++i) {
        Skeleton s;
        s.name = CString(dam, p, 0x2c);
        const uint32_t bones = Get<uint32_t>(dam, p + 0x2c);
        p += 0x30;
        if (!bones || bones > kMaxBones || p + bones * 0xb4 > off + size) return false;
        const size_t parents = p + bones * 0xb0;
        for (uint32_t b = 0; b < bones; ++b) {
            Skeleton::Bone bone;
            bone.name = CString(dam, p + b * 0xb0, 0x30);
            memcpy(bone.local, &dam[p + b * 0xb0 + 0x30], sizeof(bone.local));
            const uint32_t parent = Get<uint32_t>(dam, parents + b * 4) & 0xffff;
            bone.parent = parent == 0xffff ? -1 : static_cast<int>(parent);
            if (bone.parent >= static_cast<int>(b)) return false;  // parents come first
            s.bones.push_back(bone);
        }
        s.bind.resize(bones * 16);
        s.bindInverse.resize(bones * 16);
        for (uint32_t b = 0; b < bones; ++b) {
            const Skeleton::Bone& bone = s.bones[b];
            if (bone.parent < 0) memcpy(&s.bind[b * 16], bone.local, sizeof(bone.local));
            else MatMul(bone.local, &s.bind[size_t(bone.parent) * 16], &s.bind[b * 16]);
            RigidInverse(&s.bind[b * 16], &s.bindInverse[b * 16]);
        }
        skeletons.push_back(std::move(s));
        // after the parents two words {0, 1.0}, then the next skeleton
        p = parents + bones * 4 + 8;
    }
    if (!FindChunk(dam, 0, "UPXD", off, size)) return false;
    const uint32_t n = Get<uint32_t>(dam, off);
    for (uint32_t i = 0; i < n && 0x10 + (i + 1) * 0xc0 <= size; ++i) {
        const size_t r = off + 0x10 + i * 0xc0;
        CharacterData c;
        c.nameCrc = Get<uint32_t>(dam, r);
        c.model = static_cast<int>(Get<uint32_t>(dam, r + 4));
        c.skeleton = static_cast<int>(Get<uint32_t>(dam, r + 8));
        c.shadowModel = static_cast<int>(Get<uint32_t>(dam, r + 0x10));
        for (int h = 0; h < 2; ++h) {
            const size_t q = r + 0x20 + size_t(h) * 0x50;
            c.hands[h].bone = static_cast<int>(Get<uint32_t>(dam, q + 4));
            memcpy(c.hands[h].matrix, &dam[q + 0x10], sizeof(c.hands[h].matrix));
        }
        characters.push_back(c);
    }
    return !skeletons.empty() && !characters.empty();
}

const CharacterData* CharacterFile::Find(const char* name) const
{
    const uint32_t crc = Crc32(name);
    for (const CharacterData& c : characters)
        if (c.nameCrc == crc) return &c;
    return nullptr;
}

int AnimClip::Track(const char* bone) const
{
    for (size_t i = 0; i < tracks.size(); ++i)
        if (tracks[i].bone == bone) return static_cast<int>(i);
    return -1;
}

bool AnimBank::Load(const std::vector<uint8_t>& d)
{
    clips_.clear();
    byName_.clear();
    if (d.size() < 16 || memcmp(d.data(), "HPC1", 4) != 0) return false;
    const uint32_t count = Get<uint32_t>(d, 4);
    const size_t strings = Get<uint32_t>(d, 12);
    // the three components stored for each largest one (w, x, y, z)
    static const int kOrder[4][3] = { { 0, 1, 2 }, { 1, 2, 3 }, { 0, 2, 3 }, { 0, 1, 3 } };
    static const int kLargest[4] = { 3, 0, 1, 2 };
    size_t p = 16;
    for (uint32_t i = 0; i < count; ++i) {
        if (p + 0x28 > d.size()) return false;
        AnimClip c;
        c.start = Get<float>(d, p);
        c.duration = Get<float>(d, p + 4);
        c.fps = Get<float>(d, p + 8);
        c.flags = Get<uint32_t>(d, p + 12);
        const uint32_t tracks = Get<uint32_t>(d, p + 16);
        c.name = CString(d, strings + Get<uint32_t>(d, p + 0x24), 128);
        p += 0x28;
        for (uint32_t t = 0; t < tracks; ++t) {
            const size_t a = Get<uint16_t>(d, p), b = Get<uint16_t>(d, p + 2);
            AnimTrack tr;
            tr.bone = CString(d, strings + Get<uint32_t>(d, p + 4), 64);
            p += 8;
            if (p + (a + b) * 8 > d.size()) return false;
            for (size_t k = 0; k < a; ++k) {
                tr.rotTime.push_back(Get<uint16_t>(d, p + k * 2));
                int16_t v[3];
                memcpy(v, &d[p + a * 2 + k * 6], sizeof(v));
                const int which = (v[0] & 1) ? ((v[1] & 1) ? 0 : 2) : ((v[1] & 1) ? 3 : 1);
                float q[4];
                q[kLargest[which]] = 1.0f;
                for (int j = 0; j < 3; ++j) q[kOrder[which][j]] = float(v[j] & ~1) / 32767.0f;
                const float s = 1.0f / std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
                for (float x : q) tr.rot.push_back(x * s);
            }
            p += a * 8;
            for (size_t k = 0; k < b; ++k) {
                tr.posTime.push_back(Get<uint16_t>(d, p + k * 2));
                int16_t v[3];
                memcpy(v, &d[p + b * 2 + k * 6], sizeof(v));
                for (int16_t x : v) tr.pos.push_back(float(x) / 128.0f);
            }
            p += b * 8;
            c.tracks.push_back(std::move(tr));
        }
        byName_[Lower(c.name)] = clips_.size();
        clips_.push_back(std::move(c));
    }
    return true;
}

const AnimClip* AnimBank::Find(const std::string& name) const
{
    auto it = byName_.find(Lower(name));
    return it == byName_.end() ? nullptr : &clips_[it->second];
}

bool AnimLookup::Load(const std::vector<uint8_t>& text)
{
    entries_.clear();
    static const struct { const char* name; uint32_t flag; } kFlags[] = {
        { "repeat", kAnimRepeat }, { "reverse", kAnimReverse }, { "pingpong", kAnimPingPong },
        { "overlay", kAnimOverlay }, { "additive", kAnimAdditive }, { "aiming", kAnimAiming },
        { "inputdriven", kAnimInputDriven }, { "deleteoldlayer", kAnimDeleteOldLayer },
        { "codecontrolled", kAnimCodeControlled }, { "continouslyblended", kAnimContinuouslyBlended },
        { "idle", kAnimIdle }, { "playuntilend", kAnimPlayUntilEnd },
        { "neverdynamicblend", kAnimNeverDynamicBlend }, { "addnewlayer", kAnimAddNewLayer },
        { "noblending", kAnimNoBlending },
    };
    std::string skeleton, condition, drive, carry;
    size_t p = 0;
    while (p < text.size()) {
        size_t e = p;
        while (e < text.size() && text[e] != '\n') ++e;
        std::string line(text.begin() + std::ptrdiff_t(p), text.begin() + std::ptrdiff_t(e));
        p = e + 1;
        const size_t comment = line.find("//");
        if (comment != std::string::npos) line.resize(comment);
        // words are separated by blanks and , : | +
        std::vector<std::string> w;
        std::string cur;
        for (char c : line + " ") {
            if (isspace(static_cast<unsigned char>(c)) || c == ',' || c == ':' || c == '|' || c == '+') {
                if (!cur.empty()) w.push_back(Lower(cur));
                cur.clear();
            } else
                cur += c;
        }
        if (w.empty()) continue;
        auto after = [](const std::string& s) {
            const size_t u = s.find('_');
            return u == std::string::npos ? s : s.substr(u + 1);
        };
        if (w[0] == "skeleton" && w.size() > 1) skeleton = w[1], condition = drive = carry = "default";
        else if (w[0] == "condition" && w.size() > 1) condition = after(w[1]), drive = carry = "default";
        else if (w[0] == "drive" && w.size() > 1) drive = after(w[1]), carry = "default";
        else if (w[0] == "carry" && w.size() > 1) carry = after(w[1]);
        else if (w[0].compare(0, 5, "eact_") == 0 && w.size() > 1) {
            Entry en;
            en.clip = w[1];
            for (size_t k = 2; k < w.size(); ++k) {
                std::string f = w[k];
                if (f.compare(0, 9, "eanimflag") != 0) continue;
                f = f.substr(9);
                if (!f.empty() && f[0] == '_') f = f.substr(1);
                for (const auto& kf : kFlags)
                    if (f == kf.name) en.flags |= kf.flag;
            }
            // an action given twice (the drive poses and their steering
            // overlay) keeps the second under "<action>#2"
            std::string key = skeleton + "|" + condition + "|" + drive + "|" + carry + "|" + w[0].substr(5);
            if (entries_.count(key)) key += "#2";
            entries_[key] = en;
        }
    }
    return !entries_.empty();
}

const AnimLookup::Entry* AnimLookup::Find(const std::string& skeleton, const std::string& condition,
                                          const std::string& drive, const std::string& carry,
                                          const std::string& action) const
{
    const std::string tries[4][2] = { { condition, carry }, { condition, "default" }, { "default", carry },
                                      { "default", "default" } };
    for (const auto& t : tries) {
        auto it = entries_.find(Lower(skeleton + "|" + t[0] + "|" + drive + "|" + t[1] + "|" + action));
        if (it != entries_.end()) return it->second.clip == "block" ? nullptr : &it->second;
    }
    return nullptr;
}

bool ClipBinding::Bind(const AnimClip* c, const Skeleton& s)
{
    clip = c;
    root = -1;
    for (int& t : track) t = -1;
    if (!c) return false;
    for (size_t i = 0; i < s.bones.size() && i < size_t(kMaxBones); ++i) track[i] = c->Track(s.bones[i].name.c_str());
    root = c->Track("WorldTransformMatrix");
    return true;
}

void RestPose(const Skeleton& s, Pose& pose)
{
    memset(&pose, 0, sizeof(pose));
    for (size_t i = 0; i < s.bones.size(); ++i) {
        MatrixQuat(s.bones[i].local, pose.rot[i]);
        for (int k = 0; k < 3; ++k) pose.pos[i][k] = s.bones[i].local[12 + k];
    }
    // the clips keep the pelvis' height in the root track
    pose.rootRot[3] = 1;
    pose.rootPos[1] = pose.pos[0][1];
    pose.pos[0][1] = 0;
}

void SamplePose(const ClipBinding& b, float t, Pose& pose)
{
    if (!b.clip) return;
    const float time = t * 256.0f;
    for (int i = 0; i < kMaxBones; ++i) {
        if (b.track[i] < 0) continue;
        const AnimTrack& tr = b.clip->tracks[size_t(b.track[i])];
        if (!tr.rotTime.empty()) TrackRotation(tr, time, pose.rot[i]);
        // 0x58d1f0: only the pelvis' place is the clip's; every other bone
        // keeps its own skeleton's (the women move by the men's clips)
        if (i == 0 && !tr.posTime.empty()) TrackPosition(tr, time, pose.pos[i]);
    }
    if (b.root >= 0) {
        const AnimTrack& tr = b.clip->tracks[size_t(b.root)];
        if (!tr.rotTime.empty()) TrackRotation(tr, time, pose.rootRot);
        if (!tr.posTime.empty()) TrackPosition(tr, time, pose.rootPos);
    }
}

void BlendPose(const Skeleton& s, Pose& pose, const Pose& other, float w, const ClipBinding* mask, bool root)
{
    if (w <= 0) return;
    if (w > 1) w = 1;
    for (size_t i = 0; i < s.bones.size(); ++i) {
        if (mask && mask->track[i] < 0) continue;
        float q[4];
        ClipQuatSlerp(pose.rot[i], other.rot[i], w, q);
        memcpy(pose.rot[i], q, sizeof(q));
        for (int k = 0; k < 3; ++k) pose.pos[i][k] += (other.pos[i][k] - pose.pos[i][k]) * w;
    }
    if (root && (!mask || mask->root >= 0)) {
        float q[4];
        ClipQuatSlerp(pose.rootRot, other.rootRot, w, q);
        memcpy(pose.rootRot, q, sizeof(q));
        for (int k = 0; k < 3; ++k) pose.rootPos[k] += (other.rootPos[k] - pose.rootPos[k]) * w;
    }
}

void AddPose(const ClipBinding& b, float t, float w, Pose& pose)
{
    if (!b.clip || w <= 0) return;
    for (int i = 0; i < kMaxBones; ++i) {
        if (b.track[i] < 0) continue;
        const AnimTrack& tr = b.clip->tracks[size_t(b.track[i])];
        if (tr.rotTime.empty()) continue;
        float now[4], d[4], part[4], q[4];
        TrackRotation(tr, t * 256.0f, now);
        const float* first = &tr.rot[0];
        const float back[4] = { -first[0], -first[1], -first[2], first[3] };
        ClipQuatMul(now, back, d);  // the turn after the first key's, in the bone's axes
        const float none[4] = { 0, 0, 0, 1 };
        ClipQuatSlerp(none, d, w, part);
        ClipQuatMul(part, pose.rot[i], q);
        memcpy(pose.rot[i], q, sizeof(q));
    }
}

void PoseMatrices(const Skeleton& s, const Pose& pose, float* out)
{
    const float none[4] = { 0, 0, 0, 1 }, up[3] = { 0, pose.rootPos[1], 0 };
    float root[16];
    ClipQuatMatrix(none, up, root);
    for (size_t i = 0; i < s.bones.size(); ++i) {
        float m[16];
        ClipQuatMatrix(pose.rot[i], pose.pos[i], m);
        MatMul(m, s.bones[i].parent < 0 ? root : out + size_t(s.bones[i].parent) * 16, out + i * 16);
    }
}

// Row vectors: the turn a, then the turn b.
void ClipQuatMul(const float a[4], const float b[4], float out[4])
{
    float r[4];
    r[0] = b[3] * a[0] + b[0] * a[3] + b[1] * a[2] - b[2] * a[1];
    r[1] = b[3] * a[1] - b[0] * a[2] + b[1] * a[3] + b[2] * a[0];
    r[2] = b[3] * a[2] + b[0] * a[1] - b[1] * a[0] + b[2] * a[3];
    r[3] = b[3] * a[3] - b[0] * a[0] - b[1] * a[1] - b[2] * a[2];
    memcpy(out, r, sizeof(r));
}

void ClipQuatSlerp(const float a[4], const float b[4], float t, float out[4])
{
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    const float sign = d < 0 ? -1.0f : 1.0f;
    d *= sign;
    float wa = 1.0f - t, wb = t;
    if (d < 0.9995f) {
        const float angle = std::acos(d), s = std::sin(angle);
        wa = std::sin(wa * angle) / s;
        wb = std::sin(wb * angle) / s;
    }
    float r[4], n = 0;
    for (int k = 0; k < 4; ++k) {
        r[k] = a[k] * wa + b[k] * wb * sign;
        n += r[k] * r[k];
    }
    n = n > 0 ? 1.0f / std::sqrt(n) : 0;
    for (int k = 0; k < 4; ++k) out[k] = r[k] * n;
}

void ClipQuatMatrix(const float q[4], const float p[3], float m[16])
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    m[0] = 1 - 2 * (y * y + z * z);
    m[1] = 2 * (x * y + z * w);
    m[2] = 2 * (x * z - y * w);
    m[3] = 0;
    m[4] = 2 * (x * y - z * w);
    m[5] = 1 - 2 * (x * x + z * z);
    m[6] = 2 * (y * z + x * w);
    m[7] = 0;
    m[8] = 2 * (x * z + y * w);
    m[9] = 2 * (y * z - x * w);
    m[10] = 1 - 2 * (x * x + y * y);
    m[11] = 0;
    m[12] = p[0];
    m[13] = p[1];
    m[14] = p[2];
    m[15] = 1;
}
