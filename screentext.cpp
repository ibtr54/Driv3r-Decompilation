// Text over the ride's view: see screentext.h.
#include "screentext.h"


#include "mec.h"

#include <algorithm>
#include <cstring>

namespace {

const int kW = 640, kH = 480, kTexW = 1024, kTexH = 512;

std::vector<std::wstring> Wrap(const Font& font, const std::wstring& s, float width, float sx)
{
    if (font.Width(s, sx) <= width) return { s };
    std::vector<std::wstring> lines;
    std::wstring cur, word;
    auto flush = [&] {
        if (word.empty()) return;
        std::wstring trial = cur.empty() ? word : cur + L' ' + word;
        if (!cur.empty() && font.Width(trial, sx) > width) lines.push_back(cur), cur = word;
        else cur = trial;
        word.clear();
    };
    for (wchar_t c : s) {
        if (c == L'\r') continue;
        if (c == L'\n') { flush(); lines.push_back(cur); cur.clear(); continue; }
        if (c == L' ') { flush(); continue; }
        word += c;
    }
    flush();
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

// 0x574cd0 / 0x575300: the lines' glyphs in pixels of 640 x 480.
void Layout(const Font& font, const ScreenText::Item& it, std::vector<Font::Quad>& out)
{
    const float boxX = float(int(it.x * kW)), boxW = float(int(it.width * kW)), pitch = font.LinePitch() * it.scale;
    const auto lines = Wrap(font, it.text, boxW, it.scale);
    float y = it.y * kH - (it.bottom ? pitch * lines.size() : 0.0f) - font.TopOffset() * it.scale;
    for (const auto& l : lines) {
        const float room = boxW - font.Width(l, it.scale);
        font.Quads(l, boxX + (it.align == 1 ? room : it.align == 2 ? room * 0.5f : 0.0f), y, it.scale, it.scale, out);
        y += pitch;
    }
}

}  // namespace

void ScreenText::Release()
{
    for (IDirect3DTexture9* p : pages_)
        if (p) p->Release();
    pages_.clear();
    if (menu_) menu_->Release();
    menu_ = nullptr;
}

IDirect3DTexture9* ScreenText::Paint(IDirect3DDevice9* device, const std::function<void(Canvas&)>& paint)
{
    // Drawn twice, on black and on white: the pair gives each pixel's alpha
    // and colour (the canvas itself is opaque).
    std::vector<uint32_t> black(size_t(kW) * kH, 0xff000000u), white(size_t(kW) * kH, 0xffffffffu);
    Canvas cb, cw;
    cb.px = black.data(), cb.w = kW, cb.h = kH;
    cw.px = white.data(), cw.w = kW, cw.h = kH;
    paint(cb);
    paint(cw);
    IDirect3DTexture9* tex = nullptr;
    if (FAILED(device->CreateTexture(kTexW, kTexH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr))) return nullptr;
    D3DLOCKED_RECT lr;
    if (FAILED(tex->LockRect(0, &lr, nullptr, 0))) {
        tex->Release();
        return nullptr;
    }
    for (int y = 0; y < kTexH; ++y) {
        uint32_t* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(lr.pBits) + size_t(y) * lr.Pitch);
        for (int x = 0; x < kTexW; ++x) {
            if (x >= kW || y >= kH) { row[x] = 0; continue; }
            const uint32_t b = black[size_t(y) * kW + x], w = white[size_t(y) * kW + x];
            uint32_t out = 0;
            int a = 0;
            for (int k = 0; k < 3; ++k) a = (std::max)(a, 255 - int((w >> (8 * k) & 255) - (b >> (8 * k) & 255)));
            a = (std::min)(255, (std::max)(0, a));
            if (a > 0)
                for (int k = 0; k < 3; ++k) out |= uint32_t((std::min)(255, int(b >> (8 * k) & 255) * 255 / a)) << (8 * k);
            row[x] = out | uint32_t(a) << 24;
        }
    }
    tex->UnlockRect(0);
    return tex;
}

void ScreenText::States(IDirect3DDevice9* device)
{
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_LIGHTING, FALSE);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_FOGENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    device->SetVertexShader(nullptr);
    device->SetPixelShader(nullptr);
    device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
}

// A 640 x 480 canvas over the whole viewport.
void ScreenText::Whole(IDirect3DDevice9* device, IDirect3DTexture9* tex, float alpha)
{
    struct V { float x, y, z, w; DWORD c; float u, v; };
    D3DVIEWPORT9 vp;
    device->GetViewport(&vp);
    const DWORD col = D3DCOLOR_ARGB(int((std::max)(0.0f, (std::min)(1.0f, alpha)) * 255), 255, 255, 255);
    const float x0 = float(vp.X) - 0.5f, y0 = float(vp.Y) - 0.5f, x1 = x0 + vp.Width, y1 = y0 + vp.Height;
    const float u1 = float(kW) / kTexW, v1 = float(kH) / kTexH;
    const V q[4] = { { x0, y0, 0, 1, col, 0, 0 }, { x1, y0, 0, 1, col, u1, 0 },
                     { x0, y1, 0, 1, col, 0, v1 }, { x1, y1, 0, 1, col, u1, v1 } };
    device->SetTexture(0, tex);
    device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
}

void ScreenText::Draw(IDirect3DDevice9* device, const Font& font, const std::vector<Item>& items, int filter)
{
    if (items.empty() || !font.Loaded()) return;
    if (pages_.empty())
        for (const Texture& t : font.Pages()) {
            IDirect3DTexture9* tex = nullptr;
            // with its smaller levels: text below full size is drawn from them
            if (!t.px.empty())
                device->CreateTexture(t.w, t.h, UINT(1 + t.mips.size()), 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr);
            for (size_t m = 0; tex && m <= t.mips.size(); ++m) {
                const int w = m ? t.mips[m - 1].w : t.w, h = m ? t.mips[m - 1].h : t.h;
                const std::vector<uint32_t>& px = m ? t.mips[m - 1].px : t.px;
                D3DLOCKED_RECT lr;
                if (FAILED(tex->LockRect(UINT(m), &lr, nullptr, 0))) continue;
                for (int y = 0; y < h; ++y)
                    memcpy(static_cast<uint8_t*>(lr.pBits) + size_t(y) * lr.Pitch, &px[size_t(y) * w], size_t(w) * 4);
                tex->UnlockRect(UINT(m));
            }
            pages_.push_back(tex);
        }
    States(device);
    // 0x5c9710: 0 point, 1 bilinear with the nearest level, 2 both blended
    if (!filter) {
        device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    }
    device->SetSamplerState(0, D3DSAMP_MIPFILTER, filter == 2 ? D3DTEXF_LINEAR : D3DTEXF_POINT);
    D3DVIEWPORT9 vp;
    device->GetViewport(&vp);
    struct V { float x, y, z, w; DWORD c; float u, v; };
    std::vector<Font::Quad> quads;
    for (const Item& it : items) {
        quads.clear();
        Layout(font, it, quads);
        const DWORD c = D3DCOLOR_ARGB(int((std::max)(0.0f, (std::min)(1.0f, it.alpha)) * 255), 255, 255, 255);
        for (const Font::Quad& q : quads) {
            if (q.page >= int(pages_.size()) || !pages_[q.page]) continue;
            // 0x57e2b0, as the HUD's sprites: a nudge left and up
            const float x0 = float(vp.X) + (q.x / kW - 0.00025f) * vp.Width, x1 = x0 + q.w / kW * vp.Width;
            const float y0 = float(vp.Y) + (q.y / kH - 0.0005f) * vp.Height, y1 = y0 + q.h / kH * vp.Height;
            const V v[4] = { { x0, y0, 0, 1, c, q.u0, q.v0 }, { x1, y0, 0, 1, c, q.u1, q.v0 },
                             { x0, y1, 0, 1, c, q.u0, q.v1 }, { x1, y1, 0, 1, c, q.u1, q.v1 } };
            device->SetTexture(0, pages_[q.page]);
            device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(V));
        }
    }
    device->SetTexture(0, nullptr);
    device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
}

void ScreenText::DrawMenu(IDirect3DDevice9* device, const std::function<void(Canvas&)>& paint, bool changed)
{
    if (changed || !menu_) {
        if (menu_) menu_->Release();
        menu_ = Paint(device, paint);
    }
    if (!menu_) return;
    States(device);
    Whole(device, menu_, 1.0f);
    device->SetTexture(0, nullptr);
}
