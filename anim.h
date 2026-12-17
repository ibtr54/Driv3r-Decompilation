// Characters and their animation (BOOT_TO_MENU.md section 106): the
// skeletons and characters of a mission's model file (Missions\missionNN.dam,
// chunks UPCB and UPXD), the city's clip bank (Anims\animation_<city>.ab3,
// 'HPC1') and the action table (Anims\AnimationLookup.txt).
//
// The formats were worked out from the data and checked against it; where the
// game's code confirms a point its address is given. Matrices are row-major
// for row vectors (v' = v M), as everywhere in the program.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

constexpr int kMaxBones = 22;  // g_mWorldMatrixArray[22] of the skinning effects

// UPCB: +0 u32 skeletons; each: 0x2c bytes of name, u32 bones, the bones
// (0xb0 bytes: 0x30 name, the matrix in the parent bone, its inverse), then
// one u32 parent per bone (low 16 bits; 0xffff: none).
struct Skeleton
{
    std::string name;
    struct Bone
    {
        std::string name;
        int parent = -1;
        float local[16] = {};
    };
    std::vector<Bone> bones;
    std::vector<float> bind, bindInverse;  // 16 floats per bone, in the model's space
    int Find(const char* bone) const;
};

// UPXD: +0 u32 characters, +4.. (not decoded), from +0x10 0xc0 bytes each:
// crc32 of the name, model index in the file's package, skeleton, hand count
// (2), the shadow model, ..., then per hand 0x50 bytes {crc32, bone index,
// -, -, the gun's matrix in the model's rest pose}. Every mission file's
// first character is crc32("tanner").
struct CharacterData
{
    uint32_t nameCrc = 0;
    int model = -1, shadowModel = -1;
    int skeleton = 0;  // +8: CharacterFile::skeletons (0 male, 1 female)
    struct Hand
    {
        int bone = -1;
        float matrix[16] = {};
    };
    Hand hands[2];  // 0 left, 1 right
};

struct CharacterFile
{
    std::vector<Skeleton> skeletons;
    std::vector<CharacterData> characters;
    bool Load(const std::vector<uint8_t>& dam);
    const CharacterData* Find(const char* name) const;
};

uint32_t Crc32(const char* s);

// One key of a track: a rotation (x, y, z, w).
struct AnimTrack
{
    std::string bone;
    std::vector<uint16_t> rotTime, posTime;  // 1/256 s
    std::vector<float> rot;                  // 4 per key
    std::vector<float> pos;                  // 3 per key, metres
};

struct AnimClip
{
    std::string name;
    float start = 0, duration = 0, fps = 30;
    uint32_t flags = 0;
    std::vector<AnimTrack> tracks;
    int Track(const char* bone) const;
};

// The HPC1 bank. Key data of a track with a rotation and b position keys:
// a u16 times, a x 3 int16, b u16 times, b x 3 int16. A rotation is three of
// the quaternion's components divided by the largest one (x / 32767); the
// low bits of the first two words say which was the largest: 1 1 w, 0 0 x,
// 1 0 y, 0 1 z, the others following in the order x y z w. A position is in
// 1/128 m.
class AnimBank
{
public:
    bool Load(const std::vector<uint8_t>& file);
    const AnimClip* Find(const std::string& name) const;  // case-insensitive
    size_t Count() const { return clips_.size(); }
    const AnimClip& At(size_t i) const { return clips_[i]; }

private:
    std::vector<AnimClip> clips_;
    std::map<std::string, size_t> byName_;
};

// AnimationLookup.txt: SKELETON > CONDITION > DRIVE > CARRY > action lines.
enum AnimFlag : uint32_t
{
    kAnimRepeat = 1 << 0,
    kAnimReverse = 1 << 1,
    kAnimPingPong = 1 << 2,
    kAnimOverlay = 1 << 3,
    kAnimAdditive = 1 << 4,
    kAnimAiming = 1 << 5,
    kAnimInputDriven = 1 << 6,
    kAnimDeleteOldLayer = 1 << 7,
    kAnimCodeControlled = 1 << 8,
    kAnimContinuouslyBlended = 1 << 9,
    kAnimIdle = 1 << 10,
    kAnimPlayUntilEnd = 1 << 11,
    kAnimNeverDynamicBlend = 1 << 12,
    kAnimAddNewLayer = 1 << 13,
    kAnimNoBlending = 1 << 14,
};

class AnimLookup
{
public:
    struct Entry
    {
        std::string clip;
        uint32_t flags = 0;
    };
    bool Load(const std::vector<uint8_t>& text);
    // Names without their prefix ("Crouch", "Default", "TwoHander",
    // "Reload"), any case. Not found: the default carry, then the default
    // condition. nullptr: no such action (or its clip is BLOCK).
    const Entry* Find(const std::string& skeleton, const std::string& condition, const std::string& drive,
                      const std::string& carry, const std::string& action) const;
    size_t Count() const { return entries_.size(); }
    const std::map<std::string, Entry>& All() const { return entries_; }

private:
    std::map<std::string, Entry> entries_;  // "skeleton|condition|drive|carry|action", lower case
};

// A skeleton's pose: per bone its rotation and place in the parent; root is
// the clip's WorldTransformMatrix track (the pelvis' height, the way moved).
struct Pose
{
    float rot[kMaxBones][4];
    float pos[kMaxBones][3];
    float rootRot[4];
    float rootPos[3];
};

// A clip bound to a skeleton: the track of each bone (-1: none).
struct ClipBinding
{
    const AnimClip* clip = nullptr;
    int track[kMaxBones];
    int root = -1;
    bool Bind(const AnimClip* c, const Skeleton& s);
};

void RestPose(const Skeleton& s, Pose& pose);
// The clip's pose at t seconds (clamped to the clip): the bones' rotations,
// the pelvis' place and the root. Bones it has no track for are left as they
// are.
void SamplePose(const ClipBinding& b, float t, Pose& pose);
// pose = pose blended towards other by w (bones with other's track only when
// mask is given; root: blend the root too).
void BlendPose(const Skeleton& s, Pose& pose, const Pose& other, float w, const ClipBinding* mask = nullptr,
               bool root = true);
// Adds the turn between the clip's first key and its pose at t to the pose
// (the additive look / aim clips, flag 8).
void AddPose(const ClipBinding& b, float t, float w, Pose& pose);
// The bones' matrices: model space = the pose under the root's height (the
// root's x / z and heading are the character's own movement), 16 floats each.
void PoseMatrices(const Skeleton& s, const Pose& pose, float* out);

void ClipQuatMul(const float a[4], const float b[4], float out[4]);  // a, then b
void ClipQuatSlerp(const float a[4], const float b[4], float t, float out[4]);
void ClipQuatMatrix(const float q[4], const float p[3], float m[16]);
