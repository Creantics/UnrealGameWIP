#pragma once

// A building's dress: the pieces a grey building box wears on its frontage (storey bands, wall panels round recessed
// openings, windows, shop fronts and their shutters, doors, a deep doorway, outside walkways, wall units, sign boxes)
// and on its roof (parapet, plant box, tank), from the box, its facts, the boxes round it and a rule set.
//
// - Facts (DressFacts) come from a table's own columns first, then from the key=value tokens of its note column
//   (parseDressNote), so a table never has to be rewritten to carry them.
// - The rules (DressRules) are data, read from JSON (parseDressRules) and refused out of range.
// - The frontage (dressFrontage) is each face's stretch that meets open ground, from footprint gaps, plus the part of
//   a party wall that shows above a lower neighbour's roof, when that band holds a window clear of the roof.
// - dressBox lays the pieces. An opening is never cut into the box: the wall is made of panels standing revealM proud
//   of the box's face round each opening, so the glass, set at the face, sits a reveal deep. Every piece is a box, so
//   each kind can be one instanced mesh.
// - dressLongestBlankRunM checks the result: the longest stretch of a frontage span with no opening, shutter, sign or
//   walkway, along a storey or up a bay.
//
// A piece's position is in the box's own frame: x and y along the box's local axes (the box turned by its rot about its
// centre), from its centre; z above the datum, as the box's z0 and z1. Plain C++20. Allocates: parseDressRules and
// dressFrontage (build time). dressBox appends to a vector the caller has reserved (dressPieceBound) and allocates
// nothing else.

#include "ftcore/Api.h"
#include "ftcore/MassingPlan.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

// ---- Facts ----

inline constexpr std::size_t kDressClassChars = 24;

// What a table says about a building box. Unset values keep their markers.
struct DressFacts {
    int floors = -1;                                // storeys above the ground; < 0 unset
    std::array<char, kDressClassChars> cls{};       // its class (a rule set's class name); "" unset
    int shop = -1;                                  // 1: shop fronts on its ground storey; 0: none; < 0 unset
    int door = -1;                                  // 1: it carries the deep doorway; 0: not; < 0 unset
    double groundZ = std::numeric_limits<double>::quiet_NaN(); // the ground at its foot, m; NaN unset (then z0)

    std::string_view clsName() const;
};

// Sets one fact from a key and its text: floors (an integer 1..200), class or cls (a name of 1..23 characters from
// a-z, A-Z, 0-9, '_' or '-'), shop and door (0 or 1), ground or ground_z (a finite number). A fact already set is kept
// unless `overwrite`. False for a key it doesn't know or a value it can't read (the fact is then left as it was).
// No allocation.
FTCORE_API bool dressFactSet(DressFacts& facts, std::string_view key, std::string_view value, bool overwrite);

// Reads a note's key=value tokens (split on spaces and tabs; tokens with no '=' are skipped) into the facts it doesn't
// already hold, so a table's own columns, set first, win. Returns the number of facts it set. No allocation.
FTCORE_API int parseDressNote(std::string_view note, DressFacts& facts);

// ---- Rules ----

enum class DressKind : std::uint8_t {
    WallPanel,   // wall round an opening (a pier, a sill panel, a head panel), standing proud of the face
    Plinth,      // a wall panel's foot, to plinthM over the ground
    Band,        // a storey band at a floor line
    Window,      // an upper storey's window: glass and frame at the face
    ShopFront,   // a shop bay's glass on the ground storey
    Shutter,     // the roll shutter's box over a shop front (its state says open or closed)
    Door,        // the ground storey's door where there is no shop
    HighWindow,  // a small high window on a ground storey with no shop
    DeepDoor,    // the deep doorway: a frame depthM deep
    WalkwaySlab, // an outside walkway's slab at an upper floor line
    WalkwayRail, // its rail
    Unit,        // a wall unit under a window
    Sign,        // a vertical sign box at a face's edge
    Parapet,     // a roof edge
    Plant,       // a roof plant box
    Tank,        // a roof tank
    Count
};
inline constexpr std::size_t kDressKinds = static_cast<std::size_t>(DressKind::Count);
FTCORE_API std::string_view dressKindName(DressKind kind);

// A class's own rules (the rest come from DressRules).
struct DressClassRule {
    std::string name;
    double bayM = 3.0;      // bay width on its faces (0 or less: the rule set's defaultBayM)
    bool walkways = false;  // outside walkways on its boxes of walkwayMinFloors or more
    int signsPerShop = 1;   // sign boxes on a shop box of this class (0..2)
    std::string wall;       // its wall surface's name ("" for the rule set's)
};

struct DressRules {
    double storeyM = 3.0;        // an upper storey (2.7..4.0)
    double shopStoreyM = 3.6;    // a shop's ground storey (2.7..4.5)
    double parapetM = 0.9;       // over the roof (0..2)
    double plinthM = 0.6;        // the wall's darker foot (0..2)
    double bandM = 0.15;         // a storey band's height (0..0.5)
    double defaultBayM = 3.0;    // a class with no rule of its own (1.5..6)
    double shortFaceM = 6.0;     // a span shorter than this takes shortBayM (0..20)
    double shortBayM = 2.0;      // (1.5..6)
    double windowWM = 1.2, windowHM = 1.5, sillM = 0.9; // (0.3..3, 0.3..3, 0..2)
    double narrowWindowWM = 0.8; // a window on a bay under 2.5 m (0.3..3)
    double revealM = 0.15;       // every opening's depth (0.05..1)
    std::array<double, 3> dayStates{0.40, 0.35, 0.25}; // clear, blind, curtain: shares summing to 1
    double nightLitShare = 0.35; // of a box's upper windows (0..1)
    double shopGlassM = 2.6;     // (1..4, under shopStoreyM)
    double shutterBoxM = 0.4;    // (0.1..1)
    double shutterDayOpen = 0.7; // share of shutters open by day (0..1)
    double shutterNightOpenLit = 0.5; // open and lit at night (0..1)
    double doorWM = 1.0, doorHM = 2.1;          // (0.6..3, 1.8..3)
    double highWindowWM = 0.8, highWindowHM = 0.6, highWindowSillM = 1.6; // (0.3..2, 0.3..2, 0.5..3)
    double deepDoorWM = 1.6, deepDoorHM = 2.4, deepDoorDepthM = 0.6;     // (0.6..4, 1.8..4, revealM..1.5)
    int walkwayMinFloors = 3;    // (1..60)
    double walkwayDepthM = 1.2, walkwayRailM = 1.1; // (0.5..3, 0.5..1.5)
    std::array<double, 3> unitSizeM{0.8, 0.3, 0.6}; // along, out, up (0.1..2 each)
    double unitShare = 0.5;      // of upper windows with a unit under (0..1)
    double signWM = 0.6, signDM = 0.3;          // (0.2..2, 0.1..1)
    double signMinHM = 2.5, signMaxHM = 4.0;    // (0.5..8, min <= max)
    int signFromStorey = 2;      // the storey (1 the ground) its foot stands on (1..20)
    double plantShare = 0.5, tankShare = 0.3;   // of boxes (0..1)
    double partyGapM = 0.3;      // a footprint gap under this meets a neighbour (0..2)
    std::vector<DressClassRule> classes;
    std::array<std::string, kDressKinds> meshByKind; // a mesh name per kind ("" for the build's plain box)
    std::string wall;            // the wall surface's name

    // The class rule with this name, or nullptr.
    FTCORE_API const DressClassRule* classRule(std::string_view name) const;
};

// Reads a rule set from JSON. It starts from the defaults (never from what `out` held), and every key is optional and
// keeps its default when absent, so the result is the same in any key order (a class with no bayM takes bays.defaultM
// wherever "bays" stands). Refused: a key the reader doesn't know ("_" keys and "about" are notes, skipped), a value out
// of its range, a share set that doesn't sum to 1 within 1e-4, and anything that doesn't fit:
// - the window (sillM + hM, 0.2 m over) in storeyM; window.wM on a 2.5 m bay, and window.narrowWM on 2/3 of
//   bays.shortM, of bays.defaultM and of every class's bayM, each with 0.2 m of wall each side;
// - the shop glass and shutter box in shopStoreyM;
// - door.hM, the high window (sillM + hM) and deepDoor.hM, each with 0.2 m over, in the least storey (window sillM +
//   hM + 0.2: see DressStoreys).
// Clamped as they are laid, not refused: door.wM, highWindow.wM and deepDoor.wM to their bay less 0.2 m of wall each
// side. The form:
//   {"version": 1, "storeyM": 3, "shopStoreyM": 3.6, "parapetM": 0.9, "plinthM": 0.6, "bandM": 0.15,
//    "bays": {"defaultM": 3, "shortFaceM": 6, "shortM": 2},
//    "window": {"wM": 1.2, "hM": 1.5, "sillM": 0.9, "narrowWM": 0.8, "revealM": 0.15},
//    "dayStates": {"clear": 0.4, "blind": 0.35, "curtain": 0.25}, "nightLitShare": 0.35,
//    "shop": {"glassM": 2.6, "shutterBoxM": 0.4, "shutterDayOpen": 0.7, "shutterNightOpenLit": 0.5},
//    "door": {"wM": 1, "hM": 2.1}, "highWindow": {"wM": 0.8, "hM": 0.6, "sillM": 1.6},
//    "deepDoor": {"wM": 1.6, "hM": 2.4, "depthM": 0.6},
//    "walkway": {"minFloors": 3, "depthM": 1.2, "railM": 1.1}, "unit": {"sizeM": [0.8, 0.3, 0.6], "share": 0.5},
//    "sign": {"wM": 0.6, "dM": 0.3, "hM": [2.5, 4], "fromStorey": 2}, "roof": {"plantShare": 0.5, "tankShare": 0.3},
//    "partyGapM": 0.3, "wall": "<surface>",
//    "classes": {"<name>": {"bayM": 3, "walkways": true, "signsPerShop": 1, "wall": "<surface>"}},
//    "meshByKind": {"Window": "<mesh>"}}
// On failure `out` is left as it was and `*error` says why. Allocates.
FTCORE_API bool parseDressRules(std::string_view json, DressRules& out, std::string* error);

// ---- Frontage ----

enum class DressSide : std::uint8_t { NegX, PosX, NegY, PosY };

// A stretch of a face that is dressed: along the face from u0 to u1 (m from the face's start: -sy/2 for an x face,
// -sx/2 for a y face, in the box's frame), up it from zFrom to zTo. A party span is a band of a party wall over a lower
// neighbour's roof.
struct DressSpan {
    DressSide side = DressSide::NegX;
    double u0 = 0.0, u1 = 0.0;
    double zFrom = 0.0, zTo = 0.0;
    bool party = false;
};

// The box's frontage spans, appended to `out`. A neighbour (any box in `neighbours` with another id) meets a face where
// its footprint, turned square with the box's (its rot differing by a multiple of 90 degrees), lies within partyGapM
// outside the face and overlaps it along the face. Along each face:
// - where no neighbour meets it, the face is frontage from groundZ to z1; groundZ NaN (no ground fact) is the box's
//   z0, as dressStoreys takes it;
// - where neighbours meet it, it is frontage only above the highest of their tops, up to z1 (a party band), and only
//   when that band holds a window clear of their roof: window hM + 0.3 m or more tall (a lower strip is the parapet's
//   business). On a box whose storeys are in range, a kept band takes at least its top storey (dressBox).
// Stretches under 2/3 of bays.shortM along are left out (so every bay fits a narrow window). A neighbour turned at
// another angle is not counted as meeting the box; the count of those goes to `*skewed` when given. Allocates (out).
FTCORE_API void dressFrontage(const MassingBox& box, double groundZ, const std::vector<MassingBox>& neighbours,
                              const DressRules& rules, std::vector<DressSpan>& out, std::uint32_t* skewed = nullptr);

// ---- Pieces ----

// One piece: a box in the box's frame (centre and half sizes along its local x, y and z).
// - span: the span it dresses (0xFFFF for the roof), storey from 0 (the ground storey; -1 for none), bay from 0
//   along the span (-1 for none).
// - state: a window's day state (0 clear, 1 blind, 2 curtain) plus 4 when it is lit at night; a shutter's 1 open by
//   day plus 2 open and lit at night; 0 otherwise.
// - depth: an opening's reveal (the panels' depth round it; deepDoorDepthM for the deep doorway); 0 otherwise.
struct DressPiece {
    DressKind kind = DressKind::WallPanel;
    std::uint8_t state = 0;
    std::uint16_t span = 0;
    std::int16_t storey = -1;
    std::int16_t bay = -1;
    float cx = 0.f, cy = 0.f, cz = 0.f;
    float hx = 0.f, hy = 0.f, hz = 0.f;
    float depth = 0.f;
};
inline constexpr std::uint16_t kDressRoofSpan = 0xFFFF;

// A box's storeys: n of them over groundZ, the ground storey g tall (shopStoreyM on a shop box when the upper storeys
// still fit a window, else even), the rest u tall each, so they fill the box's height. Storeys are facts.floors when
// set, else the height over storeyM rounded (at least 1, and one fewer when that makes them too low).
// fits: every storey's height lies in the dressed range, from the least storey (window sillM + hM + 0.2) to twice
// storeyM (or shopStoreyM, if taller). A box out of range (floors=1 on a 20 m box, floors=200, a 2 m kiosk) is not
// dressed: dressBox lays nothing and returns false, for the caller to report and count. v2's per-class lobby and plant
// storeys will widen the range per class. No allocation.
struct DressStoreys {
    int n = 1;
    double groundZ = 0.0, g = 0.0, u = 0.0;
    bool fits = true;
    double bottom(int storey) const { return storey <= 0 ? groundZ : groundZ + g + (storey - 1) * u; }
    double top(int storey) const { return bottom(storey) + (storey <= 0 ? g : u); }
};
FTCORE_API DressStoreys dressStoreys(const MassingBox& box, const DressFacts& facts, const DressRules& rules);

// The seed dressBox takes for a box: from its centre, so a rebuild gives the same street. No allocation.
FTCORE_API std::uint32_t dressSeed(const MassingBox& box);

// The most pieces dressBox can append for this box and these spans (reserve this much past out's size). No allocation.
FTCORE_API std::size_t dressPieceBound(const MassingBox& box, const DressFacts& facts, const std::vector<DressSpan>& spans,
                                       const DressRules& rules);

// Lays the box's pieces, appended to `out`. Per span, the storeys that lie wholly in it, and its bays (the span cut
// into the class's bayM, or shortBayM on a span shorter than shortFaceM, evenly, at least one):
// - the ground storey of a span that starts at the ground: on a shop box a shop front under a shutter box in each bay;
//   otherwise a door in the middle bay and a high window in each other bay; the deep doorway (facts.door 1) in place of
//   the middle bay's on the box's longest such span;
// - each other storey: a window per bay (narrowWindowWM on a bay under 2.5 m), a unit under it on unitShare of them;
//   on a party band the window's sill is lifted to clear the neighbour's roof by 0.1 m;
// - wall panels round every opening, revealM deep, their foot to plinthM a plinth; a band at each floor line;
// - outside walkways (the class's walkways, walkwayMinFloors or more, no shop) on the longest span from the ground:
//   a slab and a rail at each upper floor line;
// - on a shop box, the class's signsPerShop (0..2) sign boxes on its longest span from the ground, from signFromStorey
//   up, each on the wall between two bays' openings (or beside the opening on a one-bay span), never over one;
// - the roof: a parapet along each edge, and a plant box and a tank, in opposite corners, on plantShare and tankShare
//   of boxes.
// The shares (DressCarry): lit windows (nightLitShare), units (unitShare) and open shutters by day and open and lit at
// night are dealt per box, and the rounding is carried from box to box through `carry`: dress a block's boxes in a
// fixed order with one carry and each share holds across the block to within one window or shutter. A box's counts
// therefore depend on the boxes dressed before it with the same carry; a fresh carry rounds each box to the nearest.
// Day states are dealt per face side (each state its share of the side's windows, largest remainder first; from 2
// windows at least two states, from 6 all three, among the states whose share is over 0; a 0 share never shows). Which
// window takes which comes from a shuffle of the seed, then each span's rows and columns are evened out so none holds
// one state where the face has more than one to trade. Returns false and lays nothing when the box's storeys are out of
// range (DressStoreys::fits). Appends no more than dressPieceBound; allocates nothing if `out` has that room past its
// size (reserve out.size() + the bound when `out` is not empty).
struct DressCarry {
    double lit = 0.5, unit = 0.5, shutDay = 0.5, shutNight = 0.5; // each in [0, 1): 0.5 rounds the first box
};
FTCORE_API bool dressBox(const MassingBox& box, const DressFacts& facts, const std::vector<DressSpan>& spans,
                         const DressRules& rules, std::uint32_t seed, DressCarry& carry, std::vector<DressPiece>& out);

// A piece's stretch along its span's face and up it (u0, u1, z0, z1), for the checks. No allocation.
struct DressFaceRect { double u0 = 0.0, u1 = 0.0, z0 = 0.0, z1 = 0.0; };
FTCORE_API DressFaceRect dressFaceRect(const MassingBox& box, DressSide side, const DressPiece& piece);

// True for the kinds that break a blank run: Window, ShopFront, Shutter, Door, HighWindow, DeepDoor, WalkwaySlab, Sign.
FTCORE_API bool dressBreaksBlank(DressKind kind);

// The longest blank run on span `span`, in m: along each storey (the span's pieces of that storey give its height) the
// longest stretch with no piece that breaks a blank run over any of that height, and up each bay (its pieces give its
// width) the longest such stretch from zFrom to zTo. A span with no pieces gives its whole length or height, the
// larger. Allocates (build time).
FTCORE_API double dressLongestBlankRunM(const MassingBox& box, const DressSpan& s, std::uint16_t span,
                                        const std::vector<DressPiece>& pieces);

} // namespace ftcore
