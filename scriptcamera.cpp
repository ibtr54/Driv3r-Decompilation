// The mission script's camera, bars and blur (scriptcamera.h,
// BOOT_TO_MENU.md section 151).
#include "scriptcamera.h"

#define NOMINMAX
#include <d3d9.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "camera.h"
#include "carsim.h"

namespace {

constexpr float kRadius = 0.2f;  // of every ray here
float Length3(const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

struct Vertex { float x, y, z, w; D3DCOLOR c; float u, v; };

// A quad in fractions of the picture, without a half pixel's offset: so the
// original's bars end at rows 81 and 399 of 480.
void Quad(IDirect3DDevice9* device, float x0, float y0, float x1, float y1, D3DCOLOR c)
{
    D3DVIEWPORT9 vp;
    device->GetViewport(&vp);
    const float X = float(vp.X), Y = float(vp.Y), W = float(vp.Width), H = float(vp.Height);
    const Vertex q[4] = { { X + x0 * W, Y + y0 * H, 0, 1, c, x0, y0 }, { X + x1 * W, Y + y0 * H, 0, 1, c, x1, y0 },
                          { X + x0 * W, Y + y1 * H, 0, 1, c, x0, y1 }, { X + x1 * W, Y + y1 * H, 0, 1, c, x1, y1 } };
    device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(Vertex));
}

void States(IDirect3DDevice9* device, IDirect3DTexture9* texture)
{
    static const DWORD kStates[][2] = {
        { D3DRS_ZENABLE, FALSE }, { D3DRS_ZWRITEENABLE, FALSE }, { D3DRS_STENCILENABLE, FALSE },
        { D3DRS_ALPHATESTENABLE, FALSE }, { D3DRS_ALPHABLENDENABLE, TRUE }, { D3DRS_SEPARATEALPHABLENDENABLE, FALSE },
        { D3DRS_BLENDOP, D3DBLENDOP_ADD }, { D3DRS_SRCBLEND, D3DBLEND_SRCALPHA },
        { D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA }, { D3DRS_CULLMODE, D3DCULL_NONE }, { D3DRS_FOGENABLE, FALSE },
        { D3DRS_LIGHTING, FALSE }, { D3DRS_COLORWRITEENABLE, 0xf }, { D3DRS_SRGBWRITEENABLE, FALSE },
    };
    device->SetVertexShader(nullptr);
    device->SetPixelShader(nullptr);
    for (const auto& s : kStates) device->SetRenderState(D3DRENDERSTATETYPE(s[0]), s[1]);
    device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    device->SetTexture(0, texture);
    device->SetTextureStageState(0, D3DTSS_COLOROP, texture ? D3DTOP_SELECTARG1 : D3DTOP_SELECTARG2);
    device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    // the back buffer's alpha holds the shadows' strength: not used
    device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    device->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    device->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    device->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
}

}  // namespace

// The game's generator (0x8df130); its state at that moment is not known
// here, so the side the camera takes is as random as there.
float ThrillCamera::Random()
{
    seed_ = seed_ * 0x19660d + 0x3c6ef35f;
    const unsigned bits = 0x3f800000 | (seed_ & 0x7fffff);  // 1..2
    float r;
    memcpy(&r, &bits, 4);
    return r - 1.0f;
}

float ThrillCamera::Visible(const float from[3], const float d[3], float length) const
{
    CollisionWorld::Hit hit;
    if (world_ && world_->Cast(ground_, from, d, length, hit, kRadius)) return hit.distance;
    return length;
}

// Is the way free, and how far: shortened to the water's surface and to 0.5
// before what stands in it, until nothing changes (four times at most).
bool ThrillCamera::Clear(const float from[3], const float d[3], float& length) const
{
    for (int n = 0; n < 4; ++n) {
        const float before = length;
        if (from[1] < water_) return false;
        if (d[1] < 0 && from[1] + d[1] * length < water_) length = (water_ - from[1]) / d[1];
        const float hit = Visible(from, d, length);
        if (hit < length) {
            if (hit < 0.5f) return false;
            if (hit < length - 0.05f) length = hit - 0.5f;
        }
        if (length == before) return true;
    }
    return false;
}

void ThrillCamera::Start(const float position[3], const float forward[3], const float velocity[3], float distance,
                         const CollisionWorld* world, const CityGround* ground, float water)
{
    world_ = world, ground_ = ground, water_ = water;
    if (!seed_) {
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        seed_ = unsigned(t.QuadPart) | 1;
    }
    // 0x52f3c0
    float p[3] = { position[0], position[1], position[2] };
    p[1] = std::max(p[1], water + 0.5f);
    float height, normal[3];
    if (ground && ground->Probe(p[0], p[1], p[2], height, normal)) p[1] = std::max(p[1], height + 0.5f);
    const float extra = Random() * 0.349066f;  // 0..20 degrees
    const float going = Length3(velocity);
    float dir[3];
    for (int k = 0; k < 3; ++k) dir[k] = going >= 2.4f ? velocity[k] / going : forward[k];
    // B: where the target will be in two seconds
    float b[3] = { p[0], p[1], p[2] };
    if (going > 0) {
        const float way = Visible(p, dir, 2.0f * going);
        for (int k = 0; k < 3; ++k) b[k] = p[k] + dir[k] * way;
        if (way > 0.5f)
            for (int k = 0; k < 3; ++k) b[k] -= dir[k] * 0.5f;
    }
    // The frame of dir and up (0, 1, 0): x to its side
    float side[3] = { dir[2], 0, -dir[0] };
    const float flat = Length3(side);
    if (flat > 1e-4f) for (float& v : side) v /= flat;
    else side[0] = 1;
    const float first = Random() < 0.5f ? 1.0f : -1.0f;
    float best = -0.1f;
    float eye[3] = { b[0], b[1] + 2.0f, b[2] };  // no way free at all: the program's own
    for (float a = 0.0872664f; a <= 1.658063f; a += 0.174533f) {
        for (int s = 0; s < 2; ++s) {
            const float angle = (s ? -first : first) * (a + extra);
            float d[3];
            for (int k = 0; k < 3; ++k) d[k] = std::sin(angle) * side[k] + std::cos(angle) * dir[k];
            float length = distance;
            if (!Clear(p, d, length)) continue;
            // E at its end, seen from B
            float u[3];
            for (int k = 0; k < 3; ++k) u[k] = p[k] + d[k] * length - b[k];
            const float l = Length3(u);
            if (l < 1e-4f) continue;
            for (float& v : u) v /= l;
            const float seen = Visible(b, u, l);
            const float score = length / distance + seen / l;
            if (score > best + 0.05f) {
                best = score;
                for (int k = 0; k < 3; ++k) eye[k] = b[k] + u[k] * seen;
            }
        }
    }
    for (int k = 0; k < 3; ++k) eye_[k] = eye[k];
    eye_[3] = 1;
    // Never nearer than 1 m to begin with: a matrix in any case
    const float at[4] = { position[0], position[1], position[2], 1 }, up[4] = { 0, 1, 0, 0 };
    CameraLookAt(eye_, at, up, now_);
    Look(position);
    memcpy(prev_, now_, sizeof(prev_));
    fovPrev_ = fov_;
    on = true;
}

void ThrillCamera::Look(const float target[3])
{
    const float at[4] = { target[0], target[1], target[2], 1 }, up[4] = { 0, 1, 0, 0 };
    const float to[3] = { at[0] - eye_[0], at[1] - eye_[1], at[2] - eye_[2] };
    const float d = Length3(to);
    if (d >= 1.0f) CameraLookAt(eye_, at, up, now_);
    // 0x5388d0
    const float v = std::min(800.0f, (zoom - 1.0f) * d * 8.5625f + 256.0f);
    fov_ = std::atan(120.0f / ((zoom * 0.72485f - 0.4496995f) * v));
}

void ThrillCamera::Tick(const float target[3])
{
    if (!on) return;
    memcpy(prev_, now_, sizeof(prev_));
    fovPrev_ = fov_;
    Look(target);
}

void ThrillCamera::Matrix(float f, float out[16]) const
{
    BlendBodyMatrix(prev_, now_, f, out);
}

void SceneBars::Tick()
{
    const float step = (1.0f / 120.0f) / 0.5f;
    alpha_ = on_ ? std::min(1.0f, alpha_ + step) : std::max(0.0f, alpha_ - step);
}

void SceneBars::Draw(IDirect3DDevice9* device, bool wide) const
{
    if (alpha_ <= 0) return;
    const float h = (wide ? 0.08334f : 0.125f) + 0.045f;  // 0x54dff0
    const D3DCOLOR c = D3DCOLOR(alpha_ * 255.0f) << 24;
    States(device, nullptr);
    Quad(device, 0, 0, 1, h, c);
    Quad(device, 0, 1 - h, 1, 1, c);
}

void MotionBlur::Draw(IDirect3DDevice9* device, float strength) const
{
    const int alpha = int(strength * 255.0f);
    if (!picture_ || alpha <= 0) return;
    States(device, picture_);
    Quad(device, 0, 0, 1, 1, D3DCOLOR(std::min(alpha, 255)) << 24 | 0xffffff);
    device->SetTexture(0, nullptr);
}

void MotionBlur::Take(IDirect3DDevice9* device)
{
    IDirect3DSurface9 *back = nullptr, *to = nullptr;
    D3DSURFACE_DESC d = {};
    bool ok = SUCCEEDED(device->GetRenderTarget(0, &back)) && SUCCEEDED(back->GetDesc(&d));
    if (ok && !picture_)
        ok = SUCCEEDED(device->CreateTexture(256, 256, 1, D3DUSAGE_RENDERTARGET, d.Format, D3DPOOL_DEFAULT, &picture_, nullptr));
    ok = ok && SUCCEEDED(picture_->GetSurfaceLevel(0, &to)) &&
         SUCCEEDED(device->StretchRect(back, nullptr, to, nullptr, D3DTEXF_NONE));
    if (to) to->Release();
    if (back) back->Release();
    if (!ok) Drop();
}

void MotionBlur::Drop()
{
    if (picture_) picture_->Release();
    picture_ = nullptr;
}
