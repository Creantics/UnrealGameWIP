#include <doctest/doctest.h>

#include "AllocCounter.h"
#include "TestAssets.h"
#include "ftcore/LookTable.h"
#include "ftcore/WaveLook.h"
#include "ftcore/WorldWave.h"

#include <cmath>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

bool contains(const std::string& text, const char* word) { return text.find(word) != std::string::npos; }

} // namespace

TEST_CASE("looks: Data/Look/looks.json loads clean with solhaven, lattice and unwritten, every value in range") {
    std::string text;
    REQUIRE(ftcore_test::readProjectData("Look/looks.json", text));
    LookTable t;
    std::string error;
    std::vector<std::string> warnings;
    REQUIRE_MESSAGE(importLookTable(text, t, &error, &warnings), error);
    CHECK(warnings.empty());
    CHECK(t.worlds.size() == 10);
    const char* ids[] = {"solhaven",           "solhaven_rain",     "lattice",           "lattice_overcast",
                         "lattice_after",      "unwritten",         "unwritten_overcast", "unwritten_proof_l",
                         "unwritten_proof_2l", "lattice_storm"};
    for (const char* id : ids) {
        CAPTURE(id);
        const SceneLook* look = t.find(id);
        REQUIRE(look != nullptr);
        for (const SceneLookField& f : kSceneLookFields) {
            CAPTURE(f.name);
            const float v = look->*(f.member);
            CHECK(v >= f.lo);
            CHECK(v <= f.hi);
        }
        // Each world is its own look, not the default.
        CHECK(*look != SceneLook{});
    }
    CHECK(*t.find("solhaven") != *t.find("lattice"));
    // The rain night is solhaven under a full starless overcast.
    CHECK(t.find("solhaven_rain")->cloudCover == 1.f);
    CHECK(t.find("solhaven_rain")->skyStars == 0.f);
    CHECK(t.find("solhaven_rain")->practicalCandela == t.find("solhaven")->practicalCandela);
    CHECK(*t.find("lattice") != *t.find("unwritten"));
    // The engine's ray-traced reflections are on for every world.
    REQUIRE(t.render.size() == 2);
    CHECK(t.render[0].name == "r.Lumen.HardwareRayTracing");
    CHECK(t.render[0].value == 1.f);
    CHECK(t.render[1].name == "r.Lumen.TranslucencyReflections.FrontLayer.Enable");
    CHECK(t.render[1].value == 1.f);
    // The tiers are for the world maps only: an arena, a cutscene or a demo map keeps the settings it had before them.
    CHECK(t.tiersOnMap("World_Solhaven_Strip"));
    CHECK(t.tiersOnMap("World_Lattice"));
    CHECK_FALSE(t.tiersOnMap("Demo_Arena"));
    CHECK_FALSE(t.tiersOnMap("BattleDemo"));
    CHECK_FALSE(t.tiersOnMap("Cutscene"));
    // The render tiers (ruled 2026-11-14): play is standard, hit lighting for reflections (LightingMode 2, so a lead,
    // who has no surface cache, shows in a shop pane) traced at half resolution; cutscenes are high, full resolution;
    // low is the surface cache. LightingMode 1 is no tier.
    REQUIRE(t.findTier(t.playTier));
    REQUIRE(t.findTier(t.cutsceneTier));
    CHECK(t.playTier == "standard");
    CHECK(t.cutsceneTier == "high");
    const auto tierValue = [&](const char* tier, const char* name) {
        for (const LookTable::RenderSetting& s : t.findTier(tier)->settings)
            if (s.name == name) return s.value;
        return -99.f;
    };
    REQUIRE(t.findTier("low"));
    CHECK(tierValue("low", "r.Lumen.HardwareRayTracing.LightingMode") == 0.f);
    CHECK(tierValue("standard", "r.Lumen.HardwareRayTracing.LightingMode") == 2.f);
    CHECK(tierValue("standard", "r.Lumen.Reflections.DownsampleFactor") == 2.f);
    CHECK(tierValue("high", "r.Lumen.HardwareRayTracing.LightingMode") == 2.f);
    CHECK(tierValue("high", "r.Lumen.Reflections.DownsampleFactor") == 1.f);
    for (const LookTable::RenderTier& tier : t.renderTiers)
        CHECK(tierValue(tier.name.c_str(), "r.Lumen.HardwareRayTracing.LightingMode") != 1.f);
    // Ray-traced sun and moon shadows in the standard and high tiers; low keeps shadow maps.
    CHECK(tierValue("low", "r.RayTracing.Shadows") == 0.f);
    CHECK(tierValue("standard", "r.RayTracing.Shadows") == 1.f);
    CHECK(tierValue("high", "r.RayTracing.Shadows") == 1.f);
    // Water, wetness, fog albedo, practical lights and glow are set per world.
    CHECK(t.find("solhaven")->wetness > 0.f);
    CHECK(t.find("lattice_after")->glowStrength > 0.f);
    // The lit city has no glow of its own: its made light is the grey build's night pieces and the practicals.
    CHECK(t.find("lattice")->glowStrength == 0.f);
    CHECK(t.find("lattice")->practicalCandela > 0.f);
    CHECK(t.findGreyNight("lattice") != nullptr);
    CHECK(t.findGreyNight("lattice_overcast") != nullptr);
    CHECK(t.findGreyNight("lattice_after") == nullptr);
    CHECK(t.findGreyNight("solhaven") == nullptr);
    // The Unwritten lays no light of its own; its water class and sea plane go near black.
    REQUIRE(t.findGreyNight("unwritten") != nullptr);
    CHECK(t.findGreyNight("unwritten")->water.on);
    CHECK(t.findGreyNight("unwritten")->water.sea == 1.f);
    CHECK(t.findGreyNight("unwritten")->water.rgb.r < 0.05f);
    CHECK_FALSE(t.findGreyNight("unwritten")->windows.on);
    CHECK_FALSE(t.findGreyNight("unwritten")->lamps.on);
    CHECK_FALSE(t.findGreyNight("unwritten")->edges.on);
    CHECK(t.findGreyNight("unwritten_overcast") == nullptr);
    // The Unwritten is a flat dome with no sun, at one pinned exposure; its overcast day boots by name only.
    CHECK(t.find("unwritten")->skyFlat == 1.f);
    CHECK(t.find("unwritten")->sunLux == 0.f);
    CHECK(t.find("unwritten")->exposureMinEV100 == t.find("unwritten")->exposureMaxEV100);
    CHECK(t.find("unwritten")->exposureBias == 0.f);
    // The light test: two proof looks, the same look at one other pinned exposure, the dome at one and two times its
    // luminance; nothing else changed.
    const char* proofIds[] = {"unwritten_proof_l", "unwritten_proof_2l"};
    for (const char* proofId : proofIds) {
        CAPTURE(proofId);
        SceneLook proof = *t.find(proofId);
        CHECK(proof.exposureMinEV100 == proof.exposureMaxEV100);
        CHECK(proof.exposureMinEV100 != t.find("unwritten")->exposureMinEV100);
        proof.skyFlatLuminance = t.find("unwritten")->skyFlatLuminance;
        proof.exposureMinEV100 = t.find("unwritten")->exposureMinEV100;
        proof.exposureMaxEV100 = t.find("unwritten")->exposureMaxEV100;
        CHECK(proof == *t.find("unwritten"));
        REQUIRE(t.findGreyNight(proofId) != nullptr);
        CHECK(*t.findGreyNight(proofId) == *t.findGreyNight("unwritten"));
        CHECK_FALSE(t.find(proofId)->hasTimeOfDay());
    }
    CHECK(t.find("unwritten_proof_l")->skyFlatLuminance == t.find("unwritten")->skyFlatLuminance);
    CHECK(t.find("unwritten_proof_2l")->skyFlatLuminance == 2.f * t.find("unwritten_proof_l")->skyFlatLuminance);
    CHECK(t.find("unwritten_proof_2l")->exposureMinEV100 == t.find("unwritten_proof_l")->exposureMinEV100);
    CHECK_FALSE(t.find("unwritten")->hasClouds());
    CHECK(t.find("unwritten_overcast")->skyFlat == 0.f);
    CHECK(t.find("unwritten_overcast")->cloudCover == 1.f);
    CHECK(t.find("unwritten_overcast")->sunLux > 0.f);
    CHECK(lookWorldForMap("World_Grey_Unwritten_X") == "unwritten");
    // The dome has no hour (no world clock runs under it); every other look keeps one.
    CHECK_FALSE(t.find("unwritten")->hasTimeOfDay());
    CHECK(t.find("unwritten_overcast")->hasTimeOfDay());
    CHECK(t.find("solhaven")->hasTimeOfDay());
    CHECK(t.find("lattice")->hasTimeOfDay());
    // A wave into the Unwritten wears a look the table has, with no dome to draw.
    const SceneLook* waveLook = t.find(worldWaveLookId(kWaveDefaultToWorld));
    REQUIRE(waveLook != nullptr);
    CHECK(waveLook->skyFlat == 0.f);
    // The night look glows in its haze; the overcast day tints it flat. Each is its own entry, full cover by day only.
    CHECK(t.findGreyNight("lattice")->skyNight.on);
    CHECK_FALSE(t.findGreyNight("lattice")->skyOvercast.on);
    CHECK(t.findGreyNight("lattice_overcast")->skyOvercast.on);
    CHECK_FALSE(t.findGreyNight("lattice_overcast")->skyNight.on);
    CHECK(t.find("lattice_overcast")->cloudCover == 1.f);
    CHECK(t.find("lattice")->cloudCover == 0.f);
    // Only the moved entry differs in its glow, candela and violet keep from the lit city's.
    CHECK(t.find("lattice_after")->practicalCandela == 0.f);
    CHECK(t.find("lattice_after")->keepBHue == 305.f);
    // A map named for the Lattice still takes the lit city.
    CHECK(lookWorldForMap("World_Grey_Lattice_E") == "lattice");
    // The lit city runs no clock in play: one fixed night, no sun, at one pinned exposure; its overcast day can open
    // further for its dim light. Its route lamps run along each box's heading, and a dot on another is dropped.
    CHECK(t.find("lattice")->sunLux == 0.f);
    CHECK(t.find("lattice")->exposureMinEV100 == t.find("lattice")->exposureMaxEV100);
    CHECK(t.find("lattice_overcast")->exposureMinEV100 < t.find("lattice")->exposureMinEV100);
    CHECK(t.findGreyNight("lattice")->lamps.alongX == 1.f);
    CHECK(t.findGreyNight("lattice")->lamps.minGapM > 0.f);
    // A wave between the lit city and lattice_after stays finite with no sun on the lit side.
    const SceneLook& litCity = *t.find("lattice");
    const SceneLook& afterLook = *t.find("lattice_after");
    const WaveGains toAfter = waveGains(litCity, afterLook);
    const WaveGains toLit = waveGains(afterLook, litCity);
    CHECK(std::isfinite(toAfter.outside));
    CHECK(std::isfinite(toAfter.inside));
    CHECK(std::isfinite(toLit.outside));
    CHECK(std::isfinite(toLit.inside));
    CHECK(std::isfinite(waveCaptureSkyLight(litCity, afterLook)));
    CHECK(std::isfinite(waveCaptureSkyLight(afterLook, litCity)));
    CHECK(t.find("solhaven")->glowStrength == 0.f);
    CHECK(t.find("unwritten")->waterWaveStrength < 0.5f);
    // The town's street lamps are high-pressure sodium at 2000 K; its other practicals, interior lamps, are 2700 K.
    CHECK(t.find("solhaven")->sodiumKelvin == 2000.f);
    CHECK(t.find("solhaven")->practicalKelvin == 2700.f);
}

TEST_CASE("looks: a render block parses in order, and no block means none, with no warning") {
    LookTable t;
    std::string error;
    std::vector<std::string> warnings;
    REQUIRE_MESSAGE(importLookTable(R"({"version":1,"render":{"r.B.Two":2.5,"r.A.One":-1,"r.Z_9":0},"worlds":{"w":{}}})", t,
                                    &error, &warnings),
                    error);
    CHECK(warnings.empty());
    REQUIRE(t.render.size() == 3);
    CHECK(t.render[0].name == "r.B.Two");
    CHECK(t.render[0].value == 2.5f);
    CHECK(t.render[1].name == "r.A.One");
    CHECK(t.render[1].value == -1.f);
    CHECK(t.render[2].name == "r.Z_9");
    CHECK(t.render[2].value == 0.f);

    warnings.clear();
    REQUIRE(importLookTable(R"({"version":1,"render":{},"worlds":{"w":{}}})", t, &error, &warnings));
    CHECK(t.render.empty());
    CHECK(warnings.empty());
    REQUIRE(importLookTable(R"({"version":1,"worlds":{"w":{}}})", t, &error, &warnings));
    CHECK(t.render.empty());
    CHECK(warnings.empty());
}

TEST_CASE("looks: render tiers parse with their picks; a bad pick, tier or uneven tiers refuse the table") {
    LookTable t;
    std::string error;
    std::vector<std::string> warnings;
    REQUIRE_MESSAGE(importLookTable(R"({"version":1,"renderTiers":{"about":"x","play":"mid","cutscene":"top",
        "mid":{"r.A":1,"r.B":2},"top":{"r.B":4,"r.A":3}},"worlds":{"w":{}}})", t, &error, &warnings), error);
    CHECK(warnings.empty());
    REQUIRE(t.renderTiers.size() == 2);
    CHECK(t.findTier("MID") == &t.renderTiers[0]);
    CHECK(t.renderTiers[1].settings[0].name == "r.B");
    CHECK(t.renderTiers[1].settings[0].value == 4.f);
    CHECK(t.playTier == "mid");
    CHECK(t.cutsceneTier == "top");
    CHECK(t.findTier("none") == nullptr);

    // No tiers: none, and no picks.
    REQUIRE(importLookTable(R"({"version":1,"worlds":{"w":{}}})", t, &error));
    CHECK(t.renderTiers.empty());
    CHECK(t.playTier.empty());

    CHECK_FALSE(importLookTable(R"({"version":1,"renderTiers":{"play":"mid","cutscene":"gone","mid":{"r.A":1}},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "renderTiers.cutscene"));
    CHECK(t.renderTiers.empty());
    CHECK_FALSE(importLookTable(R"({"version":1,"renderTiers":{"cutscene":"mid","mid":{"r.A":1}},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "renderTiers.play"));
    CHECK_FALSE(importLookTable(R"({"version":1,"renderTiers":{"play":"a","cutscene":"a","a":{"r.A":1},"b":{"r.B":1}},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "renderTiers.b"));
    CHECK(contains(error, "same console variables"));
    CHECK_FALSE(importLookTable(R"({"version":1,"renderTiers":{"play":"a","cutscene":"a","a":{"r.A":1},"b":{"r.A":1,"r.B":1}},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "renderTiers.b"));
    CHECK_FALSE(importLookTable(R"({"version":1,"renderTiers":{"play":"A","cutscene":"A","A":{"r.A":1}},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "renderTiers.A"));
    CHECK_FALSE(importLookTable(R"({"version":1,"renderTiers":{"play":"a","cutscene":"a","a":{"bad":1}},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "renderTiers.a.bad"));
    CHECK_FALSE(importLookTable(R"({"version":1,"renderTiers":{"play":2,"cutscene":"a","a":{"r.A":1}},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "renderTiers.play"));
    CHECK_FALSE(importLookTable(R"({"version":1,"renderTiers":[],"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "renderTiers"));
}

TEST_CASE("looks: render tiers apply only on the maps renderTiers.maps names") {
    LookTable t;
    std::string error;
    REQUIRE_MESSAGE(importLookTable(R"({"version":1,"renderTiers":{"maps":["World_Solhaven","Look_Lab"],"play":"a",
        "cutscene":"a","a":{"r.A":1}},"worlds":{"w":{}}})", t, &error), error);
    REQUIRE(t.tierMaps.size() == 2);
    CHECK(t.tiersOnMap("World_Solhaven"));
    CHECK(t.tiersOnMap("world_solhaven"));
    CHECK(t.tiersOnMap("UEDPIE_0_world_solhaven"));
    CHECK(t.tiersOnMap("UEDPIE_12_Look_Lab"));
    // Exact names only: a map whose name merely contains a listed one does not take the tiers.
    CHECK_FALSE(t.tiersOnMap("World_Solhaven_Strip"));
    CHECK_FALSE(t.tiersOnMap("UEDPIE_0_world_solhaven_strip"));
    CHECK_FALSE(t.tiersOnMap("Old_World_Solhaven"));
    CHECK_FALSE(t.tiersOnMap("UEDPIE_World_Solhaven"));
    CHECK(t.tiersOnMap("Look_Lab"));
    CHECK_FALSE(t.tiersOnMap("Demo_Arena"));
    CHECK_FALSE(t.tiersOnMap("Cutscene"));
    CHECK_FALSE(t.tiersOnMap(""));

    // Without maps, no map takes a tier; without tiers, maps alone apply nothing.
    REQUIRE(importLookTable(R"({"version":1,"renderTiers":{"play":"a","cutscene":"a","a":{"r.A":1}},"worlds":{"w":{}}})", t, &error));
    CHECK_FALSE(t.tiersOnMap("World_Solhaven"));
    REQUIRE(importLookTable(R"({"version":1,"worlds":{"w":{}}})", t, &error));
    CHECK_FALSE(t.tiersOnMap("World_Solhaven"));

    CHECK_FALSE(importLookTable(R"({"version":1,"renderTiers":{"maps":"World","play":"a","cutscene":"a","a":{"r.A":1}},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "renderTiers.maps"));
    CHECK_FALSE(importLookTable(R"({"version":1,"renderTiers":{"maps":["World",""],"play":"a","cutscene":"a","a":{"r.A":1}},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "renderTiers.maps[1]"));
    CHECK_FALSE(importLookTable(R"({"version":1,"renderTiers":{"maps":[3],"play":"a","cutscene":"a","a":{"r.A":1}},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "renderTiers.maps[0]"));
    CHECK(t.tierMaps.empty());
}

TEST_CASE("looks: a bad render key or value refuses the table, naming render.<key>") {
    LookTable t;
    std::string error;
    CHECK_FALSE(importLookTable(R"({"version":1,"render":{"Lumen.X":1},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "render.Lumen.X"));
    CHECK(t.render.empty());
    CHECK_FALSE(importLookTable(R"({"version":1,"render":{"r.":1},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "render.r."));
    CHECK_FALSE(importLookTable(R"({"version":1,"render":{"r.Bad Name":1},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "render.r.Bad Name"));
    CHECK_FALSE(importLookTable(R"({"version":1,"render":{"r.A-B":1},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "render.r.A-B"));
    CHECK_FALSE(importLookTable(R"({"version":1,"render":{"r.A":1,"r.a":2},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "render.r.a"));
    CHECK(contains(error, "duplicate"));
    CHECK_FALSE(importLookTable(R"({"version":1,"render":{"r.A":"on"},"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "render.r.A"));
    CHECK(contains(error, "not a number"));
    CHECK_FALSE(importLookTable(R"({"version":1,"render":{"r.A":null},"worlds":{"w":{}}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1,"render":{"r.A":true},"worlds":{"w":{}}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1,"render":{"r.A":1e999},"worlds":{"w":{}}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1,"render":[1],"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "render"));
    CHECK_FALSE(importLookTable(R"({"version":1,"render":5,"worlds":{"w":{}}})", t, &error));
    // A name over 128 characters.
    const std::string longName(130, 'a');
    CHECK_FALSE(importLookTable("{\"version\":1,\"render\":{\"r." + longName + "\":1},\"worlds\":{\"w\":{}}}", t, &error));
    CHECK(t.render.empty());
    CHECK(t.worlds.empty());
}

TEST_CASE("looks: a world leaves out what it keeps at the default, and an about note is ignored") {
    LookTable t;
    std::string error;
    std::vector<std::string> warnings;
    REQUIRE_MESSAGE(importLookTable(R"({"version":1,"worlds":{"w":{"about":"a note","sunKelvin":7000}}})", t, &error,
                                    &warnings),
                    error);
    CHECK(warnings.empty());
    REQUIRE(t.worlds.size() == 1);
    SceneLook expect;
    expect.sunKelvin = 7000.f;
    CHECK(t.worlds[0].look == expect);
}

TEST_CASE("looks: an unknown key is a warning that names the world and the key") {
    LookTable t;
    std::vector<std::string> warnings;
    REQUIRE(importLookTable(R"({"version":1,"worlds":{"w":{"sunKelvin":7000,"sunnyness":3}}})", t, nullptr, &warnings));
    REQUIRE(warnings.size() == 1);
    CHECK(contains(warnings[0], "w"));
    CHECK(contains(warnings[0], "sunnyness"));
    CHECK(t.worlds.size() == 1);
}

TEST_CASE("looks: a value out of range refuses the whole table, naming the world, field, value and range") {
    LookTable t;
    std::string error;
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"ok":{"bloom":1},"bad":{"fogForward":1.5}}})", t, &error));
    CHECK(t.worlds.empty());
    CHECK(contains(error, "bad"));
    CHECK(contains(error, "fogForward"));
    CHECK(contains(error, "1.5"));
    CHECK(contains(error, "-0.9..0.9"));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"gradeChroma":-0.1}}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"shadowTintChroma":0.2}}})", t, &error));
}

TEST_CASE("looks: a look that omits the height fog colour, opacity and reach takes the engine's defaults") {
    LookTable t;
    std::string error;
    REQUIRE_MESSAGE(importLookTable(R"({"version":1,"worlds":{"w":{"fogDensity":0.05}}})", t, &error), error);
    const SceneLook* w = t.find("w");
    REQUIRE(w != nullptr);
    CHECK(w->fogInscatterR == 0.f);
    CHECK(w->fogInscatterG == 0.f);
    CHECK(w->fogInscatterB == 0.f);
    CHECK(w->fogMaxOpacity == 1.f);
    CHECK(w->fogViewDistanceM == 60.f);
    // Given, each is read; out of its range, the table is refused.
    REQUIRE_MESSAGE(importLookTable(R"({"version":1,"worlds":{"w":{"fogInscatterR":0.2,"fogInscatterG":0.3,"fogInscatterB":0.4,"fogMaxOpacity":0.6,"fogViewDistanceM":400}}})", t, &error), error);
    w = t.find("w");
    REQUIRE(w != nullptr);
    CHECK(w->fogInscatterR == doctest::Approx(0.2f));
    CHECK(w->fogInscatterB == doctest::Approx(0.4f));
    CHECK(w->fogMaxOpacity == doctest::Approx(0.6f));
    CHECK(w->fogViewDistanceM == 400.f);
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"fogMaxOpacity":1.5}}})", t, &error));
    CHECK(contains(error, "fogMaxOpacity"));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"fogInscatterG":-0.1}}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"fogViewDistanceM":5}}})", t, &error));
    CHECK(contains(error, "10..10000"));
}

TEST_CASE("looks: a look that omits the night fill takes none; out of range it is refused") {
    LookTable t;
    std::string error;
    REQUIRE_MESSAGE(importLookTable(R"({"version":1,"worlds":{"w":{"fogDensity":0.05}}})", t, &error), error);
    const SceneLook* w = t.find("w");
    REQUIRE(w != nullptr);
    CHECK(w->moonLux == 0.f);
    CHECK(w->moonKelvin == 8000.f);
    CHECK(w->moonPitchDeg == -50.f);
    CHECK(w->moonYawDeg == 0.f);
    CHECK(w->skyFloorR == 0.f);
    CHECK(w->skyFloorG == 0.f);
    CHECK(w->skyFloorB == 0.f);
    // Given, each is read.
    REQUIRE_MESSAGE(importLookTable(R"({"version":1,"worlds":{"w":{"moonLux":0.15,"moonKelvin":7000,"moonPitchDeg":-35,"moonYawDeg":30,"skyFloorR":0.1,"skyFloorG":0.11,"skyFloorB":0.14}}})", t, &error), error);
    w = t.find("w");
    REQUIRE(w != nullptr);
    CHECK(w->moonLux == doctest::Approx(0.15f));
    CHECK(w->moonKelvin == 7000.f);
    CHECK(w->moonPitchDeg == -35.f);
    CHECK(w->moonYawDeg == 30.f);
    CHECK(w->skyFloorR == doctest::Approx(0.1f));
    CHECK(w->skyFloorG == doctest::Approx(0.11f));
    CHECK(w->skyFloorB == doctest::Approx(0.14f));
    // Out of its range, the table is refused, not clamped; the error names the field and its range.
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"moonLux":11}}})", t, &error));
    CHECK(contains(error, "moonLux"));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"moonPitchDeg":5}}})", t, &error));
    CHECK(contains(error, "-90..0"));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"moonKelvin":500}}})", t, &error));
    CHECK(contains(error, "1000..20000"));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"moonYawDeg":361}}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"skyFloorG":-0.1}}})", t, &error));
    CHECK(contains(error, "skyFloorG"));
}

TEST_CASE("looks: a value that is not a number refuses the table") {
    LookTable t;
    std::string error;
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"bloom":"high"}}})", t, &error));
    CHECK(contains(error, "bloom"));
    CHECK(contains(error, "not a number"));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"bloom":null}}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{"bloom":[1]}}})", t, &error));
}

TEST_CASE("looks: a missing or wrong version, a bad world and bad JSON refuse the table") {
    LookTable t;
    std::string error;
    CHECK_FALSE(importLookTable(R"({"worlds":{"w":{}}})", t, &error));
    CHECK(contains(error, "version"));
    CHECK_FALSE(importLookTable(R"({"version":2,"worlds":{"w":{}}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":"1","worlds":{"w":{}}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"Bad Name":{}}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":5}})", t, &error));
    CHECK_FALSE(importLookTable(R"({"version":1,"worlds":{"w":{},"w":{}}})", t, &error));
    CHECK_FALSE(importLookTable("{", t, &error));
    CHECK_FALSE(importLookTable("[]", t, &error));
    CHECK(t.worlds.empty());
}

TEST_CASE("looks: find ignores case and does not allocate") {
    LookTable t;
    REQUIRE(importLookTable(R"({"version":1,"worlds":{"solhaven":{"bloom":2},"lattice":{}}})", t));
    CHECK(t.find("solhaven") != nullptr);
    CHECK(t.find("Solhaven") == t.find("solhaven"));
    CHECK(t.find("LATTICE") == t.find("lattice"));
    CHECK(t.find("solhaven")->bloom == 2.f);
    CHECK(t.find("unwritten") == nullptr);
    CHECK(t.find("") == nullptr);
    const auto before = ftcore_test::allocStats().count;
    int hits = 0;
    for (int i = 0; i < 100; ++i) hits += t.find("SolHaven") != nullptr ? 1 : 0;
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(hits == 100);
}

TEST_CASE("looks: lookWorldForMap names the world a map belongs to") {
    CHECK(lookWorldForMap("World_Solhaven") == "solhaven");
    CHECK(lookWorldForMap("Demo_Lattice") == "lattice");
    CHECK(lookWorldForMap("/Game/Maps/World_Unwritten") == "unwritten");
    CHECK(lookWorldForMap("/Game/Maps/WORLD_SOLHAVEN.World_SOLHAVEN") == "solhaven");
    CHECK(lookWorldForMap("Demo_Arena").empty());
    CHECK(lookWorldForMap("").empty());
    CHECK(lookWorldForMap("Overworld").empty());
    const auto before = ftcore_test::allocStats().count;
    int hits = 0;
    for (int i = 0; i < 100; ++i) hits += lookWorldForMap("/Game/Maps/World_Unwritten").empty() ? 0 : 1;
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(hits == 100);
}

TEST_CASE("looks: the dusk row and the glass values load; a bad one refuses the table") {
    std::string text;
    REQUIRE(ftcore_test::readProjectData("Look/looks.json", text));
    LookTable t;
    std::string error;
    REQUIRE_MESSAGE(importLookTable(text, t, &error), error);
    const LookTable::DuskRow* row = t.findDusk("solhaven");
    REQUIRE(row != nullptr);
    CHECK(contains(row->status, "unruled"));
    CHECK(row->look.startDeg > row->look.peakDeg);
    CHECK(row->look.peakDeg > row->look.endDeg);
    CHECK(row->look.stillDeg <= row->look.startDeg);
    CHECK(row->look.stillDeg >= row->look.endDeg);
    // At the still's hour the lights are part on and the rooms still have some daylight: the half-way state.
    const float lights = duskLights(row->look, row->look.stillDeg);
    const float day = duskDaylight(row->look, row->look.stillDeg);
    CHECK(lights > 0.01f);
    CHECK(lights < 1.f);
    CHECK(day > 0.f);
    CHECK(day < 1.f);
    CHECK(t.findDusk("lattice") == nullptr);
    // The proof front has no level of its own at night: it stays under the city's shop cap like every front.
    CHECK(t.glassValue("proofShopNight", -1.f) == -1.f);
    CHECK(t.glassValue("interiorDay", -1.f) > 0.f);
    CHECK(t.glassValue("interiorDay", -1.f) <= 1.f);
    CHECK(t.glassValue("noSuchValue", -7.f) == -7.f);
    CHECK(contains(t.glassStatus, "unruled"));

    const char* head = R"({"version": 1, "worlds": {"solhaven": {"sunKelvin": 6000}}, )";
    LookTable bad;
    CHECK(!importLookTable(std::string(head) + R"("dusk": {"solhaven": {"stillDeg": 99}}})", bad, &error));
    CHECK(contains(error, "dusk.solhaven.stillDeg"));
    CHECK(!importLookTable(std::string(head) + R"("dusk": {"solhaven": {"startDeg": 1, "peakDeg": 2}}})", bad, &error));
    CHECK(!importLookTable(std::string(head) + R"("glass": {"proof shop": 1}})", bad, &error));
    CHECK(!importLookTable(std::string(head) + R"("glass": {"proofShopNight": "bright"}})", bad, &error));
    std::vector<std::string> warnings;
    CHECK(importLookTable(std::string(head) + R"("dusk": {"solhaven": {"status": "x", "moonDeg": 1}}})", bad, &error, &warnings));
    CHECK(warnings.size() == 1);
    // A table without either keeps the defaults.
    CHECK(importLookTable(std::string(head) + R"("render": {}})", bad, &error));
    CHECK(bad.dusk.empty());
    CHECK(bad.glass.empty());
}

TEST_CASE("looks: every grey night that lights windows lights the buildings, the landmarks and the skyline ring alike") {
    std::string text;
    REQUIRE(ftcore_test::readProjectData("Look/looks.json", text));
    LookTable t;
    std::string error;
    REQUIRE_MESSAGE(importLookTable(text, t, &error), error);
    const unsigned want = (1u << static_cast<unsigned>(GreyClass::Building)) | (1u << static_cast<unsigned>(GreyClass::Landmark)) |
                          (1u << static_cast<unsigned>(GreyClass::Skyline));
    int lit = 0;
    for (const char* id : {"solhaven", "solhaven_rain", "lattice", "lattice_overcast", "lattice_after", "unwritten",
                           "unwritten_overcast", "unwritten_proof_l", "unwritten_proof_2l", "lattice_storm"}) {
        const GreyNight* g = t.findGreyNight(id);
        if (g == nullptr || !g->windows.on) continue;
        ++lit;
        INFO(id);
        CHECK(g->windows.classes == want);
    }
    CHECK(lit > 0);
}
