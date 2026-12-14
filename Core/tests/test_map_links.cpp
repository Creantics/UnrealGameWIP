#include "ftcore/MapLinks.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <string_view>

using namespace ftcore;

namespace {

// Two made-up worlds: "alpha" (its grey map Grey_A, a 1000 m plan) and "beta" (Grey_B, built on a 4000 m plan).
WorldTable twoWorlds() {
    WorldTable w;
    WorldSpec a;
    a.id = "alpha";
    a.map = "World_A";
    a.grey = "Grey_A";
    a.side = 1000.f;
    WorldSpec b;
    b.id = "beta";
    b.map = "World_B";
    b.grey = "Grey_B";
    b.side = 1000.f;
    b.greySide = 4000.f;
    w.worlds.push_back(a);
    w.worlds.push_back(b);
    return w;
}

constexpr std::string_view kMaps =
    "# made-up maps\n"
    "map,world,side,station\n"
    "Room_A1,alpha,60,\n"
    "Station_A,alpha,200,sta\n"
    "Station_B,beta,200,stb\n";

constexpr std::string_view kLinks =
    "link,kind,from_map,at_x,at_y,at_z,at_r,host,to_map,to_x,to_y,to_z,to_yaw,open,back\n"
    "a_room_in,door,Grey_A,100,200,5,,BOX-1,Room_A1,30,4,0.5,90,,a_room_out\n"
    "a_room_out,door,Room_A1,30,2,0.5,2,,Grey_A,100,198,5,270,,a_room_in\n"
    "a_sta_down,stair,Grey_A,300,300,4,,,Station_A,100,20,-8,0,,a_sta_up\n"
    "a_sta_up,stair,Station_A,100,18,-8,,,Grey_A,300,298,4,180,,a_sta_down\n"
    "a_cellar,door,Grey_A,50,50,0,,,Room_A1,1,1,0,0,sf.key,\n"
    "sta_plat,platform,Station_A,100,60,-8,3,,Station_A,100,62,-8,0,,\n"
    "stb_plat,platform,Station_B,90,60,-8,3,,Station_B,90,62,-8,0,!sf.fold,\n";

constexpr std::string_view kPlaces =
    "scene,beat,step,map,x,y,z,yaw\n"
    "s01,,,Room_A1,30,10,0.5,0\n"
    "s02,4,1,Grey_B,1200,800,3,45\n"
    "s03,,,Room_A1,5,5,0,0\n"
    "s03,7,,Station_B,20,20,1,90\n";

struct Flags {
    bool key = false;
    bool fold = false;
};

MapFlagState readFlag(const void* ctx, std::string_view flag) {
    const Flags& f = *static_cast<const Flags*>(ctx);
    if (flag == "sf.key") return f.key ? MapFlagState::Set : MapFlagState::Unset;
    if (flag == "sf.fold") return f.fold ? MapFlagState::Set : MapFlagState::Unset;
    return MapFlagState::Unknown;
}

MapLinkTable load() {
    MapLinkTable t;
    std::string error;
    const bool ok = importMapLinks(kLinks, kMaps, kPlaces, twoWorlds(), t, &error);
    INFO(error);
    REQUIRE(ok);
    return t;
}

// Imports `links` with the fixture maps and no places; returns the error ("" when it loads).
std::string refusal(std::string_view links) {
    MapLinkTable t;
    std::string error;
    const bool ok = importMapLinks(links, kMaps, "", twoWorlds(), t, &error);
    if (ok) return std::string();
    CHECK(t.empty()); // all or nothing
    return error;
}

const std::string kHead = "link,kind,from_map,at_x,at_y,at_z,at_r,host,to_map,to_x,to_y,to_z,to_yaw,open,back\n";

} // namespace

TEST_CASE("map links: a door at its mark opens its target map at its start") {
    const MapLinkTable t = load();
    CHECK(t.links.size() == 7);
    CHECK(t.maps.size() == 3);
    const int i = mapLinkAt(t, "Grey_A", 100.8, 200.5, 5.3);
    REQUIRE(i >= 0);
    const MapLink& k = t.links[static_cast<std::size_t>(i)];
    CHECK(k.id == "a_room_in");
    CHECK(k.kind == MapLinkKind::Door);
    CHECK(mapLinkOpen(k, MapFlagRead{}));
    CHECK(k.to.map == "Room_A1");
    CHECK(k.to.at.x == doctest::Approx(30.0));
    CHECK(k.to.at.yaw == doctest::Approx(90.0));
    // The target is a small map: its world and plan side come from the maps table.
    MapInfo info;
    REQUIRE(mapInfo(t, twoWorlds(), k.to.map, info));
    CHECK(info.world == 0);
    CHECK(info.side == doctest::Approx(60.0));
    // Out of reach across, or a floor above: no link.
    CHECK(mapLinkAt(t, "Grey_A", 102.0, 200.0, 5.0) == -1);
    CHECK(mapLinkAt(t, "Grey_A", 100.0, 200.0, 9.0) == -1);
    // The same point on another map: no link.
    CHECK(mapLinkAt(t, "Grey_B", 100.0, 200.0, 5.0) == -1);
    // The walker's engine point turns back into the plan point the link is written in, through the target's start.
    const EngineStart e = planStartToEngine(k.to.at, info.side);
    double x = 0.0, y = 0.0, z = 0.0;
    mapPlanFromEngine(e.x, e.y, e.z, info.side, x, y, z);
    CHECK(x == doctest::Approx(k.to.at.x));
    CHECK(y == doctest::Approx(k.to.at.y));
    CHECK(z == doctest::Approx(k.to.at.z));
}

TEST_CASE("map links: the way back leads to the door it came through") {
    const MapLinkTable t = load();
    const int in = t.findLink("a_room_in");
    REQUIRE(in >= 0);
    const MapLink& door = t.links[static_cast<std::size_t>(in)];
    REQUIRE(door.backIndex >= 0);
    const MapLink& back = t.links[static_cast<std::size_t>(door.backIndex)];
    CHECK(back.id == "a_room_out");
    CHECK(back.fromMap == door.to.map);
    CHECK(back.to.map == door.fromMap);
    // Standing at the arrival start, the way back is within reach (its own at_r of 2 m).
    CHECK(mapLinkAt(t, door.to.map, door.to.at.x, door.to.at.y, door.to.at.z) == door.backIndex);
    // And it points back again.
    CHECK(back.backIndex == in);
    // A world map gives its world's own side: the grey map built on 4000 m.
    MapInfo info;
    REQUIRE(mapInfo(t, twoWorlds(), "Grey_B", info));
    CHECK(info.world == 1);
    CHECK(info.side == doctest::Approx(4000.0));
}

TEST_CASE("map links: a door closed by a flag opens once the flag is set") {
    const MapLinkTable t = load();
    const int i = mapLinkAt(t, "Grey_A", 50.0, 50.0, 0.0);
    REQUIRE(i >= 0);
    const MapLink& k = t.links[static_cast<std::size_t>(i)];
    CHECK(k.id == "a_cellar");
    Flags flags;
    const MapFlagRead read{&readFlag, &flags};
    CHECK_FALSE(mapLinkOpen(k, read));
    flags.key = true;
    CHECK(mapLinkOpen(k, read));
    // A '!flag' link is open until the flag is set.
    const MapLink& plat = t.links[static_cast<std::size_t>(t.findLink("stb_plat"))];
    flags.fold = false;
    CHECK(mapLinkOpen(plat, read));
    flags.fold = true;
    CHECK_FALSE(mapLinkOpen(plat, read));
    // A flag the story does not know keeps the link closed; so does no flag reader at all.
    MapLink unknown = k;
    unknown.openFlag = "sf.nobody";
    CHECK_FALSE(mapLinkOpen(unknown, read));
    CHECK_FALSE(mapLinkOpen(k, MapFlagRead{}));
}

TEST_CASE("map links: fast travel lists the open stops by world and flag") {
    const MapLinkTable t = load();
    Flags flags;
    const MapFlagRead read{&readFlag, &flags};
    std::uint16_t stops[8] = {};
    // Only world alpha open: its stop alone.
    std::size_t n = mapTravelStops(t, twoWorlds(), 0x1u, read, stops, 8);
    REQUIRE(n == 1);
    CHECK(t.links[stops[0]].id == "sta_plat");
    // Both worlds open, before the fold: both stops, in table order.
    n = mapTravelStops(t, twoWorlds(), 0x3u, read, stops, 8);
    REQUIRE(n == 2);
    CHECK(t.links[stops[0]].id == "sta_plat");
    CHECK(t.links[stops[1]].id == "stb_plat");
    // After the fold the second world's stop shuts.
    flags.fold = true;
    n = mapTravelStops(t, twoWorlds(), 0x3u, read, stops, 8);
    REQUIRE(n == 1);
    CHECK(t.links[stops[0]].id == "sta_plat");
    // A stop's arrival is on its own map, and its map is a station's.
    const MapLink& s = t.links[stops[0]];
    CHECK(s.to.map == s.fromMap);
    MapInfo info;
    REQUIRE(mapInfo(t, twoWorlds(), s.fromMap, info));
    REQUIRE(info.station >= 0);
    CHECK(t.maps[static_cast<std::size_t>(info.station)].station == "sta");
    // The capacity is kept.
    flags.fold = false;
    CHECK(mapTravelStops(t, twoWorlds(), 0x3u, read, stops, 1) == 1);
}

TEST_CASE("map links: the stop list picks another open stop and rides to it") {
    MapTravelPicker p;
    const std::uint16_t three[] = {5, 6, 9};
    // At stop 6: the cursor starts on 5, steps over 6 to 9, and wraps back to 5.
    REQUIRE(p.open(6, three, 3));
    CHECK(p.isOpen());
    CHECK(p.stop(p.cursor()) == 5);
    p.step(1);
    CHECK(p.stop(p.cursor()) == 9);
    p.step(1);
    CHECK(p.stop(p.cursor()) == 5);
    p.step(-1);
    CHECK(p.stop(p.cursor()) == 9);
    CHECK(p.pick() == 9);
    CHECK_FALSE(p.isOpen());
    CHECK(p.pick() == -1);
    // Only the rider's own stop open: nothing to ride to.
    const std::uint16_t one[] = {6};
    CHECK_FALSE(p.open(6, one, 1));
    CHECK_FALSE(p.isOpen());
    // Closed by walking away: no ride.
    REQUIRE(p.open(5, three, 3));
    p.close();
    CHECK(p.pick() == -1);
}

TEST_CASE("map links: a scene or a step starts at its own place in any map") {
    const MapLinkTable t = load();
    const MapPlace* p = mapScenePlace(t, "s01", -1, -1);
    REQUIRE(p);
    CHECK(p->map == "Room_A1");
    // Any beat and step of s01 takes the scene's row.
    p = mapScenePlace(t, "s01", 3, 2);
    REQUIRE(p);
    CHECK(p->map == "Room_A1");
    // s02's beat 4 step 1 has its own row in the other world; its scene has none, so other steps have no place here,
    // nor the same step index of another beat.
    p = mapScenePlace(t, "s02", 4, 1);
    REQUIRE(p);
    CHECK(p->map == "Grey_B");
    CHECK(p->at.yaw == doctest::Approx(45.0));
    CHECK(mapScenePlace(t, "s02", 4, 0) == nullptr);
    CHECK(mapScenePlace(t, "s02", 5, 1) == nullptr);
    CHECK(mapScenePlace(t, "s02", -1, -1) == nullptr);
    CHECK(mapScenePlace(t, "s99", -1, -1) == nullptr);
    // s03's beat 7 (every step of it) has its own row; its other beats take the scene's.
    p = mapScenePlace(t, "s03", 7, 0);
    REQUIRE(p);
    CHECK(p->map == "Station_B");
    p = mapScenePlace(t, "s03", 7, 3);
    REQUIRE(p);
    CHECK(p->map == "Station_B");
    p = mapScenePlace(t, "s03", 6, 0);
    REQUIRE(p);
    CHECK(p->map == "Room_A1");
}

TEST_CASE("map links: a bad row is refused with its line and reason") {
    // The good table loads.
    CHECK(refusal(kLinks) == "");
    // A way back that does not point back.
    CHECK(refusal(kHead + "x_in,door,Grey_A,1,1,0,,,Room_A1,1,1,0,0,,x_out\n"
                          "x_out,door,Room_A1,1,1,0,,,Grey_B,1,1,0,0,,x_in\n")
              .find("links table line 2: back x_out does not point back") != std::string::npos);
    // A way back that is not in the table.
    CHECK(refusal(kHead + "x_in,door,Grey_A,1,1,0,,,Room_A1,1,1,0,0,,x_gone\n").find("back x_gone is not a link") != std::string::npos);
    // A map nobody knows.
    CHECK(refusal(kHead + "x_in,door,Grey_A,1,1,0,,,Room_Z9,1,1,0,0,,\n").find("line 2: map Room_Z9 is neither") != std::string::npos);
    // A bad kind, a bad number, a reach out of range, a door to its own map, a platform with a way back.
    CHECK(refusal(kHead + "x_in,hatch,Grey_A,1,1,0,,,Room_A1,1,1,0,0,,\n").find("kind 'hatch'") != std::string::npos);
    CHECK(refusal(kHead + "x_in,door,Grey_A,1,nan,0,,,Room_A1,1,1,0,0,,\n").find("at_x, at_y or at_z") != std::string::npos);
    CHECK(refusal(kHead + "x_in,door,Grey_A,1,1,0,40,,Room_A1,1,1,0,0,,\n").find("at_r '40'") != std::string::npos);
    CHECK(refusal(kHead + "x_in,door,Grey_A,1,1,0,,,Grey_A,1,1,0,0,,\n").find("must lead to another map") != std::string::npos);
    CHECK(refusal(kHead + "x_p,platform,Station_A,1,1,0,,,Station_A,1,1,0,0,,x_in\n").find("a platform has no way back") != std::string::npos);
    // A yaw out of range, a bad flag, a doubled id, a short row, a wrong header.
    CHECK(refusal(kHead + "x_in,door,Grey_A,1,1,0,,,Room_A1,1,1,0,400,,\n").find("yaw") != std::string::npos);
    CHECK(refusal(kHead + "x_in,door,Grey_A,1,1,0,,,Room_A1,1,1,0,0,!,\n").find("open '!'") != std::string::npos);
    CHECK(refusal(kHead + "x_in,door,Grey_A,1,1,0,,,Room_A1,1,1,0,0,,\nx_in,door,Grey_A,2,2,0,,,Room_A1,1,1,0,0,,\n")
              .find("line 3: link x_in given twice") != std::string::npos);
    CHECK(refusal(kHead + "x_in,door,Grey_A,1,1,0\n").find("want 15 columns, got 6") != std::string::npos);
    CHECK(refusal("link,kind,from\nx_in,door,Grey_A\n").find("links table line 1: the header is not") != std::string::npos);
    // The maps table: a world that is not one, a world's own map, a side out of range.
    MapLinkTable t;
    std::string error;
    CHECK_FALSE(importMapLinks("", "map,world,side,station\nRoom_Q,gamma,60,\n", "", twoWorlds(), t, &error));
    CHECK(error.find("maps table line 2: world 'gamma'") != std::string::npos);
    CHECK_FALSE(importMapLinks("", "map,world,side,station\nGrey_A,alpha,60,\n", "", twoWorlds(), t, &error));
    CHECK(error.find("is a world's own map") != std::string::npos);
    CHECK_FALSE(importMapLinks("", "map,world,side,station\nRoom_Q,alpha,5,\n", "", twoWorlds(), t, &error));
    CHECK(error.find("side '5'") != std::string::npos);
    // The places table: a step out of range, a step with no beat, a beat out of range, a doubled row, an unknown map,
    // the old header with no beat column.
    const std::string ph = "scene,beat,step,map,x,y,z,yaw\n";
    CHECK_FALSE(importMapLinks("", kMaps, ph + "s01,0,64,Room_A1,1,1,0,0\n", twoWorlds(), t, &error));
    CHECK(error.find("places table line 2: step '64'") != std::string::npos);
    CHECK_FALSE(importMapLinks("", kMaps, ph + "s01,,2,Room_A1,1,1,0,0\n", twoWorlds(), t, &error));
    CHECK(error.find("step 2 has no beat") != std::string::npos);
    CHECK_FALSE(importMapLinks("", kMaps, ph + "s01,4096,,Room_A1,1,1,0,0\n", twoWorlds(), t, &error));
    CHECK(error.find("beat '4096'") != std::string::npos);
    CHECK_FALSE(importMapLinks("", kMaps, ph + "s01,,,Room_A1,1,1,0,0\ns01,,,Room_A1,2,2,0,0\n", twoWorlds(), t, &error));
    CHECK(error.find("scene s01 given twice") != std::string::npos);
    CHECK_FALSE(importMapLinks("", kMaps, ph + "s01,2,1,Room_A1,1,1,0,0\ns01,2,1,Room_A1,2,2,0,0\n", twoWorlds(), t, &error));
    CHECK(error.find("scene s01 beat 2 step 1 given twice") != std::string::npos);
    CHECK(importMapLinks("", kMaps, ph + "s01,2,1,Room_A1,1,1,0,0\ns01,3,1,Room_A1,2,2,0,0\n", twoWorlds(), t, &error));
    CHECK_FALSE(importMapLinks("", kMaps, ph + "s01,,,Nowhere,1,1,0,0\n", twoWorlds(), t, &error));
    CHECK(error.find("map Nowhere is neither") != std::string::npos);
    CHECK_FALSE(importMapLinks("", kMaps, "scene,step,map,x,y,z,yaw\ns01,,Room_A1,1,1,0,0\n", twoWorlds(), t, &error));
    CHECK(error.find("places table line 1: the header is not") != std::string::npos);
    // Three empty tables load as an empty table.
    CHECK(importMapLinks("", "", "", twoWorlds(), t, &error));
    CHECK(t.empty());
}

TEST_CASE("map links: the places table's ring column is read when its header names it, and old tables read as before") {
    MapLinkTable t;
    std::string error;
    const std::string rh = "# a comment first\nscene,beat,step,map,x,y,z,yaw,ring\n";
    REQUIRE(importMapLinks("", kMaps, rh + "s01,2,0,Room_A1,1,1,0.5,0,11.5\ns01,3,0,Room_A1,2,2,0,0,\n", twoWorlds(), t, &error));
    const MapScenePlace* sized = mapScenePlaceRow(t, "s01", 2, 0);
    REQUIRE(sized);
    CHECK(sized->ring == doctest::Approx(11.5));
    CHECK(sized->place.at.z == doctest::Approx(0.5));
    CHECK(mapScenePlace(t, "s01", 2, 0) == &sized->place);
    const MapScenePlace* unsized = mapScenePlaceRow(t, "s01", 3, 0);
    REQUIRE(unsized);
    CHECK(unsized->ring == doctest::Approx(0.0)); // an empty cell: no ring
    CHECK(mapScenePlaceRow(t, "s01", 4, 0) == nullptr);
    // The old 8-column table: every row without a ring.
    const MapLinkTable old = load();
    for (const MapScenePlace& p : old.places) CHECK(p.ring == doctest::Approx(0.0));
    // Refused: a ring under 6 or over 80, one that is not a number, a 9-column row under the old header, an 8-column row
    // under the new.
    CHECK_FALSE(importMapLinks("", kMaps, rh + "s01,2,0,Room_A1,1,1,0,0,5.9\n", twoWorlds(), t, &error));
    CHECK(error.find("ring '5.9' is not 6 to 80") != std::string::npos);
    CHECK_FALSE(importMapLinks("", kMaps, rh + "s01,2,0,Room_A1,1,1,0,0,80.5\n", twoWorlds(), t, &error));
    CHECK_FALSE(importMapLinks("", kMaps, rh + "s01,2,0,Room_A1,1,1,0,0,wide\n", twoWorlds(), t, &error));
    CHECK_FALSE(importMapLinks("", kMaps, "scene,beat,step,map,x,y,z,yaw\ns01,2,0,Room_A1,1,1,0,0,11\n", twoWorlds(), t, &error));
    CHECK(error.find("want 8 columns, got 9") != std::string::npos);
    CHECK_FALSE(importMapLinks("", kMaps, rh + "s01,2,0,Room_A1,1,1,0,0\n", twoWorlds(), t, &error));
    CHECK(error.find("want 9 columns, got 8") != std::string::npos);
}

TEST_CASE("map links: a step's next place is the scene's next row on the same map") {
    MapLinkTable t;
    const auto row = [&t](const char* scene, int beat, int step, const char* map, double x) {
        MapScenePlace p;
        p.scene = scene;
        p.beat = beat;
        p.step = step;
        p.place.map = map;
        p.place.at.x = x;
        t.places.push_back(p);
    };
    row("s05", -1, -1, "Grey_A", 1.0); // the scene's start
    row("s05", 2, 1, "Grey_A", 3.0);
    row("s05", 2, -1, "Grey_A", 2.0); // beat 2's start, before its steps whatever the row order
    row("s05", 4, 0, "Grey_B", 9.0);  // another map
    row("s05", 6, 0, "Grey_A", 6.0);
    row("s06", 0, 0, "Grey_A", 7.0);  // another scene
    const MapPlace* p = mapNextScenePlace(t, "s05", 1, 0, "Grey_A");
    REQUIRE(p);
    CHECK(p->at.x == doctest::Approx(2.0));
    p = mapNextScenePlace(t, "s05", 2, -1, "Grey_A");
    REQUIRE(p);
    CHECK(p->at.x == doctest::Approx(3.0));
    // Past beat 2 step 1, the other map's row is passed over for the next row on this one.
    p = mapNextScenePlace(t, "s05", 2, 1, "Grey_A");
    REQUIRE(p);
    CHECK(p->at.x == doctest::Approx(6.0));
    p = mapNextScenePlace(t, "s05", 2, 1, "Grey_B");
    REQUIRE(p);
    CHECK(p->at.x == doctest::Approx(9.0));
    // From the scene's start the next is beat 2's own row.
    p = mapNextScenePlace(t, "s05", -1, -1, "Grey_A");
    REQUIRE(p);
    CHECK(p->at.x == doctest::Approx(2.0));
    // None left, another scene's rows don't count, nor an unknown scene.
    CHECK(mapNextScenePlace(t, "s05", 6, 0, "Grey_A") == nullptr);
    CHECK(mapNextScenePlace(t, "s06", 0, 0, "Grey_A") == nullptr);
    CHECK(mapNextScenePlace(t, "s99", -1, -1, "Grey_A") == nullptr);
}

TEST_CASE("map links: the folder a launch reads (the switch, the project's own folder, or none)") {
    using ftcore::MapLinksFrom;
    // The switch wins, whether or not the project's folder is there.
    CHECK(ftcore::mapLinksFrom(true, "D:/somewhere/links", true) == MapLinksFrom::Switch);
    CHECK(ftcore::mapLinksFrom(true, "links_x", false) == MapLinksFrom::Switch);
    // A plain launch, or an empty switch: the project's folder when it is there.
    CHECK(ftcore::mapLinksFrom(false, "", true) == MapLinksFrom::ProjectFolder);
    CHECK(ftcore::mapLinksFrom(true, "", true) == MapLinksFrom::ProjectFolder);
    // Neither: no links.
    CHECK(ftcore::mapLinksFrom(false, "", false) == MapLinksFrom::None);
    CHECK(ftcore::mapLinksFrom(true, "", false) == MapLinksFrom::None);
    CHECK(std::string(ftcore::kMapLinksDefaultDir) == "Data/Links");
}