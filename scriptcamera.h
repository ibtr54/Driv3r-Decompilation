// The mission script's camera and the black bars of its scenes
// (BOOT_TO_MENU.md section 151).
//
// A camera node (type 0xe, vtable 0x783fa0) with pCameraType 13 makes the
// "thrill camera" (object id 0x155, set up by 0x538160) for its target:
// 0x486470 -> 0x539650 (a character on foot) or 0x539510 (a vehicle). The eye
// is looked for once (0x52f3c0) and stands still; the matrix looks at the
// target again every tick (0x5382a0). It is a cut: pBlendTime is not ported.
#pragma once

#include "city.h"
#include "collision.h"

struct IDirect3DDevice9;
struct IDirect3DTexture9;

class ThrillCamera
{
public:
    bool on = false;
    float zoom = 1, blur = 0, speed = 1;  // +0xa8, +0xa0, +0xa4

    // position, forward (its matrix's row 2) and velocity of the target;
    // distance: 8 on foot, else 6 times the chase camera's (0x78ef04).
    void Start(const float position[3], const float forward[3], const float velocity[3], float distance,
               const CollisionWorld* world, const CityGround* ground, float water);
    void Stop() { on = false; }
    void Tick(const float target[3]);              // 0x5382a0
    void Matrix(float f, float out[16]) const;     // 0x5383c0; rows as ChaseCamera's
    float Fov(float f) const { return fovPrev_ + (fov_ - fovPrev_) * f; }
    const float* Eye() const { return eye_; }

private:
    bool Clear(const float from[3], const float d[3], float& length) const;         // 0x52f1f0
    float Visible(const float from[3], const float d[3], float length) const;       // 0x52b070
    float Random();                                                                 // 0..1
    void Look(const float target[3]);

    const CollisionWorld* world_ = nullptr;
    const CityGround* ground_ = nullptr;
    float water_ = -1000;
    float eye_[4] = {};
    float prev_[16] = {}, now_[16] = {};  // +0x50, +0x10
    float fovPrev_ = 1.04f, fov_ = 1.04f; // +0x98, +0x9c
    unsigned seed_ = 0;                   // 0x8df130
};

// The bars (vtable 0x789e74, made on "igcs_enter" by 0x54e2a0): black, over
// the scene and under the texts, faded in and out in half a second.
class SceneBars
{
public:
    void Set(bool on) { on_ = on; }
    void Reset() { on_ = false, alpha_ = 0; }
    void Tick();                                          // 0x54e080
    void Draw(IDirect3DDevice9* device, bool wide) const; // 0x54e0f0
    float Alpha() const { return alpha_; }

private:
    bool on_ = false;
    float alpha_ = 0;
};

// The motion blur 0x5d2690: the last frame's picture (256 x 256, taken by
// 0x5e0770) over the new one.
class MotionBlur
{
public:
    ~MotionBlur() { Drop(); }
    void Draw(IDirect3DDevice9* device, float strength) const;
    void Take(IDirect3DDevice9* device);
    void Drop();  // also before a device reset

private:
    IDirect3DTexture9* picture_ = nullptr;
};
