// One shop per world (row 2.9): the shop places table (a world's one row, on a map, in reach), and the shop screen
// (buy rows from the stock, sell rows from what is carried, Leave; deals of one through Shop.h).
#include "ftcore/ShopPlaces.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <ostream>
#include <string>
#include <string_view>

using namespace ftcore;

namespace {

// Two made-up worlds on made-up maps.
WorldTable twoWorlds() {
    WorldTable w;
    WorldSpec a;
    a.id = "alpha";
    a.map = "World_A";
    a.grey = "Grey_A";
    WorldSpec b;
    b.id = "beta";
    b.map = "World_B";
    b.grey = "Grey_B";
    w.worlds.push_back(a);
    w.worlds.push_back(b);
    return w;
}

constexpr std::string_view kPlaces =
    "# made-up shops\n"
    "world,map,x,y,z,yaw\n"
    "alpha,Grey_A,100,200,5,90\n"
    "\n"
    "beta,Room_B1,10.5,-20,0,180\n";

// Two made-up items: a cheap one and a dear one.
ItemTable twoItems() {
    ItemTable t;
    ItemDef cheap;
    cheap.id.set("cheap_thing");
    cheap.hp = 10;
    cheap.buyPrice = 20;
    cheap.sellPrice = 10;
    ItemDef dear;
    dear.id.set("dear_thing");
    dear.hp = 50;
    dear.buyPrice = 100;
    dear.sellPrice = 50;
    REQUIRE(t.add(cheap));
    REQUIRE(t.add(dear));
    return t;
}

ShopStock bothStocked() {
    ShopStock s;
    REQUIRE(s.add("cheap_thing"));
    REQUIRE(s.add("dear_thing"));
    return s;
}

} // namespace

TEST_CASE("shop places: one row per world, on its map, in reach") {
    const WorldTable worlds = twoWorlds();
    ShopPlaceTable t;
    std::string error;
    REQUIRE_MESSAGE(importShopPlaces(kPlaces, worlds, t, &error), error);
    REQUIRE(t.places.size() == 2);
    CHECK(t.places[0].world == "alpha");
    CHECK(t.places[0].map == "Grey_A");
    CHECK(t.places[0].at[0] == doctest::Approx(100.0));
    CHECK(t.places[0].at[1] == doctest::Approx(200.0));
    CHECK(t.places[0].at[2] == doctest::Approx(5.0));
    CHECK(t.places[0].yaw == doctest::Approx(90.0));
    CHECK(t.places[1].map == "Room_B1");
    CHECK(t.places[1].at[0] == doctest::Approx(10.5));

    CHECK(shopPlaceOnMap(t, "Grey_A") == 0);
    CHECK(shopPlaceOnMap(t, "Room_B1") == 1);
    CHECK(shopPlaceOnMap(t, "Grey_B") == -1);

    const ShopPlace& p = t.places[0];
    CHECK(shopPlaceInReach(p, 100.0, 200.0, 5.0));
    CHECK(shopPlaceInReach(p, 102.0, 201.0, 6.0));           // 2.24 m across, 1 m up
    CHECK_FALSE(shopPlaceInReach(p, 103.0, 200.0, 5.0));     // 3 m across
    CHECK_FALSE(shopPlaceInReach(p, 100.0, 200.0, 8.0));     // 3 m up: a floor above
    CHECK(shopPlaceInReach(p, 100.0, 200.0 + kShopReach, 5.0 - kShopRise));

    // An empty text is an empty table.
    CHECK(importShopPlaces("", worlds, t, &error));
    CHECK(t.empty());
}

TEST_CASE("shop places: bad tables are refused whole") {
    const WorldTable worlds = twoWorlds();
    ShopPlaceTable t;
    std::string error;
    const auto refuses = [&](std::string_view csv, std::string_view why) {
        CAPTURE(csv);
        error.clear();
        CHECK_FALSE(importShopPlaces(csv, worlds, t, &error));
        CHECK(t.empty());
        CHECK_MESSAGE(error.find(why) != std::string::npos, error);
    };
    refuses("world,map,x,y,z\nalpha,Grey_A,1,2,3\n", "header");
    refuses("world,map,x,y,z,yaw\ngamma,Grey_A,1,2,3,0\n", "gamma is not in worlds.json");
    refuses("world,map,x,y,z,yaw\nWorld_A,Grey_A,1,2,3,0\n", "world");                       // a map name, not an id
    refuses("world,map,x,y,z,yaw\nalpha,Grey_A,1,2,3,0\nalpha,Room_A1,4,5,6,0\n", "second shop");
    refuses("world,map,x,y,z,yaw\nalpha,Grey A,1,2,3,0\n", "map");
    refuses("world,map,x,y,z,yaw\nalpha,Grey_A,1,two,3,0\n", "x, y, z");
    refuses("world,map,x,y,z,yaw\nalpha,Grey_A,1,2,3,400\n", "yaw");
    refuses("world,map,x,y,z,yaw\nalpha,Grey_A,1,2,3\n", "6 fields");
    // The line number names the bad row.
    refuses(std::string(kPlaces) + "alpha,Grey_A,1,2,3,0\n", "line 6");
}

TEST_CASE("shop screen: buy rows, sell rows, Leave; deals of one") {
    const ItemTable items = twoItems();
    const ShopStock stock = bothStocked();
    PartyProgress party;
    party.gold = 130;
    ShopScreen s;
    CHECK_FALSE(s.isOpen());
    s.open(stock, party.items, items);
    REQUIRE(s.isOpen());
    // Nothing carried: the two buy rows and Leave.
    REQUIRE(s.count() == 3);
    CHECK(s.row(0).kind == ShopRowKind::Buy);
    CHECK(s.row(0).id.view() == "cheap_thing");
    CHECK(s.row(0).price == 20);
    CHECK(s.row(1).id.view() == "dear_thing");
    CHECK(s.row(1).price == 100);
    CHECK(s.row(2).kind == ShopRowKind::Leave);
    CHECK(s.cursor() == 0);

    // Buy one dear thing: 100 gold out, one carried, a sell row (its sell price) before Leave.
    s.step(1);
    REQUIRE(s.cursor() == 1);
    ShopDeal d = s.deal(party, items, stock);
    CHECK(d.kind == ShopRowKind::Buy);
    CHECK(d.result == ShopResult::Ok);
    CHECK(d.id.view() == "dear_thing");
    CHECK(d.price == 100);
    CHECK(d.goldBefore == 130);
    CHECK(d.goldAfter == 30);
    CHECK_FALSE(d.closed);
    CHECK(party.gold == 30);
    CHECK(party.items.count("dear_thing") == 1);
    REQUIRE(s.count() == 4);
    CHECK(s.countOf(ShopRowKind::Buy) == 2);
    CHECK(s.countOf(ShopRowKind::Sell) == 1);
    CHECK(s.row(2).kind == ShopRowKind::Sell);
    CHECK(s.row(2).id.view() == "dear_thing");
    CHECK(s.row(2).price == 50);
    CHECK(s.isOpen());
    CHECK(s.cursor() == 1); // the cursor stays on its row

    // A second dear thing costs more than the 30 gold left: refused, nothing changes.
    d = s.deal(party, items, stock);
    CHECK(d.result == ShopResult::NotEnoughGold);
    CHECK(d.goldBefore == 30);
    CHECK(d.goldAfter == 30);
    CHECK(party.gold == 30);
    CHECK(party.items.count("dear_thing") == 1);

    // Sell it back: its sell price in, the sell row gone.
    REQUIRE(s.seek(ShopRowKind::Sell, "dear_thing"));
    d = s.deal(party, items, stock);
    CHECK(d.kind == ShopRowKind::Sell);
    CHECK(d.result == ShopResult::Ok);
    CHECK(d.price == 50);
    CHECK(d.goldAfter == 80);
    CHECK(party.gold == 80);
    CHECK(party.items.count("dear_thing") == 0);
    CHECK(s.count() == 3);
    CHECK(s.cursor() == 2); // kept in range: now Leave

    // Seek finds the first row of a kind (any id when none is named); none: false.
    CHECK(s.seek(ShopRowKind::Buy, ""));
    CHECK(s.cursor() == 0);
    CHECK_FALSE(s.seek(ShopRowKind::Sell, ""));
    CHECK_FALSE(s.seek(ShopRowKind::Buy, "no_such_thing"));

    // Stepping wraps both ways.
    s.step(-1);
    CHECK(s.cursor() == 2);
    s.step(1);
    CHECK(s.cursor() == 0);

    // Leave closes; a deal on a closed screen does nothing.
    REQUIRE(s.seek(ShopRowKind::Leave, ""));
    d = s.deal(party, items, stock);
    CHECK(d.kind == ShopRowKind::Leave);
    CHECK(d.closed);
    CHECK_FALSE(s.isOpen());
    d = s.deal(party, items, stock);
    CHECK(d.closed);
    CHECK(party.gold == 80);
}

TEST_CASE("shop screen: a carried item the shop doesn't stock can still be sold; an unpriced one is not listed") {
    const ItemTable items = twoItems();
    ShopStock onlyCheap;
    REQUIRE(onlyCheap.add("cheap_thing"));
    PartyProgress party;
    REQUIRE(party.items.add("dear_thing", 2) == 2);
    REQUIRE(party.items.add("odd_thing", 1) == 1); // in no item table: no price, no row
    ShopScreen s;
    s.open(onlyCheap, party.items, items);
    REQUIRE(s.count() == 3);
    CHECK(s.row(0).kind == ShopRowKind::Buy);
    CHECK(s.row(1).kind == ShopRowKind::Sell);
    CHECK(s.row(1).id.view() == "dear_thing");
    CHECK(s.row(2).kind == ShopRowKind::Leave);
    REQUIRE(s.seek(ShopRowKind::Sell, "dear_thing"));
    const ShopDeal d = s.deal(party, items, onlyCheap);
    CHECK(d.result == ShopResult::Ok);
    CHECK(party.gold == 50);
    CHECK(party.items.count("dear_thing") == 1);
    CHECK(s.countOf(ShopRowKind::Sell) == 1); // one still carried
}

TEST_CASE("shop places and screen: reach tests, opening, stepping and deals allocate nothing") {
    const WorldTable worlds = twoWorlds();
    ShopPlaceTable t;
    std::string error;
    REQUIRE_MESSAGE(importShopPlaces(kPlaces, worlds, t, &error), error);
    const ItemTable items = twoItems();
    const ShopStock stock = bothStocked();
    PartyProgress party;
    party.gold = 100000;
    ShopScreen s;
    if (!ftcore_test::allocHookInstalled()) return;
    const auto before = ftcore_test::allocStats().count;
    int near = 0;
    for (int i = 0; i < 50; ++i) {
        const int at = shopPlaceOnMap(t, "Grey_A");
        near += at >= 0 && shopPlaceInReach(t.places[static_cast<std::size_t>(at)], 100.05 + i * 0.1, 200.0, 5.0) ? 1 : 0;
        s.open(stock, party.items, items);
        s.step(1);
        (void)s.deal(party, items, stock);
        (void)s.seek(ShopRowKind::Sell, "");
        (void)s.deal(party, items, stock);
        (void)shopResultName(ShopResult::NotEnoughGold);
    }
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(near == 25); // 0.05 .. 2.45 m across
    CHECK(party.gold == 100000 - 50 * 50); // each round: buy one for 100, sell it back for 50
}
