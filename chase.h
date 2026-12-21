#pragma once
// The pursuit's hex grid and path search (BOOT_TO_MENU.md section 119).
//
// The grid: one GEBR chunk per GEIR cell of the .d3c ({u32 index, f32 x,
// f32 z} = the cell's lowest corner, then 200 columns (x) of 0x4b bytes: 200
// rows (z) of 3 bits, row r at bits 3r: 0x42ca70). Cells are 2.4 units (0x78eb38);
// odd columns sit half a cell higher (0x42dab0 / 0x42db50). Values: 0
// blocked (buildings, walls), 1 open ground (roads too), 2 / 4 the two
// sides of an edge, 5 grass. The chase object [0x8ac31c] keeps two views
// of it (+0x29c, +0x350, 0x42c870 / 0x42d630: the 10 tiles near the
// player from [0x8ac350] vtbl+0x1c); here all tiles are kept.
//
// The search (0x42a920 sets it up, 0x42ad20 runs it): A* over (cell,
// class, heading sector 0..5); successors 0x42cbf0, step cost 0x42d030,
// estimate 0x42d3a0.
#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

// The car's block of other movers (+0x2d18, set as the grid's +0xac by
// 0x422810): its own speed (+0x10), width (+0x1c) and length (+0x20), and
// up to 11 boxes of 0x24 bytes from +0x24 (the count at +0x1b0).
struct ChaseObstacles
{
    struct Box
    {
        float x, z, vx, vz;  // +0, +4, +8, +0xc
        float width, length; // +0x1c, +0x20
    };
    float speed = 0, width = 2, length = 4.8f;
    std::vector<Box> boxes;
};

class ChaseGrid
{
public:
    static constexpr float kCell = 2.4f;        // 0x78eb38 (1 / 0x78eb3c)
    static constexpr float kBlocked = 999999.0f; // 0x78eccc
    void Clear();
    // A GEBR chunk (d: the .d3c, off / size: the chunk's data).
    bool Add(const std::vector<uint8_t>& d, size_t off, size_t size);
    size_t Tiles() const { return tiles_.size(); }
    // 0x42dab0: the cell of a point (column, row over the whole grid).
    void CellOf(float x, float z, int& col, int& row) const;
    // 0x42db50: the centre of a cell.
    void Centre(int col, int row, float& x, float& z) const;
    // The cell's 3 bits; -1 where no tile is.
    int Value(int col, int row) const;
    // 0x42d8e0: the heading's sector (heading = atan2(x, z) of the nose).
    static int Sector(float heading);
    // 0x42d030 (the grid's part): the cost of entering a cell for a mover
    // of class cls, 2.4, or kBlocked; next: the mover's class there.
    float Cost(int col, int row, int cls, int& next) const;
    // 0x42d030's first part: kBlocked inside a box, 2 within 1.2247 times
    // its squares, else 1; along: how far along the way the point is.
    static float Movers(const ChaseObstacles& o, float x, float z, float along);
    // The class a mover starts with in a cell (0x42ca70 with the mask 7:
    // 0x7e5d84 of the value, 5 -> 4; no tile: 1).
    int StartClass(int col, int row) const;
    // From a car (place, heading, speed) to a goal (place, heading,
    // speed): the path's cell centres (x, z pairs) from the first step on.
    // False when the search fails (no way within its 600 open nodes).
    bool Search(const float from[2], float heading, float speed, const float to[2], float toHeading, float toSpeed,
                std::vector<float>& path, int* expanded = nullptr, const ChaseObstacles* movers = nullptr,
                std::vector<int>* sectors = nullptr) const;
    // 0x42dbc0: a sector's way (x, z) = (sin, cos) of its heading.
    static void SectorWay(int sector, float& x, float& z);
    static float SectorHeading(int sector);

private:
    struct Tile
    {
        float x = 0, z = 0;
        std::vector<uint8_t> rows;  // 200 columns x 0x4b
    };
    std::vector<Tile> tiles_;
    std::map<std::pair<int, int>, size_t> at_;  // tile column / row (480 units) -> tile
};
