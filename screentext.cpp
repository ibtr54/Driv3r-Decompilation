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

void Layout(const Font& font, const ScreenText::Item& it, Canvas& cv)
{
    static const float kWhite[4] = { 1, 1, 1, 1 };
    const float boxX = it.x * kW, boxW = it.width * kW, pitch = font.LinePitch() * it.scale;
    const auto lines = Wrap(font, it.text, boxW, it.scale);
    float y = it.y * kH - (it.bottom ? pitch * lines.size() : 0.0f);
    for (const auto& l : lines) {
        const float x = it.align == 2 ? boxX + (boxW - font.Width(l, it.scale)) * 0.5f : boxX;
        font.Draw(cv, l, x, y, it.scale, it.scale, kWhite);
        y += pitch;
    }
}

}  // namespace

void ScreenText::Release()
{
    for (auto& c : cache_)
        if (c.tex) c.tex->Release();
    cache_.clear();
    if (menu_) menu_->Release();
    menu_ = nullptr;
}

IDirect3DTexture9* ScreenText::Make(IDirect3DDevice9* device, const Font& font, const Item& it)
{
    return Paint(device, [&](Canvas& cv) { Layout(font, it, cv); });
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

void ScreenText::Draw(IDirect3DDevice9* device, const Font& font, const std::vector<Item>& items)
{
    ++frame_;
    if (items.empty() || !font.Loaded()) return;
    States(device);
    for (const Item& it : items) {
        wchar_t key[96];
        swprintf(key, 96, L"|%.3f|%.3f|%.3f|%.3f|%d|%d", it.x, it.y, it.width, it.scale, it.align, int(it.bottom));
        const std::wstring k = it.text + key;
        Cached* c = nullptr;
        for (auto& e : cache_)
            if (e.key == k) c = &e;
        if (!c) {
            if (cache_.size() >= 8) {  // the least recently used goes
                auto old = std::min_element(cache_.begin(), cache_.end(),
                                            [](const Cached& a, const Cached& b) { return a.used < b.used; });
                if (old->tex) old->tex->Release();
                cache_.erase(old);
            }
            cache_.push_back({ k, Make(device, font, it), frame_ });
            c = &cache_.back();
        }
        c->used = frame_;
        if (!c->tex) continue;
        Whole(device, c->tex, it.alpha);
    }
    device->SetTexture(0, nullptr);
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
