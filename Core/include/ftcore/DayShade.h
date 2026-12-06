#pragma once

// The day's shadow floor: how far a world lifts its shade by full day, so a lane or a building's shadow reads at about
// a third of the sunlit value instead of going black beside a bright sky.
//
// Four levers, each blended in by the day amount (dayShadeAmount: 1 by full day, fading smoothly on the sun's
// elevation as it sets, 0 before the lamps start and through the night, so the frame never brightens as it goes):
//   skyScale       the sky light's intensity times this (the fill a shaded lane mostly sees)
//   shadowContrast the local exposure's shadow contrast (1 = off; lower lifts the shade against a bright frame)
//   diffuseBoost   Lumen's diffuse colour boost (1 = off, the engine's 1..4): more bounce from sunlit walls into shade
//   filmToe        the tonemapper's toe (the engine's 0.55; a higher toe crushes the darks)
// and, so a shaded lane's far end keeps its colour instead of washing out to white:
//   highlightContrast the local exposure's highlight contrast (1 = off; lower pulls the sky and sunlit walls down);
//                  only ever lowered from the world's own
//   minEV100       the auto exposure's floor: in a frame that is all shade the camera opens no further than this, so
//                  the shade stays under the sunlit value and the sky beyond it is not burnt out; only ever raised
//                  from the world's own (a dark world keeps its floor)
//   fogMaxOpacity  the height fog's cap: the far end of a street or the sea keeps this much less of the fog
//   fogSky         the sky's share of the fog's colour, a channel each: a dimmer grey-blue haze, not a white one
// dayShadeFrame gives the values to write: each the world's own (night) value blended toward the day's.
//
// Plain C++20; nothing allocates.

#include "ftcore/Api.h"

#include <array>
#include <string_view>

namespace ftcore {

struct DayShadeLook {
    float skyScale = 2.6f;
    float shadowContrast = 0.45f;
    float diffuseBoost = 2.0f;
    float filmToe = 0.55f;
    float highlightContrast = 0.7f;
    float minEV100 = -1.5f;
    float fogMaxOpacity = 0.6f;
    std::array<float, 3> fogSky{0.42f, 0.48f, 0.58f};
};

// The world's own values, as the look writes them (the night keeps these).
struct DayShadeBase {
    float shadowContrast = 1.f;
    float diffuseBoost = 1.f;
    float filmToe = 0.55f;
    float highlightContrast = 1.f;
    float minEV100 = -10.f;
};

struct DayShadeFrame {
    float amount = 0.f;
    float skyScale = 1.f;
    float shadowContrast = 1.f;
    float diffuseBoost = 1.f;
    float filmToe = 0.55f;
    float highlightContrast = 1.f;
    float minEV100 = -10.f;
    float fogMaxOpacity = 1.f;
    std::array<float, 3> fogSky{1.f, 1.f, 1.f};
};

// Where the day's lift fades on the sun's elevation: full from fadeHighDeg up, gone from fadeLowDeg down, eased
// between. On the elevation, not the dusk's bell, so it never comes back after the bell's peak; fadeLowDeg sits above
// the lamps' start (NightLook::lampsOnHighDeg), so the lamps come on into a frame the lift has left. highDeg 10: the
// unshaded street falls only 3% from 17:00 to 17:15 (block 1116e: 209 -> 202), so a fade already under way at 17:15
// (10.4 deg) would brighten it past the shaded 17:00 (137); provisional until the re-shoot.
struct DayShadeFade {
    float highDeg = 10.f;
    float lowDeg = 2.f;
};

// 1 by full day; (1 - night) times the eased fade on the sun's elevation. Non-increasing as the sun sets, 0 from
// fade.lowDeg down; NaN reads as 0.
FTCORE_API float dayShadeAmount(const DayShadeFade& fade, float night, float sunElevationDeg);

// Base blended toward Look by Amount (clamped); out-of-range look values are clamped to the engine's ranges
// (skyScale >= 0, shadowContrast 0..1, diffuseBoost 1..4, filmToe 0..1, highlightContrast 0..1 and never over the
// base's, minEV100 -15..25 and never under the base's, fogMaxOpacity and fogSky 0..1).
FTCORE_API DayShadeFrame dayShadeFrame(const DayShadeLook& look, const DayShadeBase& base, float amount);

struct SceneLook;

// Whether the world clock runs in play (no -TimeOfDay, no world-eye shot): only on a map whose world is "solhaven"
// (lookWorldForMap), and only under a look with an hour (SceneLook::hasTimeOfDay). FTWorldClockSubsystem's begin
// play keeps the same rule; anywhere else play draws the look as written, with no clock.
FTCORE_API bool worldClockRunsInPlay(const SceneLook& look, std::string_view mapWorld);

// The day shade a world-eye still asks for (amount, or -1 for none) as its map takes it: -1 when no world clock runs
// there in play (worldClockRunsInPlay: a look with no hour, or a world other than Solhaven), since play then draws
// no day shade and the still must show what play draws; amount otherwise.
FTCORE_API float stillDayShadeAmount(const SceneLook& look, std::string_view mapWorld, float amount);

// Whether a look's night fill (its moon and sky floor) goes on: only where no world clock runs. Not where play runs one
// (worldClockRunsInPlay), so a still shows what play draws; and not under -TimeOfDay (fixedHour) with a look that has an
// hour, which starts the clock on any map. A flat dome ignores -TimeOfDay and runs no clock, so its fill stays.
FTCORE_API bool nightFillApplies(const SceneLook& look, std::string_view mapWorld, bool fixedHour);

// Whether the look sets a night fill at all (a moon above 0 lux, or a sky floor), and whether it sets a sky floor (any of
// skyFloorR/G/B above 0).
FTCORE_API bool nightFillSet(const SceneLook& look);
FTCORE_API bool nightFillFloor(const SceneLook& look);

} // namespace ftcore
