#pragma once
// Text over the ride's Direct3D view (sections 134, 148): the script's
// messages (mpc.h ScriptMessages), the mission's result message and the
// rounds of the gun (hud.h). The game draws
// them through its screen text object [0x8ac254] (vtbl+0x20) with a block
// set up by 0x45c410: colour +0 (white), font +0x14, x / y / wrap width
// +0x18..+0x20 (fractions of the screen), scale +0x24 / +0x28, alignment
// +0x2c (0 left, 1 right, 2 centred in the box). The layout behind it
// (0x574cd0, lines placed by 0x575300) works in pixels of 640 x 480, the
// box's x and width cut to whole ones; a glyph is a quad of the font page
// (0x575410), its y the line's + (its offset - the font's top offset) x the
// scale. Lines are the font's pitch x the scale apart; the wrap here is
// greedy by words.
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
        int align = 0;        // 0 left, 1 right, 2 centred
        bool bottom = false;  // y is the bottom of the text (the queue's 0.97)
    };
    // After the scene, inside BeginScene / EndScene; changes render states.
    // filter: the texture filter setting (mec.h Canvas::filter).
    void Draw(IDirect3DDevice9* device, const Font& font, const std::vector<Item>& items, int filter);
    // A menu over the view (section 147): what `paint` draws on a 640 x 480
    // canvas, over the whole viewport. It is painted again only if `changed`.
    void DrawMenu(IDirect3DDevice9* device, const std::function<void(Canvas&)>& paint, bool changed);

private:
    std::vector<IDirect3DTexture9*> pages_;  // the font's
    static IDirect3DTexture9* Paint(IDirect3DDevice9* device, const std::function<void(Canvas&)>& paint);
    static void States(IDirect3DDevice9* device);
    static void Whole(IDirect3DDevice9* device, IDirect3DTexture9* tex, float alpha);
    IDirect3DTexture9* menu_ = nullptr;
};
