#pragma once

// A grey map at night (looks.json worlds.<id>.grey_night): the made light a grey build has none of, laid over its boxes by
// class when a look that carries the block is on. It reads only what a built grey map keeps of a box: its class (the
// MI_Grey_<class> tint it wears, Greybox.h) and its pose and size (the instance's transform). A box's kind and id are not
// in the map, so the pieces go by class.
//
//   windows: lit cells on the upright faces of boxes of the named classes, on a grid, a hashed share of them lit
//   lamps:   glowing dots in rows along boxes of the named classes, at a height over their tops; with spotCandela, an
//            unshadowed spot under each dot pointing down, and a flat glowing pool on the ground under it (below)
//   edges:   glowing strips round the tops of boxes of the named classes
//   sky:     night: the height fogs' volumetric emissive (rgb) and density; overcast: their volumetric albedo (rgb)
//   water:   the colour and roughness of the boxes wearing the water tint, and with "sea": 1 of the sea plane too (the
//            plane and its far skirt wearing MI_Massing_Sea); "sea" is 0 or 1, 0 when left out
//
// looks.json, in a world's entry (every key but the sub-blocks' "classes" is a number; "about" is a note anywhere):
//   "grey_night": {
//     "windows": { "classes": ["building", "landmark"], "cellW": 1.5, "cellH": 3.2, "pitchW": 4.0, "pitchH": 3.5,
//                  "litShare": 0.35, "r": 0.85, "g": 0.9, "b": 1.0, "nits": 30 },
//     "lamps":   { "classes": ["route"], "pitchM": 20, "dotM": 0.6, "heightM": 5, "r": 0.9, "g": 0.93, "b": 1.0, "nits": 200,
//                  "spotCandela": 40, "poolNits": 0.4 },
//     "edges":   { "classes": ["enterable"], "widthM": 0.15, "r": 0.8, "g": 0.86, "b": 1.0, "nits": 15 },
//     "sky":     { "night": { "fogR": 0.55, "fogG": 0.58, "fogB": 0.64, "fogDensity": 0.03 } },
//     "water":   { "r": 0.22, "g": 0.24, "b": 0.27, "roughness": 0.05 } }
// A sub-block that is present is on; one left out is off. A key a sub-block leaves out keeps the default below. Nits are
// cd/m2 at the scene's exposure. An unknown key is a warning; a value that isn't a number or is out of range, a class
// name that isn't one, a cell larger than its pitch, or a block with no sub-block is an error, and the table is refused.
//
// A lamp's light (all in the lamps sub-block, all off by default, so a block that leaves them out lays only the dots):
//   spotCandela > 0: a spot under each kept dot, pointing down, cones spotInnerDeg / spotOuterDeg, reach spotRadiusM,
//     drawn to spotDrawM from the eye and faded over the last spotFadeM (the engine's own light fade), in the lamps'
//     rgb, unshadowed. Its pool is where the outer cone meets the ground heightM below, cut by the reach:
//     min(heightM tan(outer), sqrt(spotRadiusM^2 - heightM^2)). A flat disc of that radius glows poolNits on the
//     ground and fades in over the same spotFadeM as the spot fades out, so the ground past spotDrawM keeps its pool.
//   spotCandela 0: no spot; a disc of radius poolM (0: none) glows poolNits at every distance.
//   The leak rule (greyLampLight): a pool keeps clearM from the nearest room (greyIsRoom, Greybox.h; not a climbed piece) whose height reaches the light's
//     (greyLampClearance). A pool cut short narrows the spot's outer cone to it (the inner narrows with it when the
//     outer falls below it); a pool cut under minPoolM loses its spot and keeps its disc, at full. A share deadShare of
//     the kept lamps, hashed from each dot's place, is dead: its disc is off and its spot laid at 0; its dot dark.
//
// The layout runs in a box's own frame, in metres, about its centre: x and y across, z up, half sizes hx, hy, hz. A
// piece is a centre and a size along the box's axes; the caller turns it by the box's pose. Nothing here allocates but
// the out vectors, which the caller reserves or fills once when the look goes on.

#include "ftcore/Api.h"
#include "ftcore/Greybox.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

class JsonValue;

struct GreyNightRgb {
    float r = 1.f, g = 1.f, b = 1.f;
    bool operator==(const GreyNightRgb&) const = default;
};

struct GreyNight {
    struct Windows {
        bool on = false;
        unsigned classes = 0; // bits: 1 << GreyClass
        float cellW = 1.5f, cellH = 3.2f;   // a lit cell's width and height (m)
        float pitchW = 4.f, pitchH = 3.5f;  // the grid's step across and up (m)
        float litShare = 0.35f;             // the share of cells lit
        float depthM = 0.04f;               // a cell's depth, standing off its face
        GreyNightRgb rgb{0.85f, 0.9f, 1.f};
        float nits = 30.f;
        bool operator==(const Windows&) const = default;
    };
    struct Lamps {
        bool on = false;
        unsigned classes = 0;
        float pitchM = 20.f;       // between lamps along the box's long side (its x with alongX)
        float dotM = 0.6f;         // a dot's diameter
        float heightM = 5.f;       // a dot's centre over the box's top
        float insetM = 0.5f;       // a row's distance in from the long side
        float twoRowsFromM = 6.f;  // a box this wide or wider has a row along each long side; a narrower one, one row down the middle
        GreyNightRgb rgb{0.9f, 0.93f, 1.f};
        float nits = 200.f;
        float alongX = 0.f;        // 1: the rows run along the box's own x (its heading), whichever side is longer; 0: along the long side
        float minGapM = 0.f;       // a dot within this of one already laid (world space, in box order) is dropped; 0 drops none
        float spotCandela = 0.f;   // a spot's intensity (cd); 0 lays no spot
        float spotInnerDeg = 30.f; // the spot's inner and outer cone half angles (deg), inner <= outer
        float spotOuterDeg = 55.f;
        float spotRadiusM = 7.f;   // the spot's reach (its attenuation radius); more than heightM
        float spotDrawM = 80.f;    // the spot's draw distance from the eye (m); 0 draws it at every distance, with no disc under it
        float spotFadeM = 10.f;    // over the last this of spotDrawM the spot fades out and its pool fades in; <= spotDrawM
        float spotFogScatter = 1.f; // the spot's share of volumetric fog scattering (the engine's default 1)
        float poolM = 0.f;         // the disc's radius where no spot is laid (spotCandela 0); 0 lays none
        float poolNits = 0.f;      // the disc's glow (cd/m2); 0 lays no disc
        float clearM = 0.5f;       // a pool keeps this clear of the nearest room
        float minPoolM = 2.f;      // a spot whose pool is cut under this radius is not laid; its disc is kept
        float deadShare = 0.f;     // the share of kept lamps that are dead (disc off, spot at 0, dot dark)
        bool operator==(const Lamps&) const = default;
    };
    struct Edges {
        bool on = false;
        unsigned classes = 0;
        float widthM = 0.15f; // a strip's width on the top
        float thickM = 0.03f; // a strip's height over the top
        GreyNightRgb rgb{0.8f, 0.86f, 1.f};
        float nits = 15.f;
        bool operator==(const Edges&) const = default;
    };
    struct SkyNight {
        bool on = false;
        GreyNightRgb fog{0.55f, 0.58f, 0.64f}; // the height fog's volumetric fog emissive (its glow), cd/m2
        float fogDensity = -1.f;               // the height fog's density; below 0 keeps the look's
        bool operator==(const SkyNight&) const = default;
    };
    struct SkyOvercast {
        bool on = false;
        GreyNightRgb flat{0.62f, 0.64f, 0.68f}; // the tint on the sky's light in the height fog (a colour scale, 1 = as is)
        bool operator==(const SkyOvercast&) const = default;
    };
    struct Water {
        bool on = false;
        GreyNightRgb rgb{0.22f, 0.24f, 0.27f};
        float roughness = 0.05f;
        float sea = 0.f; // 1: the sea plane takes the same colour and roughness; 0: the water class only
        bool operator==(const Water&) const = default;
    };
    bool on = false; // the block is present (then at least one sub-block is on)
    Windows windows;
    Lamps lamps;
    Edges edges;
    SkyNight skyNight;
    SkyOvercast skyOvercast;
    Water water;
    bool operator==(const GreyNight&) const = default;
};

// A night piece: its centre in the box's frame and its size along the box's axes (m).
struct GreyNightPiece {
    float x, y, z;
    float sx, sy, sz;
};

// "ground", "building", "landmark", "enterable", "route", "skiff", "water", "skyline"; false for any other.
FTCORE_API bool greyClassFromName(std::string_view name, GreyClass& out);
FTCORE_API std::string_view greyClassName(GreyClass cls);
inline bool greyNightTakes(unsigned classes, GreyClass cls) {
    return cls != GreyClass::Skip && (classes & (1u << static_cast<unsigned>(cls))) != 0;
}

// Reads a grey_night block at `path` (for the messages) into `out`. Errors and warnings are appended; false on an error.
FTCORE_API bool parseGreyNight(const JsonValue& block, const std::string& path, GreyNight& out,
                               std::vector<std::string>& errors, std::vector<std::string>* warnings);

// A box's seed from its centre (world metres, to 0.1 m), so its lit cells are the same each time the look goes on.
FTCORE_API std::uint32_t greyNightSeed(double x, double y, double z);

// Every window cell on the box's four upright faces, lit or not.
FTCORE_API int greyNightWindowCells(const GreyNight::Windows& w, float hx, float hy, float hz);
// Appends the box's lit window cells; returns how many.
FTCORE_API int greyNightWindows(const GreyNight::Windows& w, float hx, float hy, float hz, std::uint32_t seed,
                                std::vector<GreyNightPiece>& out);
// Appends the box's lamp dots; returns how many.
FTCORE_API int greyNightLamps(const GreyNight::Lamps& l, float hx, float hy, float hz, std::vector<GreyNightPiece>& out);
// Of dots at centres xyz (x, y, z triples in world metres, in laying order), which to keep when a dot within minGapM
// of one already kept is dropped: keep[i] is 1 to keep dot i. minGapM 0 or less keeps every dot. Returns how many
// are dropped. Each dot is checked against every kept one before it, once, when the pieces are laid.
FTCORE_API int greyNightDropNear(const std::vector<float>& xyz, float minGapM, std::vector<unsigned char>& keep);
// Appends the strips round the box's top (none when the box is narrower than two strips); returns how many.
FTCORE_API int greyNightEdges(const GreyNight::Edges& e, float hx, float hy, float hz, std::vector<GreyNightPiece>& out);

// A kept lamp's light. On: the spot as set. Narrowed: its outer cone (and the inner with it, where the outer falls
// below it) cut so its pool keeps clear of a room. Off: no spot, its pool cut under minPoolM (or, with no
// spots set, never). Dead: disc off, spot laid at 0.
enum class GreyLampState : std::uint8_t { On, Narrowed, Off, Dead };
struct GreyLampLight {
    GreyLampState state = GreyLampState::On;
    bool spot = false;          // a spot is laid (at 0 when dead)
    float candela = 0.f;        // its intensity
    float innerDeg = 0.f, outerDeg = 0.f;
    float poolM = 0.f;          // the disc's radius; 0 lays none
    bool poolFades = false;     // the disc fades in as a lit spot over it fades out; else it glows at every distance
};
// A box seen from above for the leak rule: its centre and half sizes (world metres), its heading (deg, about z) and
// the height it spans (z0 <= z1). A tilted box is taken by its heading alone, its half sizes unprojected (a little
// wider than its plan, so a lamp beside it narrows a little sooner).
struct GreyFootprint {
    float x, y, hx, hy, yawDeg, z0, z1;
};

// The radius of a spot's pool on ground heightM below it: min(heightM tan(outer), sqrt(radiusM^2 - heightM^2)); 0
// where the reach doesn't get down to the ground.
FTCORE_API float greyLampGroundRadius(float heightM, float outerDeg, float radiusM);
// The plan distance from a lamp at (x, y), zLamp up, to the nearest of `boxes` spanning any height in
// [zLamp - reachM, zLamp] (0 when it stands over one); `nearest` gets that box's index, or -1 and FLT_MAX when none.
FTCORE_API float greyLampClearance(float x, float y, float zLamp, float reachM, const std::vector<GreyFootprint>& boxes,
                                   int* nearest = nullptr);
// Whether the lamp with this seed (greyNightSeed of its dot's centre) is dead, by the hashed share deadShare.
FTCORE_API bool greyLampDead(const GreyNight::Lamps& l, std::uint32_t seed);
// A kept lamp's light from its clearance (greyLampClearance) and whether it is dead.
FTCORE_API GreyLampLight greyLampLight(const GreyNight::Lamps& l, float clearanceM, bool dead);

// A disc's fall-off: the glow over its ground follows a downward spot's own ground profile, normalised to 1 at the
// disc's centre, so the disc's centre stays at poolNits and only its shape changes. At plan distance r (m) under a lamp
// heightM up, with d = sqrt(heightM^2 + r^2) and cos t = heightM / d, it is the product of the engine's terms:
//   incidence and distance, cos t / d^2, normalised: (heightM / d)^3;
//   the range window, Square(saturate(1 - Square(d^2 / reachM^2))), over its value at r = 0 (no window when reachM <= 0;
//   0 everywhere when the reach does not get down to the ground);
//   the cone, Square(saturate((cos t - cosOuter) / (cosInner - cosOuter))) (with cosInner <= cosOuter: 1 inside the
//   outer cone, 0 on it and past it).
// No allocation.
FTCORE_API float greyPoolFallOff(float heightM, float r, float reachM, float cosInner, float cosOuter);

// The cone and reach a lamp's disc falls off by (greyPoolFallOff), laid per disc. Every disc falls to 0 at its own
// radius (light.poolM): a lit spot by its own cone and reach (a narrowed one's outer cone meets its cut radius; where
// its inner cone would reach the outer, the inner keeps the look's inner-to-outer ratio); a disc with no spot over it
// (spotCandela 0, or Off) by an outer cone whose edge meets the disc's radius at the lamp's height, inner 0, no window.
// A disc of radius 0 (none laid) gets cosInner = cosOuter = 1: 0 everywhere.
struct GreyPoolCone {
    float cosInner = 1.f, cosOuter = 1.f;
    float reachM = 0.f; // the range window's radius; 0: none
};
FTCORE_API GreyPoolCone greyPoolCone(const GreyNight::Lamps& l, const GreyLampLight& light);

// The fall-off as HLSL for the pool's custom node, the same maths as greyPoolFallOff: given float H, R, Reach,
// CosInner and CosOuter in scope, it declares float FallOff. No test reads it; the still is its check, as for glassHlsl.
FTCORE_API const char* greyPoolFallOffHlsl();

} // namespace ftcore
