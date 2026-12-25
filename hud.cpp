#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "hud.h"
#include "level.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
// A colour stop of 0x53ab30's tables: {r, g, b, a, at, pulse}.
struct Stop { float c[4], at; int pulse; };
// 0x7a1eb8: the car's damage (type 0).
const Stop kDamage[4] = { { { 0.4941f, 0.6706f, 0.2667f, 1 }, 0, 0 }, { { 0.6784f, 0.2941f, 0.2627f, 1 }, 0.85f, 0 },
                          { { 1, 0, 0, 1 }, 0.85f, 0 }, { { 0, 0, 0, 1 }, 1, 1 } };
// 0x7a1f18: the health (type 1), read at 1 - health.
const Stop kHealth[4] = { { { 0.4941f, 0.6706f, 0.2667f, 1 }, 0, 0 }, { { 0.6784f, 0.2941f, 0.2627f, 1 }, 0.85f, 0 },
                          { { 1, 0, 0, 1 }, 0.85f, 0 }, { { 0, 0, 0, 1 }, 1, 1 } };
// 0x7a1e58: the felony (type 2).
const Stop kFelony[4] = { { { 0.6784f, 0.2941f, 0.2627f, 1 }, 0, 0 }, { { 0.6784f, 0.2941f, 0.2627f, 1 }, 0.2f, 0 },
                          { { 1, 0, 0, 1 }, 0.2f, 0 }, { { 0, 0, 1, 1 }, 1, 1 } };

// 0x53ab30 / 0x53ac20: the span holding v, blended by where v sits in it,
// or by the folded pulse when the upper stop's flag is 1; each channel
// clamped to 0..1.
void Colour(const Stop* s, float v, float pulse, float out[4])
{
    if (pulse > 1) pulse = 2 - pulse;
    v = std::min(v, 1.0f);
    int k = 0;
    while (s[k + 1].at < v) ++k;
    float t = (v - s[k].at) / (s[k + 1].at - s[k].at);
    if (s[k + 1].pulse == 1) t = pulse;
    for (int c = 0; c < 4; ++c) out[c] = std::max(0.0f, std::min(1.0f, (s[k + 1].c[c] - s[k].c[c]) * t + s[k].c[c]));
}

// 0x53a650: the type of gun an icon stands for; -1: not an icon.
int IconGun(int type)
{
    switch (type) {
    case 3: return 0;
    case 4: return 1;
    case 5: return 5;
    case 6: return 3;
    case 7: return 8;
    case 8: return 7;
    case 9: return 6;
    case 10: return 4;
    case 23: return 2;
    }
    return -1;
}

struct V { float x, y, z, rhw; D3DCOLOR c; float u, v; };

D3DCOLOR Pack(const float c[4])
{
    auto b = [](float f) { return DWORD(f * 255.0f + 0.5f); };
    return D3DCOLOR_ARGB(b(c[3]), b(c[0]), b(c[1]), b(c[2]));
}
}  // namespace

bool Hud::Load(IDirect3DDevice9* device, const std::string& gameDir)
{
    Release();
    report.clear();
    std::vector<uint8_t> d = ReadFile(gameDir + "\\OVERLAYS\\TAKE_A_RIDE.BIN");
    auto u32 = [&](size_t o) { uint32_t v; memcpy(&v, &d[o], 4); return v; };
    auto f32 = [&](size_t o) { float v; memcpy(&v, &d[o], 4); return v; };
    if (d.size() < 0x10 || u32(0) != 0xf1a690b9 || u32(4) >= 0x40) {
        report = "OVERLAYS\\TAKE_A_RIDE.BIN not read";
        return false;
    }
    const uint32_t count = u32(4), header = u32(8);
    for (uint32_t k = 0; k < count && header + 0x30 * (k + 1) <= d.size(); ++k) {
        const size_t r = header + 0x30 * k;
        Element e;
        e.kind = d[r] & 7;
        e.shown = (d[r] >> 7) != 0;
        e.group = (d[r] >> 3) & 15;
        e.sprite = d[r + 3] >> 3;
        e.align = d[r + 1];
        int16_t type, text;
        memcpy(&type, &d[r + 4], 2);
        memcpy(&text, &d[r + 6], 2);
        e.type = type, e.text = text;
        // 0x53a120: the damage bar's tick (type 25) is put out at the start;
        // only a script node shows it (0x48baf0, its flag 0x80: not ported).
        if (type == 25) e.shown = false;
        e.x = f32(r + 8), e.y = f32(r + 12), e.w = f32(r + 16), e.h = f32(r + 20), e.scale = f32(r + 0x18);
        for (int c = 0; c < 4; ++c) e.uv[c] = f32(r + 0x20 + 4 * c);
        elements_.push_back(e);
    }
    OverlayGfx gfx;
    if (!gfx.Load(gameDir + "\\OVERLAYS\\OVERLAYS.GFX")) {
        report = "OVERLAYS\\OVERLAYS.GFX not read";
        return false;
    }
    for (const Texture& t : gfx.Materials()) {
        IDirect3DTexture9* tex = nullptr;
        if (!t.px.empty() &&
            SUCCEEDED(device->CreateTexture(t.w, t.h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr))) {
            D3DLOCKED_RECT lr;
            if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0))) {
                for (int y = 0; y < t.h; ++y)
                    memcpy(static_cast<uint8_t*>(lr.pBits) + size_t(y) * lr.Pitch, &t.px[size_t(y) * t.w], size_t(t.w) * 4);
                tex->UnlockRect(0);
            }
        }
        textures_.push_back(tex);
    }
    char line[160];
    snprintf(line, sizeof(line), "%zu elements, %zu sprites", elements_.size(), textures_.size());
    report = line;
    return true;
}

void Hud::Release()
{
    for (IDirect3DTexture9*& t : textures_)
        if (t) t->Release();
    textures_.clear();
    elements_.clear();
}

bool Hud::Rounds(Text& out) const
{
    if (shown_.gun < 0) return false;
    for (const Element& e : elements_)
        if (e.kind == 2 && e.type == (shown_.endless ? 26 : 14)) {
            out = { e.text, shown_.loaded, shown_.spare, e.align, e.x, e.y, e.w / 640.0f, e.scale };
            return true;
        }
    return false;
}

// The states of 0x57e2b0's quads, for both drawing functions.
void Hud::States(IDirect3DDevice9* device)
{
    device->SetVertexShader(nullptr);
    device->SetPixelShader(nullptr);
    device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_FOGENABLE, FALSE);
    device->SetRenderState(D3DRS_LIGHTING, FALSE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
    device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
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
}

// 0x53c820 and 0x53cf70. The size is the element's; the smoothing is a fifth
// of the way a frame of 1/60 s, here for any frame time.
void Hud::DrawSight(IDirect3DDevice9* device, const Sight& s, float dt)
{
    if (!s.on) {
        sightOn_ = false;
        return;
    }
    const float k = sightOn_ ? 1.0f - std::pow(0.8f, dt * 60.0f) : 1.0f;
    sightOn_ = true;
    sight_[0] += (s.x - sight_[0]) * k;
    sight_[1] += (s.y - sight_[1]) * k;
    for (const Element& e : elements_) {
        if (e.kind != 1 || e.type != 17) continue;
        if (e.sprite >= int(textures_.size()) || !textures_[e.sprite]) return;
        D3DVIEWPORT9 vp;
        device->GetViewport(&vp);
        const float W = float(vp.Width), H = float(vp.Height), w = e.w / 640.0f, h = e.h / 480.0f;
        const float x = sight_[0] * 0.5f + 0.5f - w * 0.5f, y = 0.5f - sight_[1] * 0.5f - h * 0.5f;
        const float x0 = (x - 0.00025f) * W, y0 = (y - 0.0005f) * H, x1 = x0 + w * W, y1 = y0 + h * H;
        const D3DCOLOR c = s.colour == 1 ? 0xff0000ff : s.colour == 2 ? 0xffff0000 : 0xffffffff;
        const V q[4] = { { x0, y0, 0, 1, c, e.uv[0], e.uv[1] }, { x1, y0, 0, 1, c, e.uv[2], e.uv[1] },
                         { x0, y1, 0, 1, c, e.uv[0], e.uv[3] }, { x1, y1, 0, 1, c, e.uv[2], e.uv[3] } };
        States(device);
        device->SetTexture(0, textures_[e.sprite]);
        device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
        device->SetTexture(0, nullptr);
        return;
    }
}

void Hud::Draw(IDirect3DDevice9* device, const Values& v, float dt)
{
    if (elements_.empty()) return;
    // 0x53a1e0, once a frame (60 a second here): the pulse, and the values
    // sampled every 4th frame.
    clock_ += dt;
    for (int n = 0; clock_ >= 1.0f / 60 && n < 8; ++n) {
        clock_ -= 1.0f / 60;
        pulse_ += 0.018f;
        if (pulse_ >= 2) pulse_ = 0;
        if (--sampleWait_ < 1) {
            sampleWait_ = 4;
            shown_ = v;
        }
    }
    if (clock_ >= 1.0f / 60) clock_ = 0;
    D3DVIEWPORT9 vp;
    device->GetViewport(&vp);
    const float W = float(vp.Width), H = float(vp.Height);
    States(device);
    for (const Element& e : elements_) {
        // Groups 1, 2, 3: the damage, health and felony bars; 4: the gun.
        if (e.kind != 1 || !e.shown || e.group < 1 || e.group > 4) continue;
        if (e.group == 4 && (shown_.gun < 0 || IconGun(e.type) != shown_.gun)) continue;
        if (e.sprite >= int(textures_.size()) || !textures_[e.sprite]) continue;
        float colour[4] = { 1, 1, 1, 1 }, w = e.w;
        if (e.type == 0 || e.type == 1 || e.type == 2) {
            float value = e.type == 0 ? shown_.damage : e.type == 1 ? shown_.health : shown_.felony;
            value = std::max(0.0f, std::min(1.0f, value));
            w = value * 90.0f;  // 0x53a650: value x 90 / 640 of the screen
            Colour(e.type == 0 ? kDamage : e.type == 1 ? kHealth : kFelony, e.type == 1 ? 1 - value : value,
                   pulse_, colour);
        }
        if (w <= 0) continue;
        // 0x57e2b0: clip x = 2x - 1 - 0.0005, y = 1 - 2y + 0.001 (a nudge left
        // and up); the size in 640 x 480 pixels.
        const float x0 = (e.x - 0.00025f) * W, y0 = (e.y - 0.0005f) * H;
        const float x1 = x0 + w / 640.0f * W, y1 = y0 + e.h / 480.0f * H;
        const D3DCOLOR c = Pack(colour);
        const V q[4] = { { x0, y0, 0, 1, c, e.uv[0], e.uv[1] }, { x1, y0, 0, 1, c, e.uv[2], e.uv[1] },
                         { x0, y1, 0, 1, c, e.uv[0], e.uv[3] }, { x1, y1, 0, 1, c, e.uv[2], e.uv[3] } };
        device->SetTexture(0, textures_[e.sprite]);
        device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
    }
    device->SetTexture(0, nullptr);
}
