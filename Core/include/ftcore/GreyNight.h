#pragma once

// A grey map at night (looks.json worlds.<id>.grey_night): the made light a grey build has none of, laid over its boxes by
// class when a look that carries the block is on. It reads only what a built grey map keeps of a box: its class (the
// MI_Grey_<class> tint it wears, Greybox.h) and its pose and size (the instance's transform). A box's kind and id are not
// in the map, so the pieces go by class.
//
//   windows: lit cells on the upright faces of boxes of the named classes, on a grid, a hashed share of them lit
//   lamps:   glowing dots in rows along boxes of the named classes, at a height over their tops
//   edges:   glowing strips round the tops of boxes of the named classes
//   sky:     night: the height fogs' volumetric emissive (rgb) and density; overcast: their volumetric albedo (rgb)
//   water:   the colour and roughness of the boxes wearing the water tint, and with "sea": 1 of the sea plane too (the
//            plane and its far skirt wearing MI_Massing_Sea); "sea" is 0 or 1, 0 when left out
//
// looks.json, in a world's entry (every key but the sub-blocks' "classes" is a number; "about" is a note anywhere):
//   "grey_night": {
//     "windows": { "classes": ["building", "landmark"], "cellW": 1.5, "cellH": 3.2, "pitchW": 4.0, "pitchH": 3.5,
//                  "litShare": 0.35, "r": 0.85, "g": 0.9, "b": 1.0, "nits": 30 },
//     "lamps":   { "classes": ["route"], "pitchM": 20, "dotM": 0.6, "heightM": 5, "r": 0.9, "g": 0.93, "b": 1.0, "nits": 200 },
//     "edges":   { "classes": ["enterable"], "widthM": 0.15, "r": 0.8, "g": 0.86, "b": 1.0, "nits": 15 },
//     "sky":     { "night": { "fogR": 0.55, "fogG": 0.58, "fogB": 0.64, "fogDensity": 0.03 } },
//     "water":   { "r": 0.22, "g": 0.24, "b": 0.27, "roughness": 0.05 } }
// A sub-block that is present is on; one left out is off. A key a sub-block leaves out keeps the default below. Nits are
// cd/m2 at the scene's exposure. An unknown key is a warning; a value that isn't a number or is out of range, a class
// name that isn't one, a cell larger than its pitch, or a block with no sub-block is an error, and the table is refused.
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

// "ground", "building", "landmark", "enterable", "route", "skiff", "water"; false for any other.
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

} // namespace ftcore
