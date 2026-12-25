#pragma once
// The HUD's bars, the gun's icon and its rounds (BOOT_TO_MENU.md sections 120
// and 148).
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
// Group 4 (the top right) is the gun he has chosen: the character's +0x1638
// (vtbl+0x1f0), not the one in his hand (+0x1634), so it also shows in a car
// and with the gun put away. Panel +0x38 its type (-1 none), +0x3c the rounds
// loaded, +0x40 the spare ones, +0x48 endless (vtbl+0x38 / +0x2c / +0x30 /
// +0x44), sampled with the bars. Types 3..10 and 23 are the icons, each shown
// for one type of gun; type 14 the rounds ("%d/%d", text 6 of OVERLAYS.TXT),
// type 26 those of an endless gun ("%d/-", text 9): the caller draws them
// (Rounds, screentext.h). The other text items are not drawn; the map is in
// minimap.h.
//
// The crosshair (section 152) is the sprite of element type 17, drawn by the
// character (0x4bdc50 -> 0x53c820 -> 0x53cf70) and not with the others: its
// middle at the aim's point on the screen, which it follows by a fifth of the
// way each frame (0x78ea54; +0x1a4d, +0x1a50, +0x1a54).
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
    struct Values
    {
        float health = 1, felony = 0, damage = 0;
        int gun = -1, loaded = 0, spare = 0;  // the gun chosen
        bool endless = false;
    };
    // One frame, after the scene (inside BeginScene / EndScene). Leaves the
    // fixed pipeline's states changed: the caller's state caches must forget.
    void Draw(IDirect3DDevice9* device, const Values& v, float dt);
    // The rounds' text as last sampled: its id in OVERLAYS.TXT, the box
    // (fractions of the screen), scale and alignment. False: no gun.
    struct Text { int id, loaded, spare, align; float x, y, width, scale; };
    bool Rounds(Text& out) const;
    // The crosshair of one frame. x, y: where the aim is on the screen (-1..1,
    // y up), on: false when it is not shown (it then starts afresh). colour:
    // 0 white, 1 blue, 2 red.
    struct Sight { bool on = false; float x = 0, y = 0; int colour = 0; };
    void DrawSight(IDirect3DDevice9* device, const Sight& s, float dt);
    std::string report;

private:
    struct Element
    {
        int kind, group, sprite, type, align, text;
        bool shown;
        float x, y, w, h, scale, uv[4];
    };
    static void States(IDirect3DDevice9* device);
    std::vector<Element> elements_;
    std::vector<IDirect3DTexture9*> textures_;
    Values shown_;
    float clock_ = 0;     // seconds not yet stepped
    int sampleWait_ = 0;  // panel +0x58
    float pulse_ = 0;     // panel +0x60
    bool sightOn_ = false;  // +0x1a4d
    float sight_[2] = {};   // +0x1a50, +0x1a54
};
