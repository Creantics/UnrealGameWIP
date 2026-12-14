#pragma once
// PlaceClass: the places verdict. Classes each places-table row by what the story does with it, by the step host's own
// rules (FTStepHost.cpp PlaceInWorld and its callers): a step with a start of its own never takes a row; a step that names
// a world takes only a row on that world; and of the step kinds only a field step, a fight played in place and a cutscene
// in the world it is already in open at a row. Choice, QTE, banter and mini steps go to their own screens; a fight staged
// on its stage or beat map and a cutscene that hops worlds first play elsewhere.
// A row covers its own step; a beat's row (step -1) the beat's steps without one of their own; a scene's row (beat -1) the
// scene's steps without a beat or step row (MapLinks.h mapScenePlace). A row no step opens may still be a field step's
// where-next goal (mapNextScenePlace): the scene's first row after the field step on the map the field step plays on.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

enum class PlaceStepKind : std::uint8_t { Field, Fight, FightStaged, Cg, CgHop, Screen, Unknown };
enum class PlaceRowUse : std::uint8_t { Opens, OwnStart, OtherWorld, KindIgnores };
enum class PlaceRowClass : std::uint8_t { Opens, GoalOnly, Dead, NoStep };

// The step's kind from its token (the steps list's PLAY, CMB, CG, MINI, or the verdict's own names); Unknown otherwise.
inline PlaceStepKind placeStepKind(std::string_view token) {
    if (token == "PLAY" || token == "field") return PlaceStepKind::Field;
    if (token == "CMB" || token == "fight") return PlaceStepKind::Fight;
    if (token == "fight_staged") return PlaceStepKind::FightStaged;
    if (token == "CG" || token == "cg") return PlaceStepKind::Cg;
    if (token == "cg_hop") return PlaceStepKind::CgHop;
    if (token == "MINI" || token == "mini" || token == "CHOICE" || token == "choice" || token == "QTE" || token == "qte" || token == "BANTER" ||
        token == "banter")
        return PlaceStepKind::Screen;
    return PlaceStepKind::Unknown;
}

// Whether a step of `kind` takes a row on `rowWorld`.
inline PlaceRowUse placeRowUse(PlaceStepKind kind, bool ownStart, std::string_view ownWorld, std::string_view rowWorld) {
    if (kind != PlaceStepKind::Field && kind != PlaceStepKind::Fight && kind != PlaceStepKind::Cg) return PlaceRowUse::KindIgnores;
    if (ownStart) return PlaceRowUse::OwnStart;
    if (!ownWorld.empty() && ownWorld != rowWorld) return PlaceRowUse::OtherWorld;
    return PlaceRowUse::Opens;
}

struct PlaceStep {
    std::string scene;
    int beat = 0;
    int step = 0;
    PlaceStepKind kind = PlaceStepKind::Unknown;
    bool ownStart = false;
    std::string ownWorld;
};

struct PlaceRowKey {
    std::string scene;
    int beat = -1;
    int step = -1;
    std::string map;
};

// The row a step opens at by the table (its own, else its beat's, else its scene's), as mapScenePlace; -1 for none.
inline int placeRowFor(const std::vector<PlaceRowKey>& rows, const PlaceStep& s) {
    int beatRow = -1, sceneRow = -1;
    for (std::size_t o = 0; o < rows.size(); ++o) {
        const PlaceRowKey& k = rows[o];
        if (k.scene != s.scene) continue;
        if (k.beat < 0) sceneRow = static_cast<int>(o);
        else if (k.beat == s.beat && k.step < 0) beatRow = static_cast<int>(o);
        else if (k.beat == s.beat && k.step == s.step) return static_cast<int>(o);
    }
    return beatRow >= 0 ? beatRow : sceneRow;
}

// True when row `k` comes after step (beat, step) in play order (a beat's own row before its steps; the scene's row first).
inline bool placeRowAfter(const PlaceRowKey& k, int beat, int step) { return k.beat > beat || (k.beat == beat && k.step > step); }

struct PlaceRowVerdict {
    PlaceRowClass cls = PlaceRowClass::NoStep;
    int covered = 0, opens = 0, ownStart = 0, otherWorld = 0, ignored = 0, unknown = 0;
    int goals = 0;   // field steps it is the where-next goal of
    int goalsUnsure = 0; // ... of those, field steps that open at no row (their map, worlds.json's, is not checked)
};

// The row `rows[r]` (on `rowWorld`) against `steps` (in play order). `rows` is the whole table: a step with a nearer row of
// its own (step over beat over scene) is that row's, not this one's. No allocation.
inline PlaceRowVerdict placeRowVerdict(const std::vector<PlaceRowKey>& rows, std::size_t r, std::string_view rowWorld, const std::vector<PlaceStep>& steps) {
    PlaceRowVerdict v;
    if (r >= rows.size()) return v;
    const PlaceRowKey& row = rows[r];
    for (const PlaceStep& s : steps) {
        if (s.scene != row.scene) continue;
        // A field step's where-next goal: this row when it is the scene's first row after the step on the step's map.
        if (s.kind == PlaceStepKind::Field && placeRowAfter(row, s.beat, s.step)) {
            const int at = placeRowFor(rows, s);
            const bool sure = at >= 0 && placeRowUse(s.kind, s.ownStart, s.ownWorld, rowWorld) != PlaceRowUse::OwnStart;
            if (!sure || rows[static_cast<std::size_t>(at)].map == row.map) {
                bool first = true;
                for (std::size_t o = 0; o < rows.size() && first; ++o) {
                    const PlaceRowKey& k = rows[o];
                    if (o == r || k.scene != row.scene || k.map != row.map || !placeRowAfter(k, s.beat, s.step)) continue;
                    if (k.beat < row.beat || (k.beat == row.beat && k.step < row.step)) first = false;
                }
                if (first) {
                    ++v.goals;
                    v.goalsUnsure += sure ? 0 : 1;
                }
            }
        }
        if (row.beat >= 0 && s.beat != row.beat) continue;
        if (row.step >= 0 && s.step != row.step) continue;
        // A nearer row takes the step.
        bool nearer = false;
        for (std::size_t o = 0; o < rows.size() && !nearer; ++o) {
            if (o == r || rows[o].scene != s.scene) continue;
            const PlaceRowKey& k = rows[o];
            if (row.beat < 0 && k.beat == s.beat && (k.step < 0 || k.step == s.step)) nearer = true; // a beat or step row over the scene's
            else if (row.beat >= 0 && row.step < 0 && k.beat == s.beat && k.step == s.step) nearer = true; // a step row over the beat's
        }
        if (nearer) continue;
        ++v.covered;
        if (s.kind == PlaceStepKind::Unknown) ++v.unknown;
        switch (placeRowUse(s.kind, s.ownStart, s.ownWorld, rowWorld)) {
        case PlaceRowUse::Opens: ++v.opens; break;
        case PlaceRowUse::OwnStart: ++v.ownStart; break;
        case PlaceRowUse::OtherWorld: ++v.otherWorld; break;
        case PlaceRowUse::KindIgnores: ++v.ignored; break;
        }
    }
    if (v.opens > 0) v.cls = PlaceRowClass::Opens;
    else if (v.goals > 0) v.cls = PlaceRowClass::GoalOnly;
    else if (v.covered > 0) v.cls = PlaceRowClass::Dead;
    else v.cls = PlaceRowClass::NoStep;
    return v;
}

inline const char* placeRowClassName(PlaceRowClass c) {
    switch (c) {
    case PlaceRowClass::Opens: return "opens";
    case PlaceRowClass::GoalOnly: return "goal_only";
    case PlaceRowClass::Dead: return "dead";
    case PlaceRowClass::NoStep: return "no_step";
    }
    return "no_step";
}

} // namespace ftcore
