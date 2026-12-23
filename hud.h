#pragma once
// The in-car HUD's bars (BOOT_TO_MENU.md section 120).
//
// The HUD object is [0x8ac4c8] (getter 0x45b7f0). Its layout is loaded by
// 0x53aec0 at the level start (0x44b52c): OVERLAYS\TAKE_A_RIDE.BIN for a
// ride (CHASE_TRAIN.BIN, DG_QUICKCHASE / DG_GETAWAY for other modes), parsed
// by 0x53f990: {u32 magic 0xf1a690b9, u32 count (< 0x40), u32 header size,
// 0}, then count records of 0x30 bytes:
//   +0 byte: bits 0..2 kind (1 sprite, 2 text), bits 3..6 group, bit 7 shown
//   +3 byte: bits 0..2 player, bits 3..7 sprite (OVERLAYS.GFX material)
//   +4 i16 type (the update switch of 0x53a650), +6 i16
//   +8 / +0xc x / y (fractions of the screen), +0x10 / +0x14 w / h (pixels of
//   640 x 480), +0x20..+0x2c u0 v0 u1 v1 (sprites).
// Each element is drawn by 0x53fc80 when shown and its group's byte
// (+0x1828 + group, all 1 at load) is set; sprites go through 0x57e2b0: a
// quad from (x, y) to (x + w, y + h), colour the element's +0 (white at
// load).
//
// The per-player panel (HUD +0x10 + player x 4) samples every 4 frames
// (0x53a1e0): +0x10 the character's health (vtbl+0xb4), +0x14 the felony
// (police vtbl+0x4c = 0x430b00), +0x18 the car's damage (vtbl+0x64 =
// 0x509870: clamp(+0x1f78 + +0x1f7c, 0, 1)). 0x53a650 then sets a bar's width
// to value x 90 / 640 and its colour from a stop table (0x53ab30):
//   type 0 (car icon, row 3) damage, table 0x7a1eb8;
//   type 1 (heartbeat, row 1) health, table 0x7a1f18 at 1 - health;
//   type 2 (star, row 2) felony, table 0x7a1e58.
// A table is stops {r, g, b, a, at, pulse}; the value's span blends its two
// stops, or by the panel's pulse (+0x60, +0.018 a frame, wrapping at 2,
// folded to 0..1) when the upper stop's flag is 1. The felony bar is dull
// red up to 0.2 (the tick at x 0.1375 marks it) and then throbs red / blue.
// Group 4 (the top right: the icon and the rounds of the gun in his hand,
// types 3..10, 23) and the text items are not drawn here; the map is in
// minimap.h.
#include <d3d9.h>
#include <string>
#include <vector>

class Hud
{
public:
    ~Hud() { Release(); }
    // gameDir: the game's folder. Textures are made on the device.
    bool Load(IDirect3DDevice9* device, const std::string& gameDir);
    void Release();
    struct Values { float health = 1, felony = 0, damage = 0; };
    // One frame, after the scene (inside BeginScene / EndScene). Leaves the
    // fixed pipeline's states changed: the caller's state caches must forget.
    void Draw(IDirect3DDevice9* device, const Values& v, float dt);
    std::string report;

private:
    struct Element
    {
        int kind, group, sprite, type;
        bool shown;
        float x, y, w, h, uv[4];
    };
    std::vector<Element> elements_;
    std::vector<IDirect3DTexture9*> textures_;
    Values shown_;
    float clock_ = 0;     // seconds not yet stepped
    int sampleWait_ = 0;  // panel +0x58
    float pulse_ = 0;     // panel +0x60
};
