// GreyLinks: off-mesh links for grey rooms' narrow doors and grey gates (made-up ids; figures only).
#include "ftcore/GreyLinks.h"

#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <cmath>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

const char* const kHeader = "room,anchor,host,w,d,h,pw,pd,ph,u,v,floor,openings,keeps,shape,scenes,build\n";

MassingBox box(const char* id, const char* kind, double cx, double cy, double sx, double sy, double z0, double z1, double rot = 0.0) {
    MassingBox b;
    b.id = id;
    b.kind = kind;
    b.cx = cx;
    b.cy = cy;
    b.sx = sx;
    b.sy = sy;
    b.z0 = z0;
    b.z1 = z1;
    b.rot = rot;
    return b;
}

struct Built {
    std::vector<GreyRoomRow> rows;
    GreyRooms rooms;
};

Built build(const std::string& body, const std::vector<MassingBox>& boxes) {
    Built b;
    std::string error;
    const bool ok = greyRoomsParse(std::string(kHeader) + body, b.rows, &error);
    INFO(error);
    REQUIRE(ok);
    greyRoomsBuild(b.rows, boxes, nullptr, b.rooms);
    return b;
}

// A 17 x 14 m host turned 238.41 degrees, with an 8 x 10 m room 1.342 m over its foot and a 1.00 m door on W1 that cuts
// 0.400 m of the host's wall. The figures are a real build's; the door's passage there is centred at (1703.052,
// 1504.068) and the point 0.5 m out past the host's face at (1703.649, 1503.701).
std::vector<MassingBox> turnedHost() { return {box("HOST-L", "slab", 1697.26, 1507.63, 17.0, 14.0, -0.46, 33.09, 238.41)}; }
const char* const kNarrowRow = "RM-01,-,HOST-L,-,-,-,8.00,10.00,2.80,0.00,1.60,host+1.342,door:W1:4.00:1.00:2.10:0:out,-,box,-,yes\n";

// A caller's heights: the inside end on the floor (the sill), the outside end on a top 0.249 m over the sill.
double stepOut(const void*, const GreyLinkEnd& e) { return e.start ? e.sill : e.sill + 0.249; }

} // namespace

TEST_CASE("a narrow carved door gets one link both ways, 0.5 m inside its room and 0.5 m out past its host's face") {
    const std::vector<MassingBox> boxes = turnedHost();
    const Built b = build(kNarrowRow, boxes);
    REQUIRE(b.rooms.plans[0].fate == GreyRoomFate::Carved);
    CHECK(b.rooms.plans[0].floor == doctest::Approx(0.882).epsilon(1e-9));
    GreyLinks out;
    greyLinks(b.rows, b.rooms, boxes, {}, nullptr, out);
    CHECK(out.doors == 1);
    CHECK(out.wide == 0);
    REQUIRE(out.links.size() == 1);
    const GreyLink& l = out.links[0];
    CHECK(l.kind == GreyLinkKind::Door);
    CHECK(l.twoWay);
    CHECK(l.index == 0);
    CHECK(l.opening == 0);
    CHECK(l.width == doctest::Approx(1.0));
    // Out: the point 0.5 m past the host's face on the door's centre line.
    CHECK(std::fabs(l.to[0] - 1703.649) < 0.002);
    CHECK(std::fabs(l.to[1] - 1503.701) < 0.002);
    // In: 0.7 m back from the passage's centre (0.5 m inside the room's face) along the same line.
    CHECK(std::fabs(l.from[0] - 1702.455) < 0.002);
    CHECK(std::fabs(l.from[1] - 1504.435) < 0.002);
    // 1.4 m apart: 0.5 in, the 0.4 m wall, 0.5 out.
    CHECK(std::hypot(l.to[0] - l.from[0], l.to[1] - l.from[1]) == doctest::Approx(1.4).epsilon(1e-6));
    // No height given: both ends at the sill.
    CHECK(l.from[2] == doctest::Approx(0.882).epsilon(1e-9));
    CHECK(l.to[2] == doctest::Approx(0.882).epsilon(1e-9));
}

TEST_CASE("each link end takes the caller's height") {
    const std::vector<MassingBox> boxes = turnedHost();
    const Built b = build(kNarrowRow, boxes);
    const GreyLinkHeight h{&stepOut, nullptr};
    GreyLinks out;
    greyLinks(b.rows, b.rooms, boxes, {}, &h, out);
    REQUIRE(out.links.size() == 1);
    CHECK(out.links[0].from[2] == doctest::Approx(0.882).epsilon(1e-9));
    CHECK(out.links[0].to[2] == doctest::Approx(0.882 + 0.249).epsilon(1e-9));
}

TEST_CASE("a door at least 1.44 m wide gets no link, and is counted wide") {
    const std::vector<MassingBox> boxes = turnedHost();
    const Built b = build("RM-01,-,HOST-L,-,-,-,8.00,10.00,2.80,0.00,1.60,host+1.342,door:W1:4.00:3.00:2.10:0:out,-,box,-,yes\n", boxes);
    if (b.rooms.plans[0].fate != GreyRoomFate::Carved) MESSAGE(b.rooms.plans[0].why);
    REQUIRE(b.rooms.plans[0].fate == GreyRoomFate::Carved);
    GreyLinks out;
    greyLinks(b.rows, b.rooms, boxes, {}, nullptr, out);
    CHECK(out.doors == 1);
    CHECK(out.wide == 1);
    CHECK(out.links.empty());
    // Just under the line: a link.
    const Built under =
        build("RM-01,-,HOST-L,-,-,-,8.00,10.00,2.80,0.00,1.60,host+1.342,door:W1:4.00:1.43:2.10:0:out,-,box,-,yes\n", boxes);
    GreyLinks out2;
    greyLinks(under.rows, under.rooms, boxes, {}, nullptr, out2);
    CHECK(out2.wide == 0);
    CHECK(out2.links.size() == 1);
}

TEST_CASE("a shell's narrow door reaches 0.5 m past its own wall") {
    const std::vector<MassingBox> boxes = {box("ANC-A", "interior", 50.0, 50.0, 6.0, 8.0, 2.0, 5.0)};
    const Built b = build("RM-02,ANC-A,none,6,8,3,-,-,-,-,-,anchor,door:U1:4:1.0:2.2:0.3:out,-,box,-,yes\n", boxes);
    REQUIRE(b.rooms.plans[0].fate == GreyRoomFate::Shell);
    const GreyRoomPlan& p = b.rooms.plans[0];
    GreyLinks out;
    greyLinks(b.rows, b.rooms, boxes, {}, nullptr, out);
    REQUIRE(out.links.size() == 1);
    const GreyLink& l = out.links[0];
    const double c = std::cos(p.rot * 3.14159265358979323846 / 180.0), s = std::sin(p.rot * 3.14159265358979323846 / 180.0);
    // In the room's frame: u 3 - 0.5 inside, 3 + kGreyRoomWall + 0.5 outside, on w 0.
    CHECK(l.from[0] == doctest::Approx(p.cx + 2.5 * c));
    CHECK(l.from[1] == doctest::Approx(p.cy + 2.5 * s));
    CHECK(l.to[0] == doctest::Approx(p.cx + (3.0 + kGreyRoomWall + 0.5) * c));
    CHECK(l.to[1] == doctest::Approx(p.cy + (3.0 + kGreyRoomWall + 0.5) * s));
    // The sill is the floor plus the opening's foot.
    CHECK(l.from[2] == doctest::Approx(p.floor + 0.3));
}

TEST_CASE("a door that leads nowhere, or a ceiling stair, gets no link") {
    const std::vector<MassingBox> boxes = turnedHost();
    const Built none = build("RM-01,-,HOST-L,-,-,-,8.00,10.00,2.80,0.00,1.60,host+1.342,door:W1:4.00:1.00:2.10:0:none,-,box,-,yes\n", boxes);
    GreyLinks a;
    greyLinks(none.rows, none.rooms, boxes, {}, nullptr, a);
    CHECK(a.doors == 0);
    CHECK(a.links.empty());
    const Built up = build("RM-01,-,HOST-L,-,-,-,8.00,10.00,2.80,0.00,1.60,host+1.342,stair:ceiling:4:8:1.2:2:none,-,box,-,yes\n", boxes);
    GreyLinks c;
    greyLinks(up.rows, up.rooms, boxes, {}, nullptr, c);
    CHECK(c.doors == 0);
    CHECK(c.links.empty());
}

TEST_CASE("a gate gets one link from its dry side to its far side, one way") {
    // A 4 x 1 m gate row turned 90 degrees: its W sides face plan -x and +x.
    const std::vector<MassingBox> boxes = {box("GATE-A", "grey_door", 10.0, 20.0, 4.0, 1.0, 3.0, 6.0, 90.0)};
    GreyLinks out;
    greyLinks({}, GreyRooms{}, boxes, {GreyGate{0, GreyFace::W0}}, nullptr, out);
    REQUIRE(out.links.size() == 1);
    const GreyLink& l = out.links[0];
    CHECK(l.kind == GreyLinkKind::Gate);
    CHECK_FALSE(l.twoWay);
    CHECK(l.width == doctest::Approx(4.0));
    // The dry side W0 is the box's -v: plan +x at a turn of 90. Each end 0.5 m past its face.
    CHECK(l.from[0] == doctest::Approx(11.0));
    CHECK(l.from[1] == doctest::Approx(20.0));
    CHECK(l.to[0] == doctest::Approx(9.0));
    CHECK(l.to[1] == doctest::Approx(20.0));
    CHECK(l.from[2] == doctest::Approx(3.0));
    CHECK(l.to[2] == doctest::Approx(3.0));
    // The other way round from the other side.
    GreyLinks back;
    greyLinks({}, GreyRooms{}, boxes, {GreyGate{0, GreyFace::W1}}, nullptr, back);
    REQUIRE(back.links.size() == 1);
    CHECK(back.links[0].from[0] == doctest::Approx(9.0));
    CHECK(back.links[0].to[0] == doctest::Approx(11.0));
}

TEST_CASE("a gate with no box or no wall side is skipped and counted") {
    const std::vector<MassingBox> boxes = {box("GATE-A", "grey_door", 10.0, 20.0, 4.0, 1.0, 3.0, 6.0)};
    GreyLinks out;
    greyLinks({}, GreyRooms{}, boxes, {GreyGate{5, GreyFace::W0}, GreyGate{0, GreyFace::Floor}}, nullptr, out);
    CHECK(out.links.empty());
    CHECK(out.gatesSkipped == 2);
}

TEST_CASE("doors come before gates, each in table order") {
    std::vector<MassingBox> boxes = turnedHost();
    boxes.push_back(box("GATE-A", "grey_door", 10.0, 20.0, 4.0, 1.0, 3.0, 6.0));
    const Built b = build(kNarrowRow, boxes);
    GreyLinks out;
    greyLinks(b.rows, b.rooms, boxes, {GreyGate{1, GreyFace::U1}}, nullptr, out);
    REQUIRE(out.links.size() == 2);
    CHECK(out.links[0].kind == GreyLinkKind::Door);
    CHECK(out.links[1].kind == GreyLinkKind::Gate);
    // U1 dry at a turn of 0: from +x to -x, each 0.5 m past a 4 m box's faces.
    CHECK(out.links[1].from[0] == doctest::Approx(12.5));
    CHECK(out.links[1].to[0] == doctest::Approx(7.5));
}
