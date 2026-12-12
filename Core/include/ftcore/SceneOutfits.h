#pragma once
// SceneOutfits: what each lead wears in a scene (row 3.4, modular outfits). Every garment is a removable piece over a
// whole body, so a scene can put a lead in another outfit or take pieces off the one worn: a coat left behind, a
// soaked jacket. A scene with no row leaves the lead in their own outfit with every piece on.
//
// One CSV table, kept beside the story (it names scenes, so it stays out of the shared data):
//   scene_outfits:  scene,lead,outfit,off
//           scene:  a scene's id (letters, digits, '_' and '-').
//           lead:   the lead's id (letters, digits, '_'); at most one row per scene and lead.
//           outfit: '-' (the lead's own), or another look's id (the cast looks' ModelId).
//           off:    '-' (every piece on), or the pieces taken off, '|' between (each letters, digits, '_'), at most
//                   kMaxOutfitPiecesOff.
// A header line exactly as above, then rows; '#' lines and blank lines skipped; no quoting.
//
//   ftcore::SceneOutfitTable t;
//   if (!ftcore::importSceneOutfits(csv, t, &error)) ...;              // allocates: at load
//   const ftcore::SceneOutfit* o = ftcore::sceneOutfitFor(t, scene, lead); // no allocation
//   if (ftcore::outfitPieceOff(o, "jacket")) hide it;                      // no allocation
//
// Pure, header-only.

#include "ftcore/MapLinks.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

inline constexpr std::size_t kMaxOutfitPiecesOff = 8;

struct SceneOutfit {
    std::string scene;
    std::string lead;
    std::string outfit;            // empty: the lead's own
    std::vector<std::string> off;  // pieces taken off
};

struct SceneOutfitTable {
    std::vector<SceneOutfit> rows;
    bool empty() const { return rows.empty(); }
};

namespace sceneoutfits_detail {

inline bool idChars(std::string_view s, bool dash) {
    if (s.empty()) return false;
    for (const char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (dash && c == '-');
        if (!ok) return false;
    }
    return true;
}

} // namespace sceneoutfits_detail

// Reads the table; false, with *why, on a bad header or row, or a scene's second row for one lead (`out` is then
// empty). An empty text is an empty table.
inline bool importSceneOutfits(std::string_view csv, SceneOutfitTable& out, std::string* why) {
    using sceneoutfits_detail::idChars;
    out = SceneOutfitTable{};
    SceneOutfitTable t;
    const bool ok = maplinks_detail::eachRow(
        csv, "scene_outfits", "scene,lead,outfit,off",
        [&](int, const std::vector<std::string_view>& f) -> std::string {
            if (f.size() != 4) return "expected 4 fields, got " + std::to_string(f.size());
            SceneOutfit o;
            if (!idChars(f[0], true)) return "scene: expected a scene id";
            o.scene = std::string(f[0]);
            if (!idChars(f[1], false)) return "lead: expected a lead id";
            o.lead = std::string(f[1]);
            for (const SceneOutfit& r : t.rows)
                if (r.scene == o.scene && r.lead == o.lead) return "scene " + o.scene + " has a second row for " + o.lead;
            if (f[2] != "-") {
                if (!idChars(f[2], false)) return "outfit: expected - or a look's id";
                o.outfit = std::string(f[2]);
            }
            if (f[3] != "-") {
                std::string_view rest = f[3];
                while (true) {
                    const std::size_t bar = rest.find('|');
                    const std::string_view piece = rest.substr(0, bar);
                    if (!idChars(piece, false)) return "off: expected - or piece names with | between";
                    for (const std::string& p : o.off)
                        if (p == piece) return "off: " + std::string(piece) + " named twice";
                    if (o.off.size() >= kMaxOutfitPiecesOff) return "off: more than " + std::to_string(kMaxOutfitPiecesOff) + " pieces";
                    o.off.emplace_back(piece);
                    if (bar == std::string_view::npos) break;
                    rest.remove_prefix(bar + 1);
                }
            }
            if (o.outfit.empty() && o.off.empty()) return "a row with - and - changes nothing";
            t.rows.push_back(std::move(o));
            return std::string();
        },
        why);
    if (!ok) return false;
    out = std::move(t);
    return true;
}

// The row for this scene and lead, or null (the lead's own outfit, every piece on). No allocation.
inline const SceneOutfit* sceneOutfitFor(const SceneOutfitTable& t, std::string_view scene, std::string_view lead) {
    for (const SceneOutfit& o : t.rows)
        if (o.scene == scene && o.lead == lead) return &o;
    return nullptr;
}

// The look the lead wears: the row's outfit, or `own` (no row, or the row keeps the lead's own). No allocation.
inline std::string_view sceneOutfitLook(const SceneOutfit* o, std::string_view own) {
    return o && !o->outfit.empty() ? std::string_view(o->outfit) : own;
}

// Whether the row takes this piece off. False with no row. No allocation.
inline bool outfitPieceOff(const SceneOutfit* o, std::string_view piece) {
    if (!o) return false;
    for (const std::string& p : o->off)
        if (p == piece) return true;
    return false;
}

} // namespace ftcore
