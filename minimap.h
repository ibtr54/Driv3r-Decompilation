#pragma once
// The map on the HUD (BOOT_TO_MENU.md section 146), read with REA.
//
// The HUD ([0x8ac4c8]) keeps it at +0x10: an object of 0x4a4 bytes (vtable
// 0x7890e8, set up by 0x53d120, ticked by 0x539ec0, drawn by 0x53e140). Its
// place is the hidden element of type 15 in OVERLAYS\TAKE_A_RIDE.BIN. It is
// a scene of its own: the models of OVERLAYS\<city>.MAP (package 0x35) seen
// from 1.7 above the player, 45 degrees wide, turned by his heading. A point
// (x, z) of the world is (-0.002 x, 0.002 z, 0) there.
//   model 0 the roads, 1 the land and the sea (alpha 0.6), 2 the names of
//   the districts, 3 a mark shown when 0x548170 finds everything done in the
//   city (not here), 7 the player, 8 a unit's field of view, 9 and 4 the
//   same twice, for the flashing ones; 5 and 6 objectives.
// Drawn in the order of the materials' runtime types (34..45: the land, the
// roads, the names, the marks, the player), all of preset 0x19: blended,
// without depth. The colours are the texture's x 1.302 (0x5de330: an own
// ambient colour x 1.302).
//
// Not here: the objectives' marks ([0x8ac3f4], types 3..5 with their cones
// 0x53f210), which no actor of Take A Ride asks for, the second police group
// (type 4).
//
// The pause (section 147) shows the same map over the whole screen: its
// place, shape, height, the land's alpha and its camera (entry 1; the
// player's mark is entry 0) are a View, blended by 0x53c1c0 while the game's
// picture shrinks into the map's corner.
#include <d3d9.h>
#include <string>
#include <vector>
class MdpcPackage;

class MiniMap
{
public:
    ~MiniMap() { Release(); }
    // map: the package of OVERLAYS\<city>.MAP, kept by the level's loader;
    // city: 0 Miami, 1 Nice, 2 Istanbul (the bounds of the player's place).
    bool Load(IDirect3DDevice9* device, const std::string& gameDir, const MdpcPackage* map, int city);
    void Release();

    // A police unit (0x43a4f0): in a car, or on foot (half transparent).
    struct Mark { float x, z, heading; bool onFoot; };
    // One world tick (0x539ec0): the player's place and heading, whether a
    // car is after him (entry +0x33) and whether somebody is wanted
    // (police +0x1350: the units flash).
    void Tick(const float pos[3], float heading, bool chased, bool wanted, const std::vector<Mark>& marks);
    // fraction: of a tick, since the last. After the scene, like the HUD's
    // bars; the caller's state caches must forget.
    void Draw(IDirect3DDevice9* device, float fraction);

    // The pause: what 0x53ad70 (the place, +0xc..+0x18, the shape +0x1c,
    // the height +0x20, the land's alpha +0x204) and 0x53dee0 (the camera's
    // entry: a place in the world and a heading) set.
    struct View { float x, y, w, h, aspect, height, land, atX, atZ, heading; };
    View Corner() const;       // its own, over the player as last ticked
    View Full(float aspect) const;  // the whole screen (0x53bee0)
    void Clamp(View& v) const;  // 0x53f130: inside the city's bounds
    static View Blend(const View& a, const View& b, float f);  // 0x53c510, 0x53c5c0
    // The frame shown when the pause began: the back buffer, scaled into a
    // 256 x 256 texture (0x5e0770).
    bool TakePicture(IDirect3DDevice9* device);
    void DropPicture();  // also before a device reset
    // The map with the picture in a rectangle x, y, w, h under it (a copy of
    // texture type 0x21) and over it (type 0x30) with the alpha `over`.
    void DrawPaused(IDirect3DDevice9* device, const View& v, const float picture[4], float over);
    std::string report;

private:
    struct Item { int model; float x, y, angle, alpha; };
    void Flash();
    void States(IDirect3DDevice9* device);        // the models'
    void SpriteStates(IDirect3DDevice9* device);  // the sprites'
    void DrawModels(IDirect3DDevice9* device, const View& v, const D3DVIEWPORT9& vp);
    void DrawFrame(IDirect3DDevice9* device, const D3DVIEWPORT9& vp);

    const MdpcPackage* map_ = nullptr;
    int city_ = 0;
    std::vector<IDirect3DVertexBuffer9*> vbs_;
    IDirect3DIndexBuffer9* ib_ = nullptr;
    std::vector<IDirect3DTexture9*> textures_;
    IDirect3DTexture9 *frame_ = nullptr, *white_ = nullptr;
    IDirect3DTexture9* picture_ = nullptr;
    float x_ = 0, y_ = 0, w_ = 0, h_ = 0;   // +0xc..+0x18, fractions of the screen
    bool started_ = false;
    float at_[2] = {};                      // +0x41c / +0x424
    float heading_ = 0, before_ = 0;        // +0x42c, +0x22c
    std::vector<Mark> marks_;               // +0x258, at most 16
    bool wanted_ = false;
    unsigned counter_ = 0;                  // +0x238
    int fade_ = 0;                          // +0x23c
    bool chased_ = false, chasedBefore_ = false;  // +0x240, +0x241
    float flash_[4] = {};                   // +0x244
};
