#pragma once

// Ground surfaces by rule: which of a world's ground layers a terrain sample wears, from its height, its slope,
// its district and the story state. A world sends one rules file (strict JSON, private to its build, passed to
// -run=FTBuildMassingWorld by path); the build bakes the weights into two RGBA masks of up to eight layers, and the
// world's terrain material blends the layers by them.
//
//   ftcore::GroundRules rules;
//   if (!ftcore::parseGroundRules(text, &surfaces, rules, &error)) ...;          // allocates: at load
//   const int state = rules.stateIndex("s2");
//   ftcore::GroundWeights w = ftcore::groundWeights(rules, {z, slopeDeg, district}, state); // no allocation
//
// The rules file:
//   { "world": "name", "states": ["s1", ...], "baseZ": 0, "layers": ["surface_id", ...], "fallback": 0, "road": 1,
//     "districts": ["name", ...],
//     "rules": [ { "district": "*", "heightM": [lo, hi], "slopeDeg": [lo, hi], "layer": 0,
//                  "blendM": 0, "blendDeg": 0, "states": ["s1"] }, ... ] }
//   states: 1..8 names. layers: 1..8 surface ids, each one the surface table holds (when a table is given).
//   fallback (required): the layer that ground no rule covers wears; see the weights below. road:
//   the layer the road mask paints, or -1. districts: 0..254 names; a district raster's byte v means districts[v-1]
//   and 0 means none. A rule's district is a name or "*" (any, none included); heightM is over baseZ, slopeDeg in
//   0..90, lo <= hi; blendM and blendDeg (>= 0) are each ramp's width, centred on its edge: a rule weighs 0.5 at an
//   edge, 1 from half a blend inside it and 0 from half a blend outside, so two bands that meet cross-fade. A slope
//   edge at its axis limit (slopeDeg lo 0, or hi 90) is not an edge: nothing lies past it, so it has no ramp and the
//   band holds whole up to it. Heights have no limit: both height edges ramp, so a band meant to hold whole down to
//   the lowest ground sets its lo at least half its blendM under that ground. states
//   is optional (every state when absent). Keys starting with '_' are notes; any other unknown key, a value out
//   of range or of the wrong type, and a name used twice are refused with their path.
//
// The weights: each rule that holds weighs in by the product of its height ramp and its slope ramp; weights on
// one layer add. Where the rules' total is under 1, the fallback layer takes the rest (1 - total): a sample no rule
// reaches wears the fallback whole, a band's open edge fades into it, and ground the rules cover whole (total 1 or
// more) takes none of it. Then the four heaviest layers are kept and scaled to sum to 1. No rule is special: a
// catch-all rule, if a world wants one, weighs in like any other.

#include "ftcore/Api.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

struct SurfaceTable;

inline constexpr std::size_t kGroundLayersMax = 8;
inline constexpr std::size_t kGroundStatesMax = 8;
inline constexpr std::size_t kGroundDistrictsMax = 254;
inline constexpr std::size_t kGroundWeightsMax = 4;
inline constexpr std::size_t kGroundRulesMax = 256;

struct GroundRule {
    static constexpr int kAnyDistrict = -1;

    int district = kAnyDistrict; // 1..254: the raster byte it matches; -1: any
    double heightLo = 0.0, heightHi = 0.0; // metres over the rules' baseZ
    double slopeLo = 0.0, slopeHi = 90.0;  // degrees
    int layer = 0;
    double blendM = 0.0, blendDeg = 0.0;
    std::uint8_t states = 0xFF; // bit s: holds in state s
};

struct GroundRules {
    std::string world;
    std::vector<std::string> states;
    double baseZ = 0.0;
    std::vector<std::string> layers;    // surface ids, in layer order
    int fallback = 0;                   // the layer ground no rule covers wears (the rest under a total of 1)
    int road = -1;                      // the road mask's layer, or -1
    std::vector<std::string> districts; // districts[v - 1] is raster byte v
    std::vector<GroundRule> rules;

    // The state's index, or -1. No allocation.
    FTCORE_API int stateIndex(std::string_view name) const;
};

// One terrain sample: world Z in metres, its slope in degrees, and its district byte (0: none).
struct GroundSample {
    double z = 0.0;
    double slopeDeg = 0.0;
    std::uint8_t district = 0;
};

struct GroundWeights {
    std::array<std::uint8_t, kGroundWeightsMax> layer{};
    std::array<float, kGroundWeightsMax> weight{}; // heaviest first; the first n sum to 1
    std::uint8_t n = 0;
    bool uncovered = false; // no rule reached the sample: it wears the fallback whole
};

// On failure `out` is left empty and *error names the first problem with its path. With `surfaces`, a layer id the
// table lacks is refused.
FTCORE_API bool parseGroundRules(std::string_view json, const SurfaceTable* surfaces, GroundRules& out,
                                 std::string* error = nullptr);

// The ramp of one band edge pair: 1 inside [lo + blend/2, hi - blend/2], 0 outside [lo - blend/2, hi + blend/2],
// 0.5 at lo and at hi, linear between. With blend 0: 1 on [lo, hi], else 0. An open edge (openLo, openHi) has no
// ramp: the band holds whole past it (x below lo, or above hi, still weighs 1 on that side).
FTCORE_API double groundRamp(double x, double lo, double hi, double blend, bool openLo = false, bool openHi = false);

// The sample's weights in `state` (an index from stateIndex; a rule with a state list is off when state is -1).
// No allocation.
FTCORE_API GroundWeights groundWeights(const GroundRules& rules, const GroundSample& sample, int state);

// Lays the road mask's alpha (0..1) over the weights: the road layer takes `alpha`, and the rest keep their shares
// of 1 - alpha; the four heaviest are kept. No change when the rules have no road layer. No allocation.
FTCORE_API void groundApplyRoad(const GroundRules& rules, float alpha, GroundWeights& w);

// Bakes the weights of a height field (w x h samples, row 0 at min Y, `cellM` apart, heights in world metres) into
// two RGBA8 masks, `maskA` for layers 0-3 and `maskB` for 4-7, each w * h * 4 bytes, the caller's. A sample's
// bytes sum to 255. `districts` (w * h bytes) and `road` (w * h alphas in 0..255) may be null. The slope is the
// central difference (one-sided at the border). With `uncovered`, it is set to the count of samples no rule reached
// (they wear the fallback whole), for the build's print. No allocation.
FTCORE_API void groundMasks(const GroundRules& rules, const float* heights, int w, int h, double cellM,
                            const std::uint8_t* districts, const std::uint8_t* road, int state,
                            std::uint8_t* maskA, std::uint8_t* maskB, std::size_t* uncovered = nullptr);

// Reads a binary 8-bit PGM (P5, maxval 255): its width, height and w * h bytes, row 0 first. False, with a reason,
// on anything else. Allocates.
FTCORE_API bool parsePgm(std::string_view bytes, int& w, int& h, std::vector<std::uint8_t>& out,
                         std::string* error = nullptr);

} // namespace ftcore
