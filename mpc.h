// Missions\MissionNN.mpc: the mission script (section 132), as Driv3r.exe
// reads it. The script engine (running the nodes) is not here yet: this is
// the file, its actors, nodes, properties and wires.
//
// Loading (0x4630e0 reads the file, then 0x45b4b0 / 0x45b390 / 0x45b290 /
// 0x45b320 visit the chunk tree and hand each chunk to a manager made by the
// first creator table (0x5867f0, 0x45b7f0; kept at 0x8ac230 + id * 4); the
// managers keep pointers into the loaded file and read it in place):
//   CHNK { CHNK { EM__: CHNK { GEBI, JNR!, SCND, ATRD, EMOB (0x72),
//                              EMPR, LELD } } , EMMS }
//   LELD: CHNK { LESC (0x28), LESB (0x33), LEAC: CHNK { LEAD (0x30),
//                LEPR (0x31) }, LENC: CHNK { LEND (0x2f), LEPR (0x2b) },
//                LEAS (no manager: ignored), LEWC (0x2a), LECO (0x2c) }
// LESC  u32 n, u32 offset[n] (from the chunk; 0x59ecd0 relocates them):
//       the strings (names of actors, nodes and properties).
// LESB  u32 n, u32 bank[n]: the sound banks (0x59f370 registers each one
//       with [0x8ac2ac]).
// LEAD  u32 n, n x 16 bytes {u8 type, u8, s16 name, u32[3]}; 0x59c340 makes
//       one actor per record, its class from the type (0x59c4c0, from the
//       second creator table 0x586730).
// LEND  u32 n, n x 12 bytes {u8 type, u8, s16 name, u32[2]}; 0x59ca70 makes
//       one node per record (0x59cb70; class from the type by 0x59cbe0).
// LEPR  u32 owners (= actors or nodes), per owner: u32 n, n x property
//       {u8 type, u8, s16 name (LESC), u32 size, data[size]}, each padded to
//       4 bytes (0x59e7b0). A property is found by its name (0x59e7f0, the
//       locale's case-insensitive compare 0x5f1e3e). Types seen in the
//       getters: 1 a counter (LECO index, 0x59eb20), 7 an actor (0x59eb60),
//       0x13 a wire collection (LEWC index, 0x59eae0), 0x15 / 0x16 data.
// LEWC  u32 n (one per node), per node: u32 n, n x wire {u8 kind, u8 the
//       target's node type, u16 target node} (0x59f1c0).
// LECO  u32 n, n x {u16 value, u16 (zeroed at load, 0x59f250)}.
// EMOB  (manager 0x72 = [0x8ac3f8], vtable 0x7813b8, section 135): the
//       actors' objects. An actor's Init registers it there at the slot its
//       record's +4 gives (0x470560 -> vtbl+8 0x45bfc0); 0x45bfe0 then walks
//       the stream in slot order: u32 count, per slot (4-aligned) u32 id ->
//       class (0x45bea0: 1 0xcb, 2 0xca, 3 0xc8, 4 0xcc, 5 0xc7, 6 0xd2,
//       7 0xc9, 8 0xcd, 9 0xce, 10 0xcf, 11 0xd0, 12 0xd1); ids 1, 2, 4, 5
//       first make a class 0xde object, which reads a block (0x46b730: u32
//       h, size h & 0xffff, data aligned to h >> 24); then the actor's own
//       vtbl+0xc makes the object and reads the rest. Traced: id 3 (an area
//       actor's circle, 0x4744a0: {u32 flag, x, z, radius}) and id 4 (the
//       block alone, 0x47aff0). The other readers were not traced: their
//       sizes are measured (6 24, 7 52, 8 24, 9 32, 10 20, 11 12, 12 24,
//       after the block 1 +16, 2 +20), which walks 126 of the 132 files to
//       their end (not Mission49, 82, 104 and the three templates).
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct MissionScript
{
    struct Property
    {
        uint8_t type = 0;
        std::string name;
        std::vector<uint8_t> data;
        int Int() const;  // the first 4 bytes (0 if fewer)
        float Float() const;
    };
    struct Wire { uint8_t kind, targetType; uint16_t target; };
    struct Actor { uint8_t type; std::string name; std::vector<Property> props; uint32_t slot = 0; int object = -1; };
    // An actor's object in EMOB: its id and its data (for ids 1, 2, 4, 5 the
    // block, then what follows it).
    struct Object { uint32_t id = 0; std::vector<uint8_t> data; };
    struct Node { uint8_t type; std::string name; std::vector<Property> props; std::vector<Wire> wires; };

    std::vector<std::string> strings;
    std::vector<uint32_t> soundBanks;
    std::vector<Actor> actors;
    std::vector<Node> nodes;
    std::vector<uint16_t> counters;
    std::vector<Object> objects;  // in slot order
    std::string objectsError;     // where the EMOB walk stopped (empty: all read)

    bool Load(const std::vector<uint8_t>& file);
    const std::string& Error() const { return error_; }
    static const Property* Find(const std::vector<Property>& props, const char* name);
    size_t Wires() const;

private:
    std::string error_;
};

// The script engine (section 133): the nodes' activation and the wires, the
// active list and its update, and the node types ported so far: 1 the start,
// 8 the relay, 6 the mission's failure, 0x13 the character watch (kinds 1
// to 9 and 12: every one the missions use, section 142), 3 the timer, 0xb the frame delay, 0x18 the message (section 134),
// 0xc the area (section 135), 0x68 the traffic's setting (section 141),
// 0x76 the music (section 143).
// Every other type is activated (and logged) but does nothing.
//
// Node base (0x4878c0 / 0x487940 / 0x59c300; +8 active): turning a node on
// queues it on the active list (the queue [0x8ac2e8], vtbl+8(0, node);
// flushed by vtbl+4 0x59bee0 into the list [0x8ac2d4]: 0 add 0x59e4c0 as
// {counter 0, period 1}, 1 remove 0x59e420); off queues its removal.
// The update 0x45c550 (1/120 s): flush, run the list (0x59e520: counter + 1;
// at the period an active node runs, vtbl+4, which returns the next
// period), flush; then the mission's result (below).
// Wires (sent with the node's pWireCollection): on true 0x59efa0 (kinds 1
// and 5 on, 2 and 6 off) and 0x59f0b0 (11 on, 12 off); on false 0x59f030
// (3 and 5 on, 4 and 6 off) and 0x59f120 (11 off, 12 on). On = the target's
// vtbl+0xc, off = vtbl+0x10, called at once.
// Mission result (vtable 0x7813cc): +0x20 0x45c770 (result 1 fail / 2
// complete, message, delay) posts "fail" / "complete" at once; the update
// then empties the active list (0x45c7f0) and counts the delay down by
// 1/120 s; at 0 it posts "MissionEnd" (-> state 0xBB, 0x551a25).
// The timed messages ([0x8ac2c8], vtable 0x7824c8, creator 0x4717e0): a
// queue of up to 5 {message, timer, priority} (+0x80 list, newest first;
// add vtbl+0x14 0x4713b0: when full the newest goes first; remove vtbl+0x18
// 0x4714b0: every entry of that message) and the headline (vtbl+0x1c
// 0x471500: +0x88 message, +0x8c timer). The update (vtbl+8 0x471340, from
// 0x45c550): the headline's timer and the oldest entry's - 1/120 s; the
// oldest goes at 0. The draw (the +4 sub-object's vtbl+4, 0x471520): the
// headline while its timer > 0 and the oldest entry, each faded in its last
// 0.5 s (alpha 2 t).
struct ScriptMessages
{
    struct Entry { int message; float timer; int priority; };
    std::vector<Entry> queue;  // newest first
    int headline = -1;
    float headlineTime = 0;
    void Add(int message, float timer, int priority);
    void Remove(int message);
    void Headline(int message, float timer) { headline = message, headlineTime = timer; }
    void Update();
};

class ScriptEngine
{
public:
    ScriptMessages messages;
    // The watch's question to the game: -1 cannot tell (no such actor or
    // kind), 0 false, 1 true. object: the vehicle's actor (pObject; kinds 4
    // and 6 to 8), -1 any.
    std::function<int(int actor, int kind, float value, int object)> watch;
    // Kinds 4 and 6 to 8 (0x487a60). seat: the state of the character's
    // brain (object +0x68, class 0x4d6640; its state object +0x48, vtbl+8):
    // 1 on foot, 4 in the driver's seat, 5 a passenger's, 0 getting in (2 / 3
    // once he is in the way of it), 6 getting out; -1 not in the world.
    // vehicle: the actor of the one he sits in, -1 none of the mission's.
    static bool WatchSeat(int kind, int object, int seat, int vehicle);
    // 0x45c770: result 1 fail, 2 complete.
    std::function<void(int result, int message, float delay)> onResult;
    // An actor's place (its interface 6, vtbl+4); false: unknown here.
    std::function<bool(int actor, float pos[3])> position;
    // An actor turned on / off (its vtbl+0x10 / +0x14); false: not ported
    // for that actor.
    std::function<bool(int actor, bool on)> activity;
    // Section 137, type 0x81 (vtable 0x783f24, On 0x485480): a thing
    // to be found: 0 pItem 100..109 (the mission's hidden characters), 1
    // pItem 1..15 (vehicles), 2 pWeapon 1..9 (guns). set: found now
    // (pAction bit 0; not for guns); else is it found? 0 / 1, -1 unknown.
    std::function<int(int kind, int number, bool set)> found;
    // Section 141, type 0x68 (class 0xed, vtable 0x784144, On 0x488730):
    // the traffic from now on. clear: the cars there are go first
    // (0x415af0); moving, parked: how many are kept (0..12; the traffic
    // manager's +0xa0, +0xa4); in, out: the radii at which cars and the
    // mission's things appear and go (0x47e770), 0 as they are.
    struct TrafficSetting { bool clear; int moving, parked; float in, out; };
    std::function<bool(const TrafficSetting& s)> traffic;
    // Section 143, type 0x76 (class 0xe1, vtable 0x7844b8, On 0x48adc0): the
    // music from now on: pMusicType 1 the usual, 2 the chase's, 3 a
    // cutscene's, anything else none (0x4abd90, ridemusic.h).
    std::function<void(int type)> music;
    // Section 151, type 0xe (vtable 0x783fa0, On 0x486130): a camera on an
    // actor. type 13 the thrill camera (scriptcamera.h). It stays when the
    // node goes off; the scene's end takes it away. False: not ported.
    struct CameraShot { int actor, type; float zoom, blur, speed; };
    std::function<bool(const CameraShot& c)> camera;
    // Type 0x64 (vtable 0x784444, On 0x48a710, Off 0x48a970): a scene begins
    // or ends: "igcs_enter" (black bars, the HUD hidden), no controls. empty:
    // the streets are cleared (pDisableCivs).
    std::function<void(bool on, bool empty)> scene;
    // Type 0x87 (vtable 0x784524, On 0x48baf0): the parts of the HUD shown
    // from now on (pElements, 0 none; 0x20 the map).
    std::function<void(int elements)> hud;
    void (*log)(const char*, ...) = nullptr;

    // An area actor's distance to a point (its object's interface 0xe,
    // vtbl+0xc): <= 0 inside. False: the actor has no area object.
    //   id 3, class 0xc8 (0x4745c0): a circle round (x, 0, z), radius
    //   pRadius if not 0, else the stream's, and 2 under 0.3 (0x474650);
    //   sqrt(dx^2 + dz^2 + 1) - radius (the vector's w of 1 is summed); flag
    //   != 0: 0 (inside).
    //   id 4, class 0xcc (0x47b630) on the block D: D+0x30 the kind; D+0x10
    //   size, D+0x1c yaw, D+0x20 place (0x47aa00; the bottom's centre).
    //   Kind 0, a cylinder: sqrt(dx^2 + dz^2 + 1) - D+0x10, and 1 when inside
    //   it but below the place or above it + D+0x14. Kind 1, a box: the point
    //   in the box's frame (turned by the yaw, from the centre place + half
    //   the height) against half sizes (sx / 2, sy, sz / 2; sy not halved):
    //   0 inside, else the length of the excess. Other kinds: 0.
    //   pAttachTo (the area following another actor) is not ported; every
    //   area of Mission77 has none.
    bool AreaDistance(int areaActor, const float p[3], float& d) const;

    void Start(const MissionScript* script);  // 0x47e4b2: node 0 on
    // One update; true when "MissionEnd" is due (once).
    bool Tick();
    int Result() const { return result_; }
    // 0x45c690 (mission vtbl+0x1c): the result's message while the level
    // has not ended (-1: none).
    int ResultMessage() const { return result_ && !ended_ ? message_ : -1; }
    size_t Active() const { return run_.size(); }

private:
    struct State
    {
        bool active = false, state = false, evaluating = false;
        int first = 0;  // watch +0x24: 1 starts once (then 2), 0 every time
        int kind = 0, actor = -1, object = -1, flags = 0;
        float value = 1;
        // type 3 (Init 0x48d080): +0x18 pInterval, +0x1c the start
        float interval = 0, since = 0;
        // type 0xb (Init 0x488cb0): +0x10 pFrameDelay, +0x14.. 5 slots
        // (-1 free), +0x28.. their sense, +0x30 0 / 1 once (used) / 2 always
        int delay = 0, slot[5] = { -1, -1, -1, -1, -1 }, mode = 0;
        bool sense[5] = {};
        // type 0xc (Init 0x4850f0): +0x14 pArea, +0x18 pActor, +0x28 0 off /
        // 1 inside / 2 outside / 3 unset, +0x24 ticks to the next test, pFlags
        // +0xc bit 4 (fire true when inside on activation), +0xd bit 8 (false
        // when outside), +0xe bit 1 (off after firing)
        int area = -1, where = 3, wait = 0;
        // type 0x65 (Init 0x484860): +0xc pActor, +0x10 pActivity == 1
        // (default 1), +0x14 0 unset / 1 again and again (pFlags bit 2) /
        // 2 once / 3 used
        bool activate = true;
        int uses = 0;
        // type 0x68 (Init 0x488670): +0x10 pDensity (7), +0x14
        // pParkedCarDensity (1), +0x18 pAttractorParkedCarDensity (not
        // ported: no such cars here), +0x1c pPingInRadius (-1), +0x20
        // pPingOutRadius (-1); pFlags (2): +0xc bit 2 (every time, else
        // once: +0xd used), +0xe bit 0x10000 (the cars there are go)
        int density = 7, parked = 1;
        float in = -1, out = -1;
        bool again = true, used = false, clear = false;
        bool fireIn = false, fireOut = false, offAfter = false;
        // type 0xe (Init 0x485fa0): +0x34 pDuration in ticks, +0x30 those
        // passed; +0x2c is used, flags +0x18
        int duration = 0, passed = 0;
        // type 0x18 (Init 0x489c80): +0x20 pMessage, +0x1c pPriority, +0x14
        // pTimer, +0x18 pFlags bit 0x10000 (the headline)
        int message = -1, priority = 0;
        float timer = 0;
        bool headline = false;
    };
    struct Entry { int counter, period, node; };
    const MissionScript* script_ = nullptr;
    std::vector<State> nodes_;
    std::vector<Entry> run_;
    std::vector<std::pair<int, int>> queue_;  // (0 add / 1 remove, node)
    std::vector<bool> loggedType_;
    int result_ = 0, events_ = 0, message_ = -1, ticks_ = 0;
    bool resultNew_ = false, ended_ = false;
    float delay_ = 0;

    void On(int i);
    void Off(int i);
    int Run(int i);  // vtbl+4: ticks to the next run
    void Fire(int i, bool value);
    void FireStart(int i, bool value);
    void Delay(int i, bool value);
    void Deactivate(int i);
    int AreaTest(int i);
    void Outcome(int i, bool value);  // the watch's 0x487df0 / 0x487e50
    void Flush();
    void Event(const char* fmt, ...);
};
