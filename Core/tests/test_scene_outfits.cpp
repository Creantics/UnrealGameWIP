// Modular outfits (row 3.4): a scene puts a lead in another outfit or takes pieces off; a scene with no row leaves the
// lead's own outfit whole.
#include "ftcore/SceneOutfits.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <ostream>
#include <string>
#include <string_view>

using namespace ftcore;

namespace {

// Made-up scenes, leads, looks and pieces.
constexpr std::string_view kOutfits =
    "# made-up outfits\n"
    "scene,lead,outfit,off\n"
    "scene_rain,lead_a,-,jacket\n"
    "scene_rain,lead_b,-,coat|scarf\n"
    "\n"
    "scene-ball,lead_a,look_formal,-\n"
    "scene-ball,lead_b,look_formal_b,gloves\n";

} // namespace

TEST_CASE("scene outfits: the table reads; a scene's row says the look and the pieces off") {
    SceneOutfitTable t;
    std::string why;
    REQUIRE_MESSAGE(importSceneOutfits(kOutfits, t, &why), why);
    REQUIRE(t.rows.size() == 4);

    const SceneOutfit* rainA = sceneOutfitFor(t, "scene_rain", "lead_a");
    REQUIRE(rainA);
    CHECK(sceneOutfitLook(rainA, "own_a") == "own_a"); // '-': the lead's own outfit
    CHECK(outfitPieceOff(rainA, "jacket"));
    CHECK_FALSE(outfitPieceOff(rainA, "coat"));

    const SceneOutfit* rainB = sceneOutfitFor(t, "scene_rain", "lead_b");
    REQUIRE(rainB);
    CHECK(rainB->off.size() == 2);
    CHECK(outfitPieceOff(rainB, "coat"));
    CHECK(outfitPieceOff(rainB, "scarf"));

    const SceneOutfit* ballA = sceneOutfitFor(t, "scene-ball", "lead_a");
    REQUIRE(ballA);
    CHECK(sceneOutfitLook(ballA, "own_a") == "look_formal");
    CHECK(ballA->off.empty());
    CHECK(sceneOutfitLook(sceneOutfitFor(t, "scene-ball", "lead_b"), "own_b") == "look_formal_b");

    // No row: the lead's own outfit, every piece on.
    const SceneOutfit* none = sceneOutfitFor(t, "scene_quiet", "lead_a");
    CHECK(none == nullptr);
    CHECK(sceneOutfitLook(none, "own_a") == "own_a");
    CHECK_FALSE(outfitPieceOff(none, "jacket"));
    CHECK(sceneOutfitFor(t, "scene_rain", "lead_c") == nullptr);

    SceneOutfitTable empty;
    CHECK(importSceneOutfits("", empty, &why));
    CHECK(empty.empty());
}

TEST_CASE("scene outfits: bad rows are refused and leave the table empty") {
    const std::string_view bad[] = {
        "scene,lead,outfit\nscene_a,lead_a,look\n",                          // the wrong header
        "scene,lead,outfit,off\nscene_a,lead_a,look\n",                      // a field short
        "scene,lead,outfit,off\nscene a,lead_a,look,-\n",                    // a bad scene id
        "scene,lead,outfit,off\nscene_a,lead-a,look,-\n",                    // a bad lead id
        "scene,lead,outfit,off\nscene_a,lead_a,-,-\n",                       // changes nothing
        "scene,lead,outfit,off\nscene_a,lead_a,-,coat||hat\n",               // an empty piece
        "scene,lead,outfit,off\nscene_a,lead_a,-,coat|coat\n",               // a piece twice
        "scene,lead,outfit,off\nscene_a,lead_a,-,a|b|c|d|e|f|g|h|i\n",      // too many pieces
        "scene,lead,outfit,off\nscene_a,lead_a,look,-\nscene_a,lead_a,-,hat\n", // a second row for one lead
    };
    for (const std::string_view csv : bad) {
        SceneOutfitTable t;
        t.rows.resize(1);
        std::string why;
        CHECK_FALSE(importSceneOutfits(csv, t, &why));
        CHECK(t.empty());
        CHECK_FALSE(why.empty());
    }
    // Eight pieces is the most.
    SceneOutfitTable eight;
    CHECK(importSceneOutfits("scene,lead,outfit,off\nscene_a,lead_a,-,a|b|c|d|e|f|g|h\n", eight, nullptr));
    REQUIRE(eight.rows.size() == 1);
    CHECK(eight.rows[0].off.size() == kMaxOutfitPiecesOff);
}

TEST_CASE("scene outfits: reading a scene's outfit allocates nothing") {
    SceneOutfitTable t;
    REQUIRE(importSceneOutfits(kOutfits, t, nullptr));
    const bool counting = ftcore_test::allocHookInstalled();
    const auto before = ftcore_test::allocStats().count;
    int off = 0;
    std::size_t lookLen = 0;
    const std::string_view scenes[] = {"scene_rain", "scene-ball", "scene_quiet"};
    const std::string_view leads[] = {"lead_a", "lead_b"};
    for (const std::string_view s : scenes) {
        for (const std::string_view l : leads) {
            const SceneOutfit* o = sceneOutfitFor(t, s, l);
            off += outfitPieceOff(o, "coat") ? 1 : 0;
            lookLen += sceneOutfitLook(o, "own").size();
        }
    }
    if (counting) CHECK(ftcore_test::allocStats().count == before);
    CHECK(off == 1);
    CHECK(lookLen > 0);
}
