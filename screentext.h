#pragma once
// Text over the ride's Direct3D view (section 134): the script's messages
// (mpc.h ScriptMessages) and the mission's result message. The game draws
// them through its screen text object [0x8ac254] (vtbl+0x20) with a block
// set up by 0x45c410: colour +0 (white), font +0x14, x / y / wrap width
// +0x18..+0x20 (fractions of the screen), scale +0x24 / +0x28, alignment
// +0x2c (2 centred in the box, 0 left). Its layout code (the glyph renderer
// behind 0x5761a0) was not traced: here the program's FONT.BNK layout
// (mec.h Font) on a 640 x 480 frame, greedy word wrap in the box, the font's
// line pitch times the scale.
#include <d3d9.h>
#include <functional>
#include <string>
#include <vector>

class Font;
struct Canvas;

class ScreenText
{
public:
    ~ScreenText() { Release(); }
    void Release();
    struct Item
    {
        std::wstring text;
        float x = 0, y = 0, width = 1, scale = 1, alpha = 1;
        int align = 0;
        bool bottom = false;  // y is the bottom of the text (the queue's 0.97)
    };
    // After the scene, inside BeginScene / EndScene; changes render states.
    void Draw(IDirect3DDevice9* device, const Font& font, const std::vector<Item>& items);
    // A menu over the view (section 147): what `paint` draws on a 640 x 480
    // canvas, over the whole viewport. It is painted again only if `changed`.
    void DrawMenu(IDirect3DDevice9* device, const std::function<void(Canvas&)>& paint, bool changed);

private:
    struct Cached { std::wstring key; IDirect3DTexture9* tex = nullptr; int used = 0; };
    std::vector<Cached> cache_;
    int frame_ = 0;
    IDirect3DTexture9* Make(IDirect3DDevice9* device, const Font& font, const Item& it);
    static IDirect3DTexture9* Paint(IDirect3DDevice9* device, const std::function<void(Canvas&)>& paint);
    static void States(IDirect3DDevice9* device);
    static void Whole(IDirect3DDevice9* device, IDirect3DTexture9* tex, float alpha);
    IDirect3DTexture9* menu_ = nullptr;
};
