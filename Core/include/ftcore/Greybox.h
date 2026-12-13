#pragma once

#include "ftcore/MassingPlan.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

// Greybox: a slice's layout rows (MassingPlan.h boxes) as plain boxes by role, for a test map of plain greys: ground,
// building and landmark, plus one colour for anything the player can enter or climb, one each for routes, skiffs and
// water, the far skyline in the building grey, and a 1.8 m figure at every entry for scale. Header-only; no engine types; listing into a reserved vector allocates nothing.

namespace ftcore {

// Route, Skiff and Water mark a world's paths, boats and water surfaces by exact kind ("route", "skiff", "water"), so a
// lane's grey build reads them apart from the buildings. Skyline marks the far blocks drawn only as a skyline (exact kind
// "silhouette"): no ground the player walks, so a reader of the built map (the minimap) can leave them out. New classes
// go after the last drawn one, so no class's number moves; Skip stays last: the classes before it are the drawn ones.
enum class GreyClass : unsigned char { Ground, Building, Landmark, Enterable, Route, Skiff, Water, Skyline, Skip };

inline constexpr int kGreyClassCount = static_cast<int>(GreyClass::Skip);  // the drawn classes

// The ids marked by hand (two input files): each list sorted ascending, as std::sort leaves std::string. Null: none.
struct GreyMarks {
    const std::vector<std::string>* landmarks = nullptr;
    const std::vector<std::string>* enterables = nullptr;
};

// A slice's plan rectangle (m). A centre on the edge is inside.
struct GreyBounds {
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
};

struct GreyBox {
    std::string_view id;  // points into the caller's row: the rows outlive the list
    double cx = 0.0, cy = 0.0;  // plan frame, m
    double sx = 0.0, sy = 0.0;  // m
    double z0 = 0.0, z1 = 0.0;  // m above the datum
    double yaw = 0.0;           // engine yaw, degrees (massingEngineYaw)
    GreyClass cls = GreyClass::Building;
    bool sloped = false;        // a ramp is not a box: the wrapper builds it as its own mesh, as the massing build does
};

struct GreyEntry {
    std::string_view id;
    double x = 0.0, y = 0.0, z = 0.0;  // the doorway's foot, plan frame, m
    double facingDeg = 0.0;            // outward, counter-clockwise from +x
};

inline constexpr double kGreyFigureHeight = 1.8;   // the scale figure (m)
inline constexpr double kGreyFigureOut = 0.5;      // stood this far outside the entry (m)

struct GreyFigure {
    std::string_view id;
    double x = 0.0, y = 0.0, z = 0.0;
    double height = kGreyFigureHeight;
};

namespace grey_detail {

inline bool listed(const std::vector<std::string>* ids, std::string_view id) {
    if (ids == nullptr) return false;
    const auto at = std::lower_bound(ids->begin(), ids->end(), id,
                                     [](const std::string& a, std::string_view b) { return std::string_view(a) < b; });
    return at != ids->end() && std::string_view(*at) == id;
}

inline bool kindIn(std::string_view kind, std::initializer_list<std::string_view> kinds) {
    for (const std::string_view k : kinds)
        if (kind == k) return true;
    return false;
}

inline bool nameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

} // namespace grey_detail

// A row's class. Not built (zones, hidden kinds, open options, proxies) and walls-table rows (hidden walls, which the
// build makes apart): Skip. Then a landmark id, then an enterable id, then the kind: exactly "route", "skiff", "water" or
// "silhouette" (Skyline) is its own class (case and spacing as written: "Water" or "water " is a building); patch,
// gutter, kerb lie on the ground; ramp, landing, stand, deck are climbed, and a grey room's floor (GreyRoom.h) is
// entered; anything else is a building.
inline GreyClass greyClassOf(const MassingBox& box, const GreyMarks& marks) {
    const MassingRole role = massingRole(box);
    if (!massingBuilt(role) || role == MassingRole::Wall) return GreyClass::Skip;
    if (grey_detail::listed(marks.landmarks, box.id)) return GreyClass::Landmark;
    if (grey_detail::listed(marks.enterables, box.id)) return GreyClass::Enterable;
    if (box.kind == "route") return GreyClass::Route;
    if (box.kind == "skiff") return GreyClass::Skiff;
    if (box.kind == "water") return GreyClass::Water;
    if (box.kind == "silhouette") return GreyClass::Skyline;
    if (grey_detail::kindIn(box.kind, {"patch", "gutter", "kerb"})) return GreyClass::Ground;
    if (grey_detail::kindIn(box.kind, {"ramp", "landing", "stand", "deck", "grey_room_floor"})) return GreyClass::Enterable;
    return GreyClass::Building;
}

// Whether an enterable row is a room (entered, with an inside), not a climbed piece: a grey room's floor, or a listed
// enterable of any kind but the climbed ones (ramp, landing, stand, deck). A room wears its own tint name,
// MI_Grey_EnterableRoom, in the enterable colour, so a lamp's leak rule (GreyNight.h) can key on rooms alone.
inline bool greyIsRoom(const MassingBox& box, const GreyMarks& marks) {
    return greyClassOf(box, marks) == GreyClass::Enterable && !grey_detail::kindIn(box.kind, {"ramp", "landing", "stand", "deck"});
}

// Whether a row's centre lies in `slice` (always when null); the edge counts as inside.
inline bool greyInSlice(const MassingBox& b, const GreyBounds* slice) {
    return slice == nullptr || (b.cx >= slice->x0 && b.cx <= slice->x1 && b.cy >= slice->y0 && b.cy <= slice->y1);
}

// A class's flat colour (linear, 0..1): three greys by role, ground darkest and landmark lightest, one colour for
// anything entered or climbed, and one each for a route (a muted warm tone, its luma at least 0.07 over a building's, so
// it reads apart without shouting at street level), a skiff (blue) and water (dark blue). The skyline wears the building
// grey under its own name (MI_Grey_Skyline), so it looks as it did. Skip has none (black; never drawn).
struct GreyTint {
    float r = 0.f, g = 0.f, b = 0.f;
};

inline GreyTint greyTint(GreyClass cls) {
    switch (cls) {
    case GreyClass::Ground: return {0.22f, 0.22f, 0.22f};
    case GreyClass::Building: return {0.42f, 0.42f, 0.42f};
    case GreyClass::Landmark: return {0.62f, 0.62f, 0.62f};
    case GreyClass::Enterable: return {0.80f, 0.42f, 0.10f};
    case GreyClass::Route: return {0.55f, 0.50f, 0.35f};
    case GreyClass::Skiff: return {0.10f, 0.55f, 0.75f};
    case GreyClass::Water: return {0.10f, 0.16f, 0.24f};
    case GreyClass::Skyline: return {0.42f, 0.42f, 0.42f};
    case GreyClass::Skip: break;
    }
    return {};
}

// Whether a class's boxes collide. Water draws with no collision (a lane's own water carries its own). A moored skiff
// is a solid to a swimmer, as the water check counts it (WaterLevels.h): it blocks the pawn, but cuts no navmesh
// (greyAffectsNav). A route collides as an enterable box does. Skip has nothing to collide.
inline bool greyCollides(GreyClass cls) {
    return cls != GreyClass::Water && cls != GreyClass::Skip;
}

// Whether a class's boxes cut or carry the navmesh: every colliding class but the skiff, which blocks the swimmer and
// the walker alike but leaves the walk's mesh as if it were water.
inline bool greyAffectsNav(GreyClass cls) {
    return greyCollides(cls) && cls != GreyClass::Skiff;
}

// Every row not skipped whose centre lies in `slice` (every row when null), in table order, into `out` (cleared first;
// its capacity kept). Returns the count.
inline std::size_t greyboxList(const std::vector<MassingBox>& boxes, const GreyMarks& marks, const GreyBounds* slice,
                               std::vector<GreyBox>& out) {
    out.clear();
    for (const MassingBox& b : boxes) {
        const GreyClass cls = greyClassOf(b, marks);
        if (cls == GreyClass::Skip) continue;
        if (!greyInSlice(b, slice)) continue;
        GreyBox g;
        g.id = b.id;
        g.cx = b.cx;
        g.cy = b.cy;
        g.sx = b.sx;
        g.sy = b.sy;
        g.z0 = b.z0;
        g.z1 = b.z1;
        g.yaw = massingEngineYaw(b.rot);
        g.cls = cls;
        g.sloped = b.sloped;
        out.push_back(g);
    }
    return out.size();
}

// A map a greybox build may write: World_Grey_<name> or World_Sol_Still_<name>, the name one or more of letters,
// digits and '_'. Never World_Solhaven_Strip, a demo map or anything with a path in it.
inline bool greyMapNameOk(std::string_view name) {
    std::string_view rest;
    for (const std::string_view prefix : {std::string_view("World_Grey_"), std::string_view("World_Sol_Still_")}) {
        if (name.size() > prefix.size() && name.substr(0, prefix.size()) == prefix) {
            rest = name.substr(prefix.size());
            break;
        }
    }
    if (rest.empty()) return false;
    for (const char c : rest)
        if (!grey_detail::nameChar(c)) return false;
    return true;
}

// Boxes listed per drawn class (Ground, Building, Landmark, Enterable, Route, Skiff, Water, Skyline), so a build can compare what
// it made with the list.
struct GreyCounts {
    int n[kGreyClassCount] = {};
};

inline GreyCounts greyCounts(const std::vector<GreyBox>& boxes) {
    GreyCounts c;
    for (const GreyBox& b : boxes)
        if (b.cls != GreyClass::Skip) ++c.n[static_cast<int>(b.cls)];
    return c;
}

inline bool greyCountsAgree(const GreyCounts& a, const GreyCounts& b) {
    for (int i = 0; i < kGreyClassCount; ++i)
        if (a.n[i] != b.n[i]) return false;
    return true;
}

// One figure per entry, kGreyFigureOut outside it along its facing, at its foot's height. Into `out` (cleared first).
inline std::size_t greyFigures(const std::vector<GreyEntry>& entries, std::vector<GreyFigure>& out) {
    out.clear();
    constexpr double kDeg = 3.14159265358979323846 / 180.0;
    for (const GreyEntry& e : entries) {
        GreyFigure f;
        f.id = e.id;
        f.x = e.x + kGreyFigureOut * std::cos(e.facingDeg * kDeg);
        f.y = e.y + kGreyFigureOut * std::sin(e.facingDeg * kDeg);
        f.z = e.z;
        out.push_back(f);
    }
    return out.size();
}

} // namespace ftcore
