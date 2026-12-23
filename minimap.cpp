#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "minimap.h"
#include "level.h"
#include "mdpc.h"
#include "render.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
const float kScale = 0.002f;    // 0x78ec5c, 0x78ee90 (negative, for x)
const float kHeight = 1.7f;     // +0x20
const float kLandAlpha = 0.6f;  // +0x204
const float kPi = 3.14159265f;
// The world's bounds by city (0x53d120): x and z, least and most.
const float kBounds[3][4] = { { -2925, -2660, 2405, 2365 }, { -3280, -1510, 3350, 1415 }, { -1905, -2010, 3055, 2430 } };
// 0x7e5e60 and 0x7e5e90: the brightness of the flash, 0..255.
const int kFade[12] = { 0xff, 0xff, 0xf0, 0xaa, 0x78, 0x50, 0x37, 0x26, 0x17, 0x0d, 0x0a, 0 };
const int kPulse[16] = { 0xff, 0xf0, 0xaa, 0x78, 0x50, 0x37, 0x26, 0x17, 0x0d, 0x0a };

struct Vertex { float x, y, z, rhw; D3DCOLOR c; float u, v; };

D3DCOLOR Pack(const float c[4])
{
    auto b = [](float f) { return DWORD(std::max(0.0f, std::min(1.0f, f)) * 255.0f + 0.5f); };
    return D3DCOLOR_ARGB(b(c[3]), b(c[0]), b(c[1]), b(c[2]));
}

IDirect3DTexture9* Sprite(IDirect3DDevice9* device, const std::string& file, size_t material)
{
    OverlayGfx gfx;
    if (!gfx.Load(file) || material >= gfx.Materials().size()) return nullptr;
    const Texture& t = gfx.Materials()[material];
    IDirect3DTexture9* tex = nullptr;
    D3DLOCKED_RECT lr;
    if (t.px.empty() || FAILED(device->CreateTexture(t.w, t.h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)))
        return nullptr;
    if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0))) {
        for (int y = 0; y < t.h; ++y)
            memcpy(static_cast<uint8_t*>(lr.pBits) + size_t(y) * lr.Pitch, &t.px[size_t(y) * t.w], size_t(t.w) * 4);
        tex->UnlockRect(0);
    }
    return tex;
}
}  // namespace

bool MiniMap::Load(IDirect3DDevice9* device, const std::string& gameDir, const MdpcPackage* map, int city)
{
    Release();
    if (!map) {
        report = "the city's .MAP not read";
        return false;
    }
    // Its place: the element of type 15 (hud.h has the record's layout).
    const std::vector<uint8_t> d = ReadFile(gameDir + "\\OVERLAYS\\TAKE_A_RIDE.BIN");
    uint32_t head[3] = {};
    if (d.size() >= 0x10) memcpy(head, d.data(), sizeof(head));
    for (size_t r = head[2]; w_ <= 0 && r + 0x30 <= d.size() && r < head[2] + size_t(head[1]) * 0x30; r += 0x30) {
        int16_t type;
        float place[4];
        memcpy(&type, &d[r + 4], 2);
        memcpy(place, &d[r + 8], sizeof(place));
        if (type == 15) x_ = place[0], y_ = place[1], w_ = place[2] / 640.0f, h_ = place[3] / 480.0f;
    }
    if (w_ <= 0 || h_ <= 0) {
        report = "no element of type 15 in OVERLAYS\\TAKE_A_RIDE.BIN";
        return false;
    }
    void* p;
    for (const MdpcVertexBuffer& vb : map->vertexBuffers) {
        IDirect3DVertexBuffer9* b = nullptr;
        const UINT bytes = UINT(vb.data.size());
        if (vb.stride == 48 &&
            SUCCEEDED(device->CreateVertexBuffer(bytes, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &b, nullptr)) &&
            SUCCEEDED(b->Lock(0, 0, &p, 0))) {
            memcpy(p, vb.data.data(), bytes);
            b->Unlock();
        }
        vbs_.push_back(b);
    }
    const UINT bytes = UINT(map->indices.size() * 2);
    if (bytes && SUCCEEDED(device->CreateIndexBuffer(bytes, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib_, nullptr)) &&
        SUCCEEDED(ib_->Lock(0, 0, &p, 0))) {
        memcpy(p, map->indices.data(), bytes);
        ib_->Unlock();
    }
    for (const MdpcTexture& t : map->textures) textures_.push_back(CreateDds(device, t.dds));
    frame_ = Sprite(device, gameDir + "\\OVERLAYS\\OVERLAYS.GFX", 0);  // 0x3c0000
    white_ = Sprite(device, gameDir + "\\OVERLAYS\\WHITE.GFX", 5);     // 0x2c0005
    if (!ib_) {
        report = "no index buffer";
        return false;
    }
    map_ = map;
    city_ = city < 0 || city > 2 ? 0 : city;
    char line[160];
    snprintf(line, sizeof(line), "%zu models, %zu textures, at %.4f %.4f size %.4f %.4f%s%s", map->models.size(),
             textures_.size(), x_, y_, w_, h_, frame_ ? "" : ", no frame", white_ ? "" : ", no flash");
    report = line;
    return true;
}

void MiniMap::Release()
{
    for (IDirect3DVertexBuffer9* b : vbs_)
        if (b) b->Release();
    for (IDirect3DTexture9* t : textures_)
        if (t) t->Release();
    if (ib_) ib_->Release();
    if (frame_) frame_->Release();
    if (white_) white_->Release();
    DropPicture();
    vbs_.clear();
    textures_.clear();
    ib_ = nullptr;
    frame_ = white_ = nullptr;
    map_ = nullptr;
    w_ = h_ = 0;
    started_ = chased_ = chasedBefore_ = wanted_ = false;
    counter_ = 0;
    fade_ = 0;
    marks_.clear();
    for (float& f : flash_) f = 0;
}

void MiniMap::Tick(const float pos[3], float heading, bool chased, bool wanted, const std::vector<Mark>& marks)
{
    // 0x53f130: inside the city's bounds, the heading within 0..2 pi
    const float* b = kBounds[city_];
    at_[0] = std::max(b[0], std::min(b[2], pos[0]));
    at_[1] = std::max(b[1], std::min(b[3], pos[2]));
    heading = std::fmod(heading, 2 * kPi);
    if (heading < 0) heading += 2 * kPi;
    before_ = started_ ? heading_ : heading;
    heading_ = heading;
    started_ = true;
    marks_ = marks;
    if (marks_.size() > 16) marks_.resize(16);  // 0x53dee0
    wanted_ = wanted;
    chased_ = chased;
    Flash();
}

// 0x53d580: every fourth tick the colour over the map. Chased: red and blue
// in turn; afterwards a white flash that fades.
void MiniMap::Flash()
{
    if (++counter_ & 3) return;
    const int n = int(counter_ >> 2);
    auto set = [this](float r, float g, float b, float a) { flash_[0] = r, flash_[1] = g, flash_[2] = b, flash_[3] = a; };
    if (chased_) {
        if (chasedBefore_) set(kPulse[n & 15] / 255.0f, 0, kPulse[(n - 8) & 15] / 255.0f, 0.4f);
    } else {
        if (chasedBefore_) fade_ = 0x30;
        if (fade_ > 0) {
            int sum = 0;
            for (int k = 0; k < 4; ++k) sum += kFade[(0x2f - fade_ + k) / 4];
            set(1, 1, 1, float(sum / 4) / 255.0f);
            --fade_;
        } else {
            set(0, 0, 0, 0);
        }
    }
    chasedBefore_ = chased_;
}

namespace
{
// A part of the screen, x, y, w, h in fractions.
D3DVIEWPORT9 Part(const D3DVIEWPORT9& whole, const float r[4])
{
    D3DVIEWPORT9 vp = whole;
    vp.X = whole.X + DWORD(r[0] * whole.Width), vp.Y = whole.Y + DWORD(r[1] * whole.Height);
    vp.Width = DWORD(r[2] * whole.Width), vp.Height = DWORD(r[3] * whole.Height);
    return vp;
}

void Quad(IDirect3DDevice9* device, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, D3DCOLOR c)
{
    const Vertex q[4] = { { x0, y0, 0, 1, c, u0, v0 }, { x1, y0, 0, 1, c, u1, v0 },
                          { x0, y1, 0, 1, c, u0, v1 }, { x1, y1, 0, 1, c, u1, v1 } };
    device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(Vertex));
}
}  // namespace

void MiniMap::States(IDirect3DDevice9* device)
{
    // Preset 0x19 over the default states (render.cpp)
    static const DWORD kStates[][2] = {
        { D3DRS_ZENABLE, FALSE }, { D3DRS_ZWRITEENABLE, FALSE }, { D3DRS_STENCILENABLE, FALSE },
        { D3DRS_ALPHATESTENABLE, TRUE }, { D3DRS_ALPHAFUNC, D3DCMP_GREATER }, { D3DRS_ALPHAREF, 1 },
        { D3DRS_ALPHABLENDENABLE, TRUE }, { D3DRS_SEPARATEALPHABLENDENABLE, FALSE }, { D3DRS_BLENDOP, D3DBLENDOP_ADD },
        { D3DRS_SRCBLEND, D3DBLEND_SRCALPHA }, { D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA },
        { D3DRS_CULLMODE, D3DCULL_CW }, { D3DRS_FOGENABLE, FALSE }, { D3DRS_LIGHTING, FALSE },
        { D3DRS_COLORWRITEENABLE, 0xf }, { D3DRS_SRGBWRITEENABLE, FALSE },
    };
    device->SetVertexShader(nullptr);
    device->SetPixelShader(nullptr);
    for (const auto& s : kStates) device->SetRenderState(D3DRENDERSTATETYPE(s[0]), s[1]);
    static const DWORD kStage[][2] = {
        { D3DTSS_COLOROP, D3DTOP_MODULATE2X }, { D3DTSS_COLORARG1, D3DTA_TEXTURE }, { D3DTSS_COLORARG2, D3DTA_TFACTOR },
        { D3DTSS_ALPHAOP, D3DTOP_MODULATE }, { D3DTSS_ALPHAARG1, D3DTA_TEXTURE }, { D3DTSS_ALPHAARG2, D3DTA_TFACTOR },
        { D3DTSS_TEXCOORDINDEX, 0 }, { D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE },
    };
    for (const auto& s : kStage) device->SetTextureStageState(0, D3DTEXTURESTAGESTATETYPE(s[0]), s[1]);
    device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    device->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
    device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
}

// The scene of a view, in its part of the screen (0x53e140).
void MiniMap::DrawModels(IDirect3DDevice9* device, const View& v, const D3DVIEWPORT9& vp)
{
    if (!vp.Width || !vp.Height || FAILED(device->SetViewport(&vp))) return;
    States(device);
    // The camera's rows (cos a, sin a, 0), (-sin a, cos a, 0), (0, 0, 1): it
    // looks along -z.
    const float ca = std::cos(v.heading), sa = std::sin(v.heading);
    const float cx = -kScale * v.atX, cy = kScale * v.atZ;
    D3DMATRIX view = {}, proj = {};
    view._11 = ca, view._21 = sa, view._41 = -(cx * ca + cy * sa);
    view._12 = -sa, view._22 = ca, view._42 = -(-cx * sa + cy * ca);
    view._33 = 1, view._43 = -v.height, view._44 = 1;
    // 0x57ce50: pi / 4 wide, the height by the aspect, 0.25 to about 8013
    const float zn = 0.25f, zf = 8013.0f;
    proj._11 = 1.0f / std::tan(kPi / 8), proj._22 = proj._11 * v.aspect;
    proj._33 = zf / (zn - zf), proj._34 = -1, proj._43 = zn * zf / (zn - zf);
    device->SetTransform(D3DTS_VIEW, &view);
    device->SetTransform(D3DTS_PROJECTION, &proj);

    const float px = -kScale * at_[0], py = kScale * at_[1];  // the player
    std::vector<Item> items = { { 0, 0, 0, 0, 1 }, { 1, 0, 0, 0, v.land }, { 2, 0, 0, 0, 1 }, { 7, px, py, heading_, 1 } };
    // A unit: model 8, or 9 and 4 in turn while somebody is wanted
    const int unit = !wanted_ ? 8 : (counter_ & 0x3f) >= 0x20 ? 9 : 4;
    for (const Mark& m : marks_) items.push_back({ unit, -kScale * m.x, kScale * m.z, m.heading, m.onFoot ? 0.5f : 1.0f });

    // The groups in the order of their materials' types
    struct Part { int type; const Item* item; const MdpcModel* model; const MdpcGroup* group; int texture; };
    std::vector<Part> parts;
    for (const Item& i : items) {
        if (size_t(i.model) >= map_->models.size()) continue;
        const MdpcModel& m = map_->models[size_t(i.model)];
        for (const MdpcSubmesh& sm : m.lods[0])
            for (const MdpcGroup& g : sm.groups) {
                const size_t mat = g.material & 0xffff;
                if (g.material >> 16 != map_->uid || mat >= map_->materials.size() || map_->materials[mat].empty()) continue;
                const MdpcSubstance& s = map_->materials[mat][0];
                parts.push_back({ int8_t(s.bytes[0]), &i, &m, &g, s.textures.empty() ? -1 : s.textures[0] });
            }
    }
    std::stable_sort(parts.begin(), parts.end(), [](const Part& l, const Part& r) { return l.type < r.type; });
    device->SetFVF(D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX2 | D3DFVF_TEXCOORDSIZE4(1));  // 48 bytes
    device->SetIndices(ib_);
    for (const Part& p : parts) {
        IDirect3DVertexBuffer9* vb = p.model->vertexBuffer < vbs_.size() ? vbs_[p.model->vertexBuffer] : nullptr;
        if (!vb || p.texture < 0 || size_t(p.texture) >= textures_.size() || !textures_[size_t(p.texture)]) continue;
        const float c = std::cos(p.item->angle), s = std::sin(p.item->angle);
        D3DMATRIX world = {};
        world._11 = c, world._12 = s, world._21 = -s, world._22 = c, world._33 = world._44 = 1;
        world._41 = p.item->x, world._42 = p.item->y;
        device->SetTransform(D3DTS_WORLD, &world);
        // 1.302 = 2 x 0.651 (0x3f26a6a7)
        const float factor[4] = { 0.65098f, 0.65098f, 0.65098f, p.item->alpha };
        device->SetRenderState(D3DRS_TEXTUREFACTOR, Pack(factor));
        device->SetTexture(0, textures_[size_t(p.texture)]);
        device->SetStreamSource(0, vb, 0, 48);
        device->DrawIndexedPrimitive(D3DPRIMITIVETYPE(p.group->type), p.group->baseVertex, p.group->minIndex,
                                     p.group->numVertices, p.group->startIndex, p.group->primitives);
    }
}

void MiniMap::SpriteStates(IDirect3DDevice9* device)
{
    device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
}

// The frame: eight quads 4 pixels wide of the 16 x 16 sprite's quarters
void MiniMap::DrawFrame(IDirect3DDevice9* device, const D3DVIEWPORT9& vp)
{
    if (!frame_) return;
    const float X = float(vp.X), Y = float(vp.Y), W = float(vp.Width), H = float(vp.Height);
    device->SetTexture(0, frame_);
    const float xs[4] = { X, X + 4, X + W - 4, X + W }, ys[4] = { Y, Y + 4, Y + H - 4, Y + H };
    const float uv[4] = { 0, 0.25f, 0.75f, 1 };
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            if (r != 1 || c != 1)
                Quad(device, xs[c], ys[r], xs[c + 1], ys[r + 1], uv[c], uv[r], uv[c + 1], uv[r + 1], 0xffffffff);
}

void MiniMap::Draw(IDirect3DDevice9* device, float fraction)
{
    if (!map_ || !started_) return;
    D3DVIEWPORT9 whole;
    device->GetViewport(&whole);
    // Over the player, the heading blended over the last tick the short way
    // round (0x53f0a0), his place not.
    View v = Corner();
    float turn = heading_ - before_;
    if (turn > kPi) turn -= 2 * kPi;
    else if (turn < -kPi) turn += 2 * kPi;
    v.heading = before_ + turn * fraction;
    const D3DVIEWPORT9 vp = Part(whole, &v.x);
    if (!vp.Width || !vp.Height) return;
    DrawModels(device, v, vp);
    SpriteStates(device);
    DrawFrame(device, vp);
    if (white_ && (chased_ || fade_ > 0)) {
        device->SetTexture(0, white_);
        Quad(device, float(vp.X), float(vp.Y), float(vp.X + vp.Width), float(vp.Y + vp.Height), 0, 0, 1, 1, Pack(flash_));
    }
    device->SetTexture(0, nullptr);
    device->SetStreamSource(0, nullptr, 0, 0);
    device->SetIndices(nullptr);
    device->SetViewport(&whole);
}

MiniMap::View MiniMap::Corner() const
{
    return { x_, y_, w_, h_, 1.0f, kHeight, kLandAlpha, at_[0], at_[1], heading_ };
}

// 0x53bee0: over the whole screen as far above as the map gets wider.
MiniMap::View MiniMap::Full(float aspect) const
{
    View v = Corner();
    v.x = v.y = 0, v.w = v.h = 1;
    v.aspect = aspect, v.land = 1.0f;
    if (w_ > 0) v.height = kHeight * (1.0f / w_);
    return v;
}

void MiniMap::Clamp(View& v) const
{
    const float* b = kBounds[city_];
    v.atX = std::max(b[0], std::min(b[2], v.atX));
    v.atZ = std::max(b[1], std::min(b[3], v.atZ));
}

MiniMap::View MiniMap::Blend(const View& a, const View& b, float f)
{
    f = std::max(0.0f, std::min(1.0f, f));
    auto mix = [f](float p, float q) { return p + (q - p) * f; };
    View v = { mix(a.x, b.x), mix(a.y, b.y), mix(a.w, b.w), mix(a.h, b.h), mix(a.aspect, b.aspect), mix(a.height, b.height),
               mix(a.land, b.land), mix(a.atX, b.atX), mix(a.atZ, b.atZ), 0 };
    float turn = b.heading - a.heading;  // the short way round
    if (turn > kPi) turn -= 2 * kPi;
    else if (turn < -kPi) turn += 2 * kPi;
    v.heading = a.heading + turn * f;
    return v;
}

bool MiniMap::TakePicture(IDirect3DDevice9* device)
{
    DropPicture();
    IDirect3DSurface9 *back = nullptr, *to = nullptr;
    D3DSURFACE_DESC d;
    bool ok = SUCCEEDED(device->GetRenderTarget(0, &back)) && SUCCEEDED(back->GetDesc(&d)) &&
              SUCCEEDED(device->CreateTexture(256, 256, 1, D3DUSAGE_RENDERTARGET, d.Format, D3DPOOL_DEFAULT, &picture_, nullptr)) &&
              SUCCEEDED(picture_->GetSurfaceLevel(0, &to)) &&
              SUCCEEDED(device->StretchRect(back, nullptr, to, nullptr, D3DTEXF_NONE));
    if (to) to->Release();
    if (back) back->Release();
    if (!ok) DropPicture();
    return ok;
}

void MiniMap::DropPicture()
{
    if (picture_) picture_->Release();
    picture_ = nullptr;
}

// The HUD's draw 0x53bc50 while +0x1a58, in the order of the types: the
// picture (0x21), the map (0x22..0x2d), the picture again (0x30), the frames.
void MiniMap::DrawPaused(IDirect3DDevice9* device, const View& v, const float picture[4], float over)
{
    if (!map_) return;
    D3DVIEWPORT9 whole;
    device->GetViewport(&whole);
    const D3DVIEWPORT9 pic = Part(whole, picture), vp = Part(whole, &v.x);
    auto copy = [&](float alpha) {
        device->SetViewport(&whole);
        SpriteStates(device);
        // The back buffer's alpha holds the shadows' strength: not used
        device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
        if (!picture_) device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);  // lost with the device
        device->SetTexture(0, picture_);
        const float c[4] = { picture_ ? 1.0f : 0.0f, picture_ ? 1.0f : 0.0f, picture_ ? 1.0f : 0.0f, alpha };
        Quad(device, float(pic.X) - 0.5f, float(pic.Y) - 0.5f, float(pic.X + pic.Width) - 0.5f,
             float(pic.Y + pic.Height) - 0.5f, 0, 0, 1, 1, Pack(c));
        device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    };
    States(device);
    copy(1.0f);
    DrawModels(device, v, vp);
    if (over > 0) copy(over);
    device->SetViewport(&whole);
    SpriteStates(device);
    DrawFrame(device, vp);
    DrawFrame(device, pic);
    device->SetTexture(0, nullptr);
    device->SetStreamSource(0, nullptr, 0, 0);
    device->SetIndices(nullptr);
    device->SetViewport(&whole);
}
