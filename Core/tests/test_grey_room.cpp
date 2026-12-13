// GreyRoom: rooms for the grey build, carved into a host box or drawn as a shell (made-up ids and numbers only).
#include "ftcore/GreyRoom.h"
#include "ftcore/Greybox.h"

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

// A 20 x 30 x 10 m host at the origin, and an anchor row for a shell elsewhere.
std::vector<MassingBox> world() {
    return {box("HOST-A", "slab", 0.0, 0.0, 20.0, 30.0, 0.0, 10.0), box("ANC-A", "interior", 50.0, 50.0, 6.0, 8.0, 2.0, 5.0),
            box("ANC-B", "interior", 3.0, -2.0, 8.0, 10.0, 1.0, 4.0)};
}

std::vector<GreyRoomRow> rows(const std::string& body) {
    std::vector<GreyRoomRow> out;
    std::string error;
    const bool ok = greyRoomsParse(std::string(kHeader) + body, out, &error);
    INFO(error);
    REQUIRE(ok);
    return out;
}

GreyRooms build(const std::string& body, const std::vector<MassingBox>& boxes, const GreyGround* ground = nullptr) {
    GreyRooms out;
    greyRoomsBuild(rows(body), boxes, ground, out);
    return out;
}

// A carved room: 8 x 10 x 3 m, centred in HOST-A, floor 1 m over its foot, with the given openings.
std::string carvedRow(const char* id, const char* openings, const char* uv = "-,-", const char* floor = "host+1") {
    return std::string(id) + ",-,HOST-A,8,10,3,-,-,-," + uv + "," + floor + "," + openings + ",-,box,-,yes\n";
}

bool solidAt(const GreyRooms& r, double x, double y, double z) {
    for (const GreyPiece& p : r.pieces)
        if (p.kind == GreyPieceKind::Solid && interiorBoxHolds(p.box, x, y, z)) return true;
    return false;
}

double solidVolume(const GreyRooms& r) {
    double v = 0.0;
    for (const GreyPiece& p : r.pieces)
        if (p.kind == GreyPieceKind::Solid) v += p.box.sx * p.box.sy * (p.box.z1 - p.box.z0);
    return v;
}

bool contains(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

} // namespace

TEST_CASE("grey room 1: a good row is read field by field") {
    const auto r = rows("RM-01,ANC-B,HOST-A,8,10,-,-,-,3.5,-,-,anchor,door:U1:5:1.6:2.2:0:out;stair:ceiling:4:8:1.2:2:none:RUN-A,"
                        "POST-B;POST-A,box,1-01;1-02,yes\n");
    REQUIRE(r.size() == 1);
    CHECK(r[0].room == "RM-01");
    CHECK(r[0].anchor == "ANC-B");
    CHECK(r[0].host == "HOST-A");
    CHECK(r[0].hasRec[0]);
    CHECK(r[0].rec[1] == doctest::Approx(10.0));
    CHECK_FALSE(r[0].hasRec[2]);
    CHECK(r[0].hasProp[2]);
    CHECK(r[0].prop[2] == doctest::Approx(3.5));
    CHECK(r[0].floorRef == GreyFloorRef::Anchor);
    REQUIRE(r[0].openings.size() == 2);
    CHECK(r[0].openings[0].kind == GreyOpeningKind::Door);
    CHECK(r[0].openings[0].face == GreyFace::U1);
    CHECK(r[0].openings[0].b == doctest::Approx(1.6));
    CHECK(r[0].openings[0].lead == GreyLead::Out);
    CHECK(r[0].openings[1].kind == GreyOpeningKind::Stair);
    CHECK(r[0].openings[1].lead == GreyLead::None);
    CHECK(r[0].openings[1].uses == "RUN-A");
    REQUIRE(r[0].keeps.size() == 2);
    CHECK(r[0].keeps[0] == "POST-A"); // sorted
    CHECK(r[0].scenes.size() == 2);
    CHECK(r[0].line == 2);
}

TEST_CASE("grey room 2: the parser refuses a bad id, a twice-used id, a short row, an unknown kind or face, a non-number") {
    std::vector<GreyRoomRow> out;
    std::string error;
    const std::string good = "-,HOST-A,8,10,3,-,-,-,-,-,host+0,-,-,box,-,yes\n";
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "ROOM-1," + good, out, &error));
    CHECK(contains(error, "RM-"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01," + good + "RM-01," + good, out, &error));
    CHECK(contains(error, "used twice"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01,-,HOST-A,8\n", out, &error));
    CHECK(contains(error, "17 columns"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01,-,HOST-A,8,10,3,-,-,-,-,-,host+0,hatch:U1:5:1:2:0:out,-,box,-,yes\n", out, &error));
    CHECK(contains(error, "kind"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01,-,HOST-A,8,10,3,-,-,-,-,-,host+0,door:Q:5:1:2:0:out,-,box,-,yes\n", out, &error));
    CHECK(contains(error, "face"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01,-,HOST-A,8,ten,3,-,-,-,-,-,host+0,-,-,box,-,yes\n", out, &error));
    CHECK(contains(error, "number"));
    CHECK_FALSE(greyRoomsParse("room,host\nRM-01,HOST-A\n", out, &error));
    CHECK(contains(error, "header"));
}

TEST_CASE("grey room 3: each dimension on record, else proposed and marked; neither refuses with the dimension named") {
    const auto boxes = world();
    const GreyRooms a = build("RM-01,-,HOST-A,8,10,3,-,-,-,-,-,host+1,-,-,box,-,yes\n", boxes);
    CHECK(a.plans[0].fate == GreyRoomFate::Carved);
    CHECK(a.plans[0].source[2] == GreySizeSource::Record);
    CHECK_FALSE(a.plans[0].proposed);
    const GreyRooms b = build("RM-01,-,HOST-A,8,10,-,-,-,3.5,-,-,host+1,-,-,box,-,yes\n", boxes);
    CHECK(b.plans[0].source[2] == GreySizeSource::Proposed);
    CHECK(b.plans[0].size[2] == doctest::Approx(3.5));
    CHECK(b.plans[0].proposed);
    const GreyRooms c = build("RM-01,-,HOST-A,8,-,3,-,-,-,-,-,host+1,-,-,box,-,yes\n", boxes);
    CHECK(c.plans[0].fate == GreyRoomFate::Refused);
    CHECK(contains(c.plans[0].why, "no depth on record or proposed"));
    CHECK(c.refused == 1);
}

TEST_CASE("grey room 4: an anchor gives the room its centre, turn and floor") {
    const GreyRooms r = build("RM-01,ANC-B,HOST-A,8,10,3,-,-,-,-,-,anchor,-,-,box,-,yes\n", world());
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    CHECK(r.plans[0].cx == doctest::Approx(3.0));
    CHECK(r.plans[0].cy == doctest::Approx(-2.0));
    CHECK(r.plans[0].floor == doctest::Approx(1.0));
    CHECK(r.plans[0].top == doctest::Approx(4.0));
}

TEST_CASE("grey room 5: with no anchor a room is centred in its host or offset by u and v; floor host+ or street+") {
    const auto boxes = world();
    const GreyRooms a = build(carvedRow("RM-01", "-"), boxes);
    CHECK(a.plans[0].cx == doctest::Approx(0.0));
    CHECK(a.plans[0].floor == doctest::Approx(1.0));
    const GreyRooms b = build(carvedRow("RM-01", "-", "2,-3", "host+2.5"), boxes);
    CHECK(b.plans[0].cx == doctest::Approx(2.0));
    CHECK(b.plans[0].cy == doctest::Approx(-3.0));
    CHECK(b.plans[0].floor == doctest::Approx(2.5));
    struct Flat {
        static double at(const void*, double, double) { return 0.5; }
    };
    const GreyGround ground{&Flat::at, nullptr};
    const GreyRooms c = build(carvedRow("RM-01", "-", "-,-", "street+1"), boxes, &ground);
    CHECK(c.plans[0].floor == doctest::Approx(1.5));
    const GreyRooms d = build(carvedRow("RM-01", "-", "-,-", "street+1"), boxes);
    CHECK(d.plans[0].fate == GreyRoomFate::Refused);
    CHECK(contains(d.plans[0].why, "no ground"));
}

TEST_CASE("grey room 6: a room outside its host is refused: a side, under the foot, or over the top with its slab") {
    const auto boxes = world();
    const GreyRooms side = build(carvedRow("RM-01", "-", "5.9,0"), boxes); // 5.9 + 4 + 0.2 > 10
    CHECK(side.plans[0].fate == GreyRoomFate::Refused);
    CHECK(contains(side.plans[0].why, "past the host's sides"));
    const GreyRooms flush = build(carvedRow("RM-01", "-", "5.8,0"), boxes); // exactly at the face: the edge counts
    CHECK(flush.plans[0].fate == GreyRoomFate::Carved);
    const GreyRooms foot = build(carvedRow("RM-01", "-", "-,-", "host+-0.5"), boxes);
    CHECK(contains(foot.plans[0].why, "under the host's foot"));
    const GreyRooms top = build(carvedRow("RM-01", "-", "-,-", "host+6.9"), boxes); // 9.9 + 0.15 > 10
    CHECK(contains(top.plans[0].why, "slab reach past the host's top"));
}

TEST_CASE("grey room 7: two rooms overlapping in one host are refused; two apart both carve") {
    const auto boxes = world();
    const GreyRooms hit = build(carvedRow("RM-01", "-", "-4,0") + carvedRow("RM-02", "-", "4,0"), boxes); // 8 m apart: touching
    CHECK(hit.plans[0].fate == GreyRoomFate::Refused);
    CHECK(hit.plans[1].fate == GreyRoomFate::Refused);
    CHECK(contains(hit.plans[1].why, "RM-01"));
    const GreyRooms apart = build(carvedRow("RM-01", "-", "-4.2,0") + carvedRow("RM-02", "-", "4.2,0"), boxes); // a 0.4 m wall pair
    CHECK(apart.plans[0].fate == GreyRoomFate::Carved);
    CHECK(apart.plans[1].fate == GreyRoomFate::Carved);
    CHECK(apart.hosts.size() == 1);
}

TEST_CASE("grey room 8: the carved pieces hold the host's volume less the room and its passage") {
    const GreyRooms r = build(carvedRow("RM-01", "door:U1:5:1.6:2.2:0:out"), world());
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    const double host = 20.0 * 30.0 * 10.0, room = 8.0 * 10.0 * 3.0, passage = 6.0 * 1.6 * 2.2; // the face at u 4, the host's at 10
    CHECK(solidVolume(r) == doctest::Approx(host - room - passage).epsilon(1e-12));
}

TEST_CASE("grey room 9: no solid piece stands inside a room's clear volume") {
    const GreyRooms r = build(carvedRow("RM-01", "door:U1:5:1.6:2.2:0:out;window:W1:4:2:1.2:1:out"), world());
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    int inside = 0;
    for (double x = -3.9; x <= 3.9; x += 0.65)
        for (double y = -4.9; y <= 4.9; y += 0.7)
            for (double z = 1.05; z <= 3.95; z += 0.4) inside += solidAt(r, x, y, z) ? 1 : 0;
    CHECK(inside == 0);
    CHECK(solidAt(r, 0.0, 0.0, 0.5)); // under the floor
    CHECK(solidAt(r, 0.0, 0.0, 4.1)); // the slab over it
}

TEST_CASE("grey room 10: a door cuts a passage out to the host's face; the solid over its head stays; its sill is the floor") {
    const GreyRooms r = build(carvedRow("RM-01", "door:U1:5:1.6:2.2:0:out"), world());
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    CHECK_FALSE(solidAt(r, 7.0, 0.0, 1.05)); // in the passage, just over its sill (edges count as held)
    CHECK_FALSE(solidAt(r, 9.99, 0.0, 2.0)); // at the host's face
    CHECK(solidAt(r, 7.0, 0.0, 3.3));        // over its head
    CHECK(solidAt(r, 7.0, 1.0, 2.0));        // beside it
    CHECK(solidAt(r, 7.0, 0.0, 0.9));        // under the sill
    CHECK(r.plans[0].passages == 1);
    CHECK(r.plans[0].longestPassage == doctest::Approx(6.0));
}

TEST_CASE("grey room 11: a window leaves solid under its sill and over its head") {
    const GreyRooms r = build(carvedRow("RM-01", "window:W1:4:2:1.2:1:out"), world()); // facing +w, its middle at u 0
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    CHECK_FALSE(solidAt(r, 0.0, 8.0, 2.5)); // sill 1 over the floor at 1: 2.0 to 3.2
    CHECK(solidAt(r, 0.0, 8.0, 1.5));
    CHECK(solidAt(r, 0.0, 8.0, 3.6));
    CHECK(solidAt(r, 1.5, 8.0, 2.5));
}

TEST_CASE("grey room 12: an opening too wide, too near a corner, overlapping another or over the ceiling is refused") {
    const auto boxes = world();
    CHECK(contains(build(carvedRow("RM-01", "door:U1:5:9.8:2.2:0:out"), boxes).plans[0].why, "clear length is 9.60"));
    CHECK(contains(build(carvedRow("RM-01", "door:U1:0.5:1:2.2:0:out"), boxes).plans[0].why, "of a corner"));
    CHECK(contains(build(carvedRow("RM-01", "door:U1:3:1.6:2.2:0:out;door:U1:4:1.6:2.2:0:out"), boxes).plans[0].why, "overlap"));
    CHECK(contains(build(carvedRow("RM-01", "window:U0:5:1:2.5:1:out"), boxes).plans[0].why, "head over"));
    CHECK(contains(build(carvedRow("RM-01", "door:U1:5:1.6:2.2:-0.1:out"), boxes).plans[0].why, "sill under 0"));
}

TEST_CASE("grey room 13: a roof opening cuts through the slab and the host above to the host's top") {
    const GreyRooms r = build(carvedRow("RM-01", "roof:ceiling:4:5:2:2:out"), world());
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    CHECK_FALSE(solidAt(r, 0.0, 0.0, 4.1));
    CHECK_FALSE(solidAt(r, 0.0, 0.0, 9.9));
    CHECK(solidAt(r, 1.5, 0.0, 9.9));
}

TEST_CASE("grey room 14: a stair run that fits is a sloped ramp; one that does not is refused; one that uses a row makes no run") {
    const auto boxes = world();
    const GreyRooms r = build(carvedRow("RM-01", "stair:ceiling:4:8:1.2:2:none"), boxes);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    CHECK(r.plans[0].runs == 1);
    const GreyPiece* run = nullptr;
    for (const GreyPiece& p : r.pieces)
        if (p.kind == GreyPieceKind::Run) run = &p;
    REQUIRE(run != nullptr);
    CHECK(run->box.sloped);
    CHECK(run->box.slopeFrom == doctest::Approx(1.0));
    CHECK(run->box.slopeTo == doctest::Approx(4.15)); // the slab's top
    CHECK(run->box.sx == doctest::Approx(3.15 / std::tan(kGreyRoomStairPitch * 3.14159265358979323846 / 180.0)));
    CHECK(std::atan(3.15 / run->box.sx) * 180.0 / 3.14159265358979323846 <= kGreyRoomStairPitchMax + 1e-9);
    const GreyRooms tight = build("RM-01,-,HOST-A,8,3,3,-,-,-,-,-,host+1,stair:ceiling:4:1:1.2:1:none,-,box,-,yes\n", boxes);
    CHECK(tight.plans[0].fate == GreyRoomFate::Refused);
    CHECK(contains(tight.plans[0].why, "of run at"));
    auto withRun = world();
    withRun.push_back(box("RUN-A", "ramp", 0.0, 0.0, 3.0, 1.0, 1.0, 4.0)); // a built ramp inside the room: its run
    const GreyRooms uses = build(carvedRow("RM-01", "stair:ceiling:4:8:1.2:2:none:RUN-A"), withRun);
    REQUIRE(uses.plans[0].fate == GreyRoomFate::Carved);
    CHECK(uses.plans[0].runs == 0);
    CHECK(uses.plans[0].kept == 1);
    CHECK(build(carvedRow("RM-01", "stair:ceiling:4:8:1.2:2:none"), withRun).plans[0].fate == GreyRoomFate::Refused);
    CHECK_FALSE(solidAt(uses, 0.0, 3.5, 4.1)); // its hole is cut
}

TEST_CASE("grey room 15: a shell is its room grown by a wall each way, six pieces before openings") {
    const GreyRooms r = build("RM-01,ANC-A,none,6,8,3,-,-,-,-,-,anchor,-,-,box,-,yes\n", world());
    REQUIRE(r.plans[0].fate == GreyRoomFate::Shell);
    CHECK(r.plans[0].pieces == 6);
    double lo[3] = {1e9, 1e9, 1e9}, hi[3] = {-1e9, -1e9, -1e9}, v = 0.0;
    for (const GreyPiece& p : r.pieces) {
        if (p.kind != GreyPieceKind::Solid) continue;
        lo[0] = std::min(lo[0], p.box.cx - p.box.sx * 0.5), hi[0] = std::max(hi[0], p.box.cx + p.box.sx * 0.5);
        lo[1] = std::min(lo[1], p.box.cy - p.box.sy * 0.5), hi[1] = std::max(hi[1], p.box.cy + p.box.sy * 0.5);
        lo[2] = std::min(lo[2], p.box.z0), hi[2] = std::max(hi[2], p.box.z1);
        v += p.box.sx * p.box.sy * (p.box.z1 - p.box.z0);
    }
    CHECK(hi[0] - lo[0] == doctest::Approx(6.4));
    CHECK(hi[1] - lo[1] == doctest::Approx(8.4));
    CHECK(lo[2] == doctest::Approx(1.8));
    CHECK(hi[2] == doctest::Approx(5.2));
    CHECK(v == doctest::Approx(6.4 * 8.4 * 3.4 - 6.0 * 8.0 * 3.0));
}

TEST_CASE("grey room 16: in a host turned 68 degrees every piece stays inside the host") {
    std::vector<MassingBox> boxes{box("HOST-T", "slab", 100.0, 200.0, 20.0, 30.0, 0.0, 10.0, 68.0)};
    const GreyRooms r = build("RM-01,-,HOST-T,8,10,3,-,-,-,2,3,host+1,door:W0:4:1.6:2.2:0:out,-,box,-,yes\n", boxes);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    const double c = std::cos(68.0 * 3.14159265358979323846 / 180.0), s = std::sin(68.0 * 3.14159265358979323846 / 180.0);
    int outside = 0;
    for (const GreyPiece& p : r.pieces) {
        if (p.kind != GreyPieceKind::Solid) continue;
        const double pc = std::cos(p.box.rot * 3.14159265358979323846 / 180.0), ps = std::sin(p.box.rot * 3.14159265358979323846 / 180.0);
        for (int k = 0; k < 4; ++k) {
            const double u = ((k & 1) ? 0.5 : -0.5) * p.box.sx, w = ((k & 2) ? 0.5 : -0.5) * p.box.sy;
            const double x = p.box.cx + u * pc - w * ps - 100.0, y = p.box.cy + u * ps + w * pc - 200.0;
            const double hu = x * c + y * s, hw = -x * s + y * c;
            outside += (std::fabs(hu) > 10.0 + 1e-6 || std::fabs(hw) > 15.0 + 1e-6) ? 1 : 0;
        }
    }
    CHECK(outside == 0);
    CHECK(solidVolume(r) == doctest::Approx(6000.0 - 240.0 - (15.0 + 3.0 - 5.0) * 1.6 * 2.2).epsilon(1e-9)); // W0's face at w -2
}

TEST_CASE("grey room 17: compass faces map to the room's sides by its turn; near a diagonal they are refused") {
    GreyFace f = GreyFace::U0;
    REQUIRE(greyroom_detail::compassFace(GreyFace::North, 0.0, f));
    CHECK(f == GreyFace::W1);
    REQUIRE(greyroom_detail::compassFace(GreyFace::East, 0.0, f));
    CHECK(f == GreyFace::U1);
    REQUIRE(greyroom_detail::compassFace(GreyFace::South, 0.0, f));
    CHECK(f == GreyFace::W0);
    REQUIRE(greyroom_detail::compassFace(GreyFace::North, 90.0, f));
    CHECK(f == GreyFace::U1);
    REQUIRE(greyroom_detail::compassFace(GreyFace::West, 90.0, f));
    CHECK(f == GreyFace::W1);
    CHECK(greyroom_detail::compassFace(GreyFace::North, 39.0, f));
    CHECK_FALSE(greyroom_detail::compassFace(GreyFace::North, 41.0, f));
    CHECK_FALSE(greyroom_detail::compassFace(GreyFace::North, 45.0, f));
    std::vector<MassingBox> boxes{box("ANC-D", "interior", 0.0, 0.0, 6.0, 8.0, 0.0, 3.0, 45.0)};
    const GreyRooms r = build("RM-01,ANC-D,none,6,8,3,-,-,-,-,-,anchor,door:N:3:1.6:2.2:0:out,-,box,-,yes\n", boxes);
    CHECK(contains(r.plans[0].why, "of a diagonal"));
}

TEST_CASE("grey room 18: the same input gives the same pieces in the same order") {
    const std::string body = carvedRow("RM-01", "door:U0:5:1.6:2.2:0:out;roof:ceiling:4:5:2:2:out", "-4.2,0") +
                             carvedRow("RM-02", "window:W0:4:2:1:1:out", "4.2,0") + "RM-03,ANC-A,none,6,8,3,-,-,-,-,-,anchor,-,-,box,-,yes\n";
    const GreyRooms a = build(body, world()), b = build(body, world());
    REQUIRE(a.pieces.size() == b.pieces.size());
    for (std::size_t i = 0; i < a.pieces.size(); ++i) {
        CHECK(a.pieces[i].box.id == b.pieces[i].box.id);
        CHECK(a.pieces[i].box.cx == b.pieces[i].box.cx);
        CHECK(a.pieces[i].box.z1 == b.pieces[i].box.z1);
    }
    CHECK(a.lights.size() == 3);
}

TEST_CASE("grey room 19: the log line gives the id, fate, host, sizes by source, openings and pieces, and no other name") {
    const auto boxes = world();
    const auto rs = rows("RM-01,ANC-A,none,6,8,3,-,-,-,-,-,anchor,door:U1:4:1.6:2.2:0:out,-,box,2-01,yes\n");
    GreyRooms r;
    greyRoomsBuild(rs, boxes, nullptr, r);
    const std::string line = greyRoomLine(rs[0], r.plans[0], boxes);
    CHECK(line.rfind("RM-01 shell at ANC-A; w 6.00 record, d 8.00 record, h 3.00 record; floor 2.00", 0) == 0);
    CHECK(contains(line, "1 openings"));
    CHECK(contains(line, "shell pieces"));
    CHECK_FALSE(contains(line, "2-01"));
}

TEST_CASE("grey room 20: a row with neither an anchor nor a host has no record: skipped and counted, not refused") {
    const GreyRooms r = build("RM-01,-,none,8,10,3,-,-,-,-,-,host+0,-,-,box,-,yes\n" + carvedRow("RM-02", "-"), world());
    CHECK(r.plans[0].fate == GreyRoomFate::Skipped);
    CHECK(r.skipped == 1);
    CHECK(r.refused == 0);
    CHECK(r.carved == 1);
}

TEST_CASE("grey room b: an opening leads out, to a room (cut between the two only) or nowhere (its own wall only)") {
    const auto boxes = world();
    // Two rooms side by side, RM-01's U1 door leading to RM-02: the cut spans the 0.4 m between them, not past RM-02.
    const GreyRooms r = build(carvedRow("RM-01", "door:U1:5:1.6:2.2:0:RM-02", "-4.2,0") + carvedRow("RM-02", "-", "4.2,0"), boxes);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    REQUIRE(r.plans[1].fate == GreyRoomFate::Carved);
    CHECK_FALSE(solidAt(r, 0.0, 0.0, 2.0)); // between them, in the door
    CHECK(solidAt(r, 0.0, 0.0, 3.5));       // over its head
    CHECK(solidAt(r, 9.0, 0.0, 2.0));       // past RM-02: untouched
    CHECK(r.plans[0].longestPassage == doctest::Approx(0.4));
    // A door to a room that is not straight out of it is refused.
    const GreyRooms bad = build(carvedRow("RM-01", "door:W1:4:1.6:2.2:0:RM-02", "-4.2,0") + carvedRow("RM-02", "-", "4.2,0"), boxes);
    CHECK(contains(bad.plans[0].why, "not straight out of it"));
    // Leading nowhere: the room's own wall only, noted.
    const GreyRooms nowhere = build(carvedRow("RM-01", "door:U1:5:1.6:2.2:0:none"), boxes);
    REQUIRE(nowhere.plans[0].fate == GreyRoomFate::Carved);
    CHECK_FALSE(solidAt(nowhere, 4.1, 0.0, 2.0));
    CHECK(solidAt(nowhere, 4.3, 0.0, 2.0));
    bool noted = false;
    for (const std::string& n : nowhere.plans[0].notes) noted = noted || contains(n, "leads nowhere yet");
    CHECK(noted);
    // Out: through to the host's face, with where it opens noted.
    const GreyRooms out = build(carvedRow("RM-01", "door:U1:5:1.6:2.2:0:out"), boxes);
    bool opens = false;
    for (const std::string& n : out.plans[0].notes) opens = opens || contains(n, "opens at (10.00, 0.00) sill 1.00");
    CHECK(opens);
    // Its door record: the opening's middle at the host's face, the face's outward normal, its width, sill and head, and
    // the passage's depth from the host's face in to the room (10 - 4 m). A door leading nowhere has none.
    REQUIRE(out.plans[0].doorsOut.size() == 1);
    const GreyDoorOut& door = out.plans[0].doorsOut[0];
    CHECK(door.face == GreyFace::U1);
    CHECK(door.x == doctest::Approx(10.0));
    CHECK(door.y == doctest::Approx(0.0));
    CHECK(door.nx == doctest::Approx(1.0));
    CHECK(door.ny == doctest::Approx(0.0));
    CHECK(door.width == doctest::Approx(1.6));
    CHECK(door.sill == doctest::Approx(1.0));
    CHECK(door.head == doctest::Approx(3.2));
    CHECK(door.depth == doctest::Approx(6.0));
    CHECK(nowhere.plans[0].doorsOut.empty());
    // The host turned a quarter: the room turns with it, and so do the door's place and normal.
    auto turnedBoxes = boxes;
    turnedBoxes[0].rot = 90.0;
    const GreyRooms turned = build(carvedRow("RM-01", "door:U1:5:1.6:2.2:0:out"), turnedBoxes);
    REQUIRE(turned.plans[0].fate == GreyRoomFate::Carved);
    REQUIRE(turned.plans[0].doorsOut.size() == 1);
    CHECK(turned.plans[0].doorsOut[0].x == doctest::Approx(0.0).epsilon(1e-9));
    CHECK(turned.plans[0].doorsOut[0].y == doctest::Approx(10.0));
    CHECK(turned.plans[0].doorsOut[0].nx == doctest::Approx(0.0).epsilon(1e-9));
    CHECK(turned.plans[0].doorsOut[0].ny == doctest::Approx(1.0));
}

TEST_CASE("grey room c: a built row inside a room refuses it unless the room keeps it; a row turned 90 degrees counts") {
    auto boxes = world();
    boxes.push_back(box("POST-A", "post", 50.0, 50.0, 0.5, 0.5, 2.0, 4.0));
    boxes.push_back(box("WALL-A", "wall", 50.5, 48.0, 10.0, 0.5, 2.0, 4.0, 90.0)); // long side along y, through the room
    const GreyRooms refused = build("RM-01,ANC-A,none,6,8,3,-,-,-,-,-,anchor,-,POST-A,box,-,yes\n", boxes);
    CHECK(refused.plans[0].fate == GreyRoomFate::Refused);
    CHECK(contains(refused.plans[0].why, "WALL-A"));
    CHECK_FALSE(contains(refused.plans[0].why, "POST-A"));
    const GreyRooms kept = build("RM-01,ANC-A,none,6,8,3,-,-,-,-,-,anchor,-,POST-A;WALL-A,box,-,yes\n", boxes);
    CHECK(kept.plans[0].fate == GreyRoomFate::Shell);
    CHECK(kept.plans[0].kept == 2);
    boxes[4].rot = 0.0; // the wall moved clear of the room: keeping the post alone is enough
    boxes[4].cy = 60.0;
    CHECK(build("RM-01,ANC-A,none,6,8,3,-,-,-,-,-,anchor,-,POST-A,box,-,yes\n", boxes).plans[0].fate == GreyRoomFate::Shell);
}

TEST_CASE("grey room d: rooms stacked in one host need the slab between them") {
    const auto boxes = world();
    const std::string lower = "RM-01,-,HOST-A,8,10,3,-,-,-,-,-,host+1,-,-,box,-,yes\n";
    const GreyRooms touching = build(lower + "RM-02,-,HOST-A,8,10,3,-,-,-,-,-,host+4,-,-,box,-,yes\n", boxes);
    CHECK(touching.plans[0].fate == GreyRoomFate::Refused);
    CHECK(touching.plans[1].fate == GreyRoomFate::Refused);
    CHECK(contains(touching.plans[0].why, "slab of RM-02"));
    const GreyRooms slab = build(lower + "RM-02,-,HOST-A,8,10,3,-,-,-,-,-,host+4.15,-,-,box,-,yes\n", boxes);
    CHECK(slab.plans[0].fate == GreyRoomFate::Carved);
    CHECK(slab.plans[1].fate == GreyRoomFate::Carved);
    CHECK(solidAt(slab, 0.0, 0.0, 4.07));
}

TEST_CASE("grey room f: each dimension's source in the log line is record or proposed, and a proposed one marks the room") {
    const auto boxes = world();
    const auto rs = rows("RM-01,-,HOST-A,8,-,-,-,10,3,-,-,host+1,-,-,box,-,yes\n");
    GreyRooms r;
    greyRoomsBuild(rs, boxes, nullptr, r);
    const std::string line = greyRoomLine(rs[0], r.plans[0], boxes);
    CHECK(contains(line, "w 8.00 record, d 10.00 proposed, h 3.00 proposed"));
    CHECK(contains(line, "marked: a proposed size"));
    CHECK(r.plans[0].proposed);
    const auto none = rows("RM-01,-,HOST-A,8,-,3,-,-,-,-,-,host+1,-,-,box,-,yes\n");
    GreyRooms n;
    greyRoomsBuild(none, boxes, nullptr, n);
    CHECK(contains(greyRoomLine(none[0], n.plans[0], boxes), "d - none"));
}

TEST_CASE("grey room burial: under the ground when its lowest ground stands over its top") {
    CHECK(greyBurial(80.0, 80.0, 53.8, 58.2) == GreyBurial::Buried);
    CHECK(greyBurial(5.0, 9.0, 6.0, 10.0) == GreyBurial::Part);
    CHECK(greyBurial(1.0, 2.0, 3.0, 6.0) == GreyBurial::Open);
}

namespace {

bool noted(const GreyRoomPlan& p, const char* part) {
    for (const std::string& n : p.notes)
        if (contains(n, part)) return true;
    return false;
}

// Any solid piece holds the point, a sloped one by its sloped top and its slopeThick under it.
bool solidOrSlopeAt(const GreyRooms& r, double x, double y, double z) {
    for (const GreyPiece& p : r.pieces) {
        if (p.kind != GreyPieceKind::Solid) continue;
        if (!p.box.sloped) {
            if (interiorBoxHolds(p.box, x, y, z)) return true;
            continue;
        }
        const double a = p.box.rot * 3.14159265358979323846 / 180.0, dx = x - p.box.cx, dy = y - p.box.cy;
        const double u = dx * std::cos(a) + dy * std::sin(a), w = -dx * std::sin(a) + dy * std::cos(a);
        if (std::fabs(u) > p.box.sx * 0.5 + 1e-9 || std::fabs(w) > p.box.sy * 0.5 + 1e-9) continue;
        const double top = p.box.slopeFrom + (p.box.slopeTo - p.box.slopeFrom) * (u / p.box.sx + 0.5);
        if (z <= top + 1e-9 && z >= top - p.box.slopeThick - 1e-9) return true;
    }
    return false;
}

// A made-up slab host and a lifted anchor row in it, read through the boxes table's own import (its ground column set
// apart from its foot), for the host+ readings.
std::vector<MassingBox> slabWorld() {
    std::vector<MassingBox> out;
    std::string error;
    const bool ok = importMassingBoxes("id,src,kind,cx,cy,sx,sy,rot,z0,z1,ground,cover,slope\n"
                                       "SLAB-H,BLD,slab,0,0,14,30,0,3.5,12.9,4,True,\n"
                                       "ANC-L,BLD,interior,0,-5,12,16,0,6,12.9,4,True,\n",
                                       out, &error);
    INFO(error);
    REQUIRE(ok);
    return out;
}

const char* const kSlopeRow = "RM-01,ANC-S,none,24,2.8,3.6,-,-,-,-,-,anchor,door:U0:full:2.8:3.6:0:out;door:U1:full:2.8:2.4:0:out,-,slope:9,-,yes\n";

std::vector<MassingBox> slopeWorld() { return {box("ANC-S", "interior", 0.0, 100.0, 24.0, 2.8, 5.0, 14.0)}; }

} // namespace

TEST_CASE("grey room g: a row marked build no is skipped and counted, its other fields unread; a room leading to it stands, noted") {
    const auto boxes = world();
    const std::string unbuilt = "RM-01,ANC-X,none,-,-,-,-,-,-,-,-,-,-,-,-,-,no\n";
    const auto rs = rows(unbuilt);
    REQUIRE(rs.size() == 1);
    CHECK_FALSE(rs[0].build);
    const GreyRooms r = build(unbuilt + carvedRow("RM-02", "door:U1:5:1.6:2.2:0:RM-01"), boxes);
    CHECK(r.plans[0].fate == GreyRoomFate::Skipped);
    CHECK(r.plans[0].why == "not built: marked");
    CHECK(r.skipped == 1);
    REQUIRE(r.plans[1].fate == GreyRoomFate::Carved);
    CHECK(noted(r.plans[1], "leads to RM-01, which is not built"));
    CHECK_FALSE(solidAt(r, 4.1, 0.0, 2.0)); // its own wall only, as leading nowhere
    CHECK(solidAt(r, 4.3, 0.0, 2.0));
    // One leading to a refused room is still refused.
    const GreyRooms refused = build("RM-01,-,HOST-A,8,-,3,-,-,-,-,-,host+1,-,-,box,-,yes\n" + carvedRow("RM-02", "door:U1:5:1.6:2.2:0:RM-01"), boxes);
    CHECK(refused.plans[1].fate == GreyRoomFate::Refused);
    CHECK(contains(refused.plans[1].why, "which does not stand"));
    std::vector<GreyRoomRow> out;
    std::string error;
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01,-,HOST-A,8,10,3,-,-,-,-,-,host+0,-,-,box,-,maybe\n", out, &error));
    CHECK(contains(error, "yes or no"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01,-,HOST-A,8,10,3,-,-,-,-,-,host+0,-,-,box,-\n", out, &error));
    CHECK(contains(error, "17 columns"));
}

TEST_CASE("grey room h: street+ is read at the room's centre; street-<m> is street+ a negative m") {
    const auto boxes = world();
    struct Tilted {
        static double at(const void*, double x, double) { return 0.1 * x; }
    };
    const GreyGround tilted{&Tilted::at, nullptr};
    const GreyRooms r = build(carvedRow("RM-01", "-", "-4.2,0", "street+1") + carvedRow("RM-02", "-", "4.2,0", "street+1"), boxes, &tilted);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    REQUIRE(r.plans[1].fate == GreyRoomFate::Carved);
    CHECK(r.plans[0].floor == doctest::Approx(1.0 - 0.42));
    CHECK(r.plans[1].floor == doctest::Approx(1.0 + 0.42));
    const auto neg = rows(carvedRow("RM-01", "-", "-,-", "street-0.5"));
    CHECK(neg[0].floorRef == GreyFloorRef::Street);
    CHECK(neg[0].floorDz == doctest::Approx(-0.5));
    struct Flat {
        static double at(const void*, double, double) { return 2.0; }
    };
    const GreyGround flat{&Flat::at, nullptr};
    CHECK(build(carvedRow("RM-01", "-", "-,-", "street-0.5"), boxes, &flat).plans[0].floor == doctest::Approx(1.5));
    CHECK(build(carvedRow("RM-01", "-", "-,-", "street+-0.5"), boxes, &flat).plans[0].floor == doctest::Approx(1.5));
}

TEST_CASE("grey room i: host+ reads the host row's foot z0, not its ground column") {
    const GreyRooms r = build("RM-01,-,SLAB-H,12,16,7,-,-,-,0,-5,host+2.25,-,-,box,-,yes\n", slabWorld());
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    CHECK(r.plans[0].floor == doctest::Approx(5.75)); // 3.5 + 2.25; the ground column's 4 would give 6.25
    CHECK(solidAt(r, 0.0, -5.0, 12.8));                // the slab kept over the ceiling at 12.75
}

TEST_CASE("grey room j: an anchored room with a host+ floor takes the host's z0; with floor anchor the anchor's") {
    const auto boxes = slabWorld();
    const GreyRooms r = build("RM-01,ANC-L,SLAB-H,12,16,7,-,-,-,-,-,host+2.25,-,-,box,-,yes\n", boxes);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    CHECK(r.plans[0].cy == doctest::Approx(-5.0)); // placed by the anchor
    CHECK(r.plans[0].floor == doctest::Approx(5.75));
    CHECK(r.plans[0].top + kGreyRoomSlab == doctest::Approx(12.9)); // to the host's top, the edge counting
    const GreyRooms a = build("RM-01,ANC-L,SLAB-H,12,16,7,-,-,-,-,-,anchor,-,-,box,-,yes\n", boxes);
    CHECK(a.plans[0].fate == GreyRoomFate::Refused);
    CHECK(contains(a.plans[0].why, "slab reach past the host's top"));
}

TEST_CASE("grey room k: a full-width opening is centred and may pass the clear length, noted; a numbered one that wide refuses") {
    const auto boxes = world();
    const auto row = [](const char* d, const char* openings) {
        return std::string("RM-01,-,HOST-A,16,") + d + ",4,-,-,-,-,-,host+1," + openings + ",-,box,-,yes\n";
    };
    const GreyRooms wide = build(row("6", "door:U0:full:6.3:3:0:out"), boxes);
    REQUIRE(wide.plans[0].fate == GreyRoomFate::Carved);
    CHECK(noted(wide.plans[0], "an opening 6.30 m wide on U0, past the face's clear 5.60 m: full"));
    CHECK_FALSE(solidAt(wide, -9.0, 3.1, 2.0)); // the passage out, 6.3 wide
    CHECK(solidAt(wide, -9.0, 3.2, 2.0));
    CHECK_FALSE(solidAt(wide, -8.1, 3.1, 2.0)); // the end wall's corner is gone too
    CHECK(solidAt(wide, -9.0, 0.0, 4.1));       // over its head
    const GreyRooms end = build(row("2.8", "door:U0:full:2.8:3:0:out"), boxes);
    REQUIRE(end.plans[0].fate == GreyRoomFate::Carved);
    CHECK(noted(end.plans[0], "an opening 2.80 m wide on U0, past the face's clear 2.40 m: full"));
    CHECK_FALSE(solidAt(end, -8.1, 1.3, 2.0)); // 2.8 wide: the corners stay
    CHECK(solidAt(end, -8.1, 1.5, 2.0));
    CHECK(contains(build(row("6", "door:U0:full:6.3:3:0:out;window:U0:1:0.5:1:1:out"), boxes).plans[0].why, "overlap"));
    CHECK(contains(build(row("6", "door:U0:3:6.3:3:0:out"), boxes).plans[0].why, "clear length is 5.60"));
    std::vector<GreyRoomRow> out;
    std::string error;
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + row("6", "roof:ceiling:full:2:2:2:out"), out, &error));
    CHECK(contains(error, "stands in a wall"));
}

TEST_CASE("grey room l: a sloped shell rises along u, h clear over its slope; its end openings sit at each end's floor") {
    const auto boxes = slopeWorld();
    const GreyRooms r = build(kSlopeRow, boxes);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Shell);
    CHECK(r.plans[0].floor == doctest::Approx(5.0));
    CHECK(r.plans[0].top == doctest::Approx(17.6)); // 5 + 9 + 3.6
    CHECK(noted(r.plans[0], "sloped"));
    CHECK_FALSE(noted(r.plans[0], "its anchor's row rises"));
    int sloped = 0;
    for (const GreyPiece& p : r.pieces) {
        if (p.kind != GreyPieceKind::Solid || !p.box.sloped) continue;
        ++sloped;
        CHECK(p.box.slopeTo - p.box.slopeFrom == doctest::Approx(9.0));
        CHECK(p.box.slopeThick > 0.0);
    }
    CHECK(sloped == 4); // floor, ceiling, two side walls
    CHECK_FALSE(solidOrSlopeAt(r, 0.0, 100.0, 11.3)); // mid-run: floor 9.5, ceiling 13.1
    CHECK(solidOrSlopeAt(r, 0.0, 100.0, 9.4));        // in the floor slab
    CHECK(solidOrSlopeAt(r, 0.0, 100.0, 13.2));       // in the ceiling slab
    CHECK(solidOrSlopeAt(r, 0.0, 101.5, 11.3));       // in a side wall
    CHECK_FALSE(solidOrSlopeAt(r, 12.1, 100.0, 15.0)); // the high door, sill at 14
    CHECK(solidOrSlopeAt(r, 12.1, 100.0, 17.0));       // over its head, under the end wall's top
    CHECK_FALSE(solidOrSlopeAt(r, -12.1, 100.0, 6.0)); // the low door
    CHECK(solidOrSlopeAt(r, -12.1, 100.0, 8.7));
    CHECK(solidOrSlopeAt(r, -12.1, 101.5, 6.0)); // its corner stays: 2.8 on a 2.8 m end
    REQUIRE(r.lights.size() == 1);
    CHECK(r.lights[0].z == doctest::Approx(17.6 - 4.5 - kGreyRoomLightDrop));
    const auto withRow = [](const char* shape, const char* host, const char* openings) {
        return std::string("RM-01,ANC-S,") + host + ",24,2.8,3.6,-,-,-,-,-,anchor," + openings + ",-," + shape + ",-,yes\n";
    };
    CHECK(contains(build(withRow("slope:24", "none", "-"), boxes).plans[0].why, "steeper than 40"));
    CHECK(noted(build(withRow("slope:7", "none", "-"), boxes).plans[0], "its anchor's row rises 9.00 m"));
    CHECK(contains(build(withRow("slope:9", "none", "window:W1:5:1:1:1:out"), boxes).plans[0].why, "ends only"));
    CHECK(contains(build(withRow("slope:9", "none", "roof:ceiling:5:1.4:1:1:out"), boxes).plans[0].why, "no floor or ceiling"));
    auto hosted = boxes;
    hosted.push_back(box("HOST-S", "slab", 0.0, 100.0, 40.0, 10.0, 0.0, 30.0));
    CHECK(contains(build(withRow("slope:9", "HOST-S", "-"), hosted).plans[0].why, "takes no host"));
    std::vector<GreyRoomRow> out;
    std::string error;
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + withRow("slope:0", "none", "-"), out, &error));
    CHECK(contains(error, "slope:<rise over 0>"));
}

namespace {

// A round room 20 m across at (200, -100), floor 3, 6 m clear, with the given openings and keeps; and its anchor row.
std::string roundRow(const char* openings, const char* keeps = "-", const char* host = "none") {
    return std::string("RM-01,ANC-R,") + host + ",20,20,6,-,-,-,-,-,anchor," + openings + "," + keeps + ",round,-,yes\n";
}

std::vector<MassingBox> roundWorld() { return {box("ANC-R", "interior", 200.0, -100.0, 20.0, 20.0, 3.0, 9.0)}; }

// A plan point on a bearing (degrees clockwise from north) at a distance from the round room's centre.
void onBearing(double bearing, double dist, double& x, double& y) {
    x = 200.0 + dist * std::sin(bearing * 3.14159265358979323846 / 180.0);
    y = -100.0 + dist * std::cos(bearing * 3.14159265358979323846 / 180.0);
}

bool solidOnBearing(const GreyRooms& r, double bearing, double dist, double z) {
    double x, y;
    onBearing(bearing, dist, x, y);
    return solidAt(r, x, y, z);
}

} // namespace

TEST_CASE("grey room e: a round room is drawn as its circle, a ring of wall pieces with its floor and ceiling inside it") {
    const auto boxes = roundWorld();
    const auto rs = rows(roundRow("-"));
    GreyRooms r;
    greyRoomsBuild(rs, boxes, nullptr, r);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Shell);
    CHECK(contains(greyRoomLine(rs[0], r.plans[0], boxes), "round: drawn as its circle, 32 wall pieces"));
    for (const double b : {0.0, 45.0, 100.0, 185.0, 271.0, 333.0}) {
        CAPTURE(b);
        CHECK_FALSE(solidOnBearing(r, b, 9.9, 6.0)); // clear inside the circle
        CHECK(solidOnBearing(r, b, 10.1, 6.0));      // the wall, at any bearing
        CHECK(solidOnBearing(r, b, 9.5, 2.9));       // the floor
        CHECK(solidOnBearing(r, b, 9.5, 9.1));       // the ceiling
    }
    CHECK_FALSE(solidAt(r, 209.5, -90.5, 6.0)); // the bounding square's corner: off the circle, nothing
    CHECK_FALSE(solidAt(r, 209.5, -90.5, 2.9));
    CHECK_FALSE(solidAt(r, 209.5, -90.5, 9.1));
    // No piece reaches past the ring's outer corners.
    const double reach = 10.2 / std::cos(180.0 / 32.0 * 3.14159265358979323846 / 180.0) + 1e-6;
    for (const GreyPiece& p : r.pieces) {
        const double c = std::cos(p.box.rot * 3.14159265358979323846 / 180.0), s = std::sin(p.box.rot * 3.14159265358979323846 / 180.0);
        for (const double su : {-0.5, 0.5})
            for (const double sw : {-0.5, 0.5}) {
                const double x = p.box.cx + su * p.box.sx * c - sw * p.box.sy * s - 200.0, y = p.box.cy + su * p.box.sx * s + sw * p.box.sy * c + 100.0;
                CHECK(std::hypot(x, y) <= reach);
            }
    }
    int linings = 0;
    for (const GreyPiece& p : r.pieces) linings += p.kind == GreyPieceKind::Lining ? 1 : 0;
    CHECK(linings > 1); // the floor lining in strips too
    REQUIRE(r.lights.size() == 1);
    CHECK(r.lights[0].z == doctest::Approx(9.0 - kGreyRoomLightDrop));
    CHECK(contains(build("RM-01,ANC-R,none,20,16,6,-,-,-,-,-,anchor,-,-,round,-,yes\n", boxes).plans[0].why, "equal width and depth"));
    auto hosted = boxes;
    hosted.push_back(box("HOST-R", "slab", 200.0, -100.0, 40.0, 40.0, 0.0, 20.0));
    CHECK(contains(build(roundRow("-", "-", "HOST-R"), hosted).plans[0].why, "a round room is a shell: it takes no host"));
}

TEST_CASE("grey room e2: a round room's wall openings stand on bearings, cut between sill and head; a box room takes none") {
    const auto boxes = roundWorld();
    const GreyRooms r = build(roundRow("door:B40:-:3:2.5:0:out"), boxes);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Shell);
    CHECK_FALSE(solidOnBearing(r, 40.0, 10.1, 4.0)); // through the wall on its bearing
    CHECK(solidOnBearing(r, 40.0, 10.1, 5.6));       // over its head (3 + 2.5)
    CHECK(solidOnBearing(r, 40.0, 10.1, 2.9));       // under its sill: the ring's foot stays
    CHECK(solidOnBearing(r, 220.0, 10.1, 4.0));      // the far side stands
    double x, y;
    onBearing(40.0, 10.05, x, y);
    const double px = std::cos(40.0 * 3.14159265358979323846 / 180.0), py = -std::sin(40.0 * 3.14159265358979323846 / 180.0);
    CHECK_FALSE(solidAt(r, x + 1.4 * px, y + 1.4 * py, 4.0)); // inside its 3 m width
    CHECK(solidAt(r, x + 1.8 * px, y + 1.8 * py, 4.0));       // past it: the jamb
    CHECK(solidAt(r, x - 1.8 * px, y - 1.8 * py, 4.0));
    std::vector<GreyRoomRow> out;
    std::string error;
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + roundRow("door:B360:-:3:2.5:0:out"), out, &error));
    CHECK(contains(error, "B<deg>"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + roundRow("door:B40:2:3:2.5:0:out"), out, &error));
    CHECK(contains(error, "a is '-'"));
    CHECK(contains(build(roundRow("door:U0:3:3:2.5:0:out"), boxes).plans[0].why, "stand on bearings B<deg>, not U0"));
    CHECK(contains(build(roundRow("door:B40:-:3:2.5:0:out;door:B50:-:3:2.5:0:out"), boxes).plans[0].why, "overlap"));
    CHECK(build(roundRow("door:B40:-:3:2.5:0:out;door:B70:-:3:2.5:0:out"), boxes).plans[0].fate == GreyRoomFate::Shell);
    CHECK(contains(build(roundRow("door:B40:-:11:2.5:0:out"), boxes).plans[0].why, "over the room's radius 10.00 m"));
    const GreyRooms boxRoom = build("RM-01,ANC-A,none,6,8,3,-,-,-,-,-,anchor,door:B40:-:2:2:0:out,-,box,-,yes\n", world());
    CHECK(contains(boxRoom.plans[0].why, "a bearing B40.00 is a round room's wall"));
}

TEST_CASE("grey room e3: a round room meets other shells by its circle; its keeps check reads its bounding square") {
    auto boxes = roundWorld();
    double x, y;
    onBearing(40.0, 17.0, x, y); // a run 14 m long whose foot lies on the circle, outward on bearing 40 (turn 50)
    boxes.push_back(box("ANC-T", "interior", x, y, 14.0, 3.0, 3.0, 9.0, 50.0));
    const std::string run = "RM-02,ANC-T,none,14,3,3,-,-,-,-,-,anchor,door:U0:full:3:3:0:RM-01,-,slope:6,-,yes\n";
    const GreyRooms joined = build(roundRow("door:B40:-:3:3:0:RM-02") + run, boxes);
    REQUIRE(joined.plans[0].fate == GreyRoomFate::Shell);
    REQUIRE(joined.plans[1].fate == GreyRoomFate::Shell);
    CHECK(noted(joined.plans[0], "its shell meets RM-02's, which an opening joins"));
    for (const double d : {9.9, 10.1}) {
        CAPTURE(d);
        double px, py;
        onBearing(40.0, d, px, py);
        CHECK_FALSE(solidOrSlopeAt(joined, px, py, 4.5)); // through both walls at the foot
    }
    const GreyRooms apart = build(roundRow("-") + "RM-02,ANC-T,none,14,3,3,-,-,-,-,-,anchor,-,-,slope:6,-,yes\n", boxes);
    CHECK(contains(apart.plans[0].why, "'s shell overlaps the shell of RM-02"));
    // A shell in the bounding square's corner, off the circle, stands beside it.
    boxes.push_back(box("ANC-Q", "interior", 209.2, -90.8, 2.0, 2.0, 3.0, 6.0));
    const GreyRooms corner = build(roundRow("-") + "RM-03,ANC-Q,none,2,2,3,-,-,-,-,-,anchor,-,-,box,-,yes\n", boxes);
    CHECK(corner.plans[0].fate == GreyRoomFate::Shell);
    CHECK(corner.plans[1].fate == GreyRoomFate::Shell);
    // A built row in that corner is inside the bounding square: refused unless kept.
    auto posts = roundWorld();
    posts.push_back(box("POST-R", "slab", 208.5, -91.5, 1.0, 1.0, 3.0, 9.0));
    CHECK(contains(build(roundRow("-"), posts).plans[0].why, "inside its clear volume not kept: POST-R"));
    CHECK(build(roundRow("-", "POST-R"), posts).plans[0].fate == GreyRoomFate::Shell);
}

TEST_CASE("grey room m: the rooms go into the boxes: a carved host leaves the build, every piece is a row of its own") {
    auto boxes = world();
    const std::string body = carvedRow("RM-01", "stair:ceiling:4:8:1.2:2:none") + "RM-02,ANC-A,none,6,8,3,-,-,-,-,-,anchor,-,-,box,-,yes\n";
    const GreyRooms r = build(body, boxes);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    REQUIRE(r.plans[1].fate == GreyRoomFate::Shell);
    REQUIRE(r.hosts.size() == 1);
    const std::size_t before = boxes.size();
    std::string error;
    REQUIRE(greyRoomsIntoBoxes(r, boxes, &error));
    REQUIRE(boxes.size() == before + r.pieces.size());
    const GreyMarks marks;
    CHECK(boxes[r.hosts[0]].source == MassingSource::Proxy);
    CHECK(massingRole(boxes[r.hosts[0]]) == MassingRole::Proxy);
    CHECK(greyClassOf(boxes[r.hosts[0]], marks) == GreyClass::Skip);
    CHECK(greyClassOf(boxes[1], marks) == GreyClass::Skip); // the shell's anchor stays as it was: an interior, not built
    int solids = 0, linings = 0, runs = 0;
    for (std::size_t k = 0; k < r.pieces.size(); ++k) {
        const MassingBox& b = boxes[before + k];
        CAPTURE(b.id);
        CHECK(b.id.find('/') == std::string::npos);
        CHECK(b.cx == doctest::Approx(r.pieces[k].box.cx));
        CHECK(b.z1 == doctest::Approx(r.pieces[k].box.z1));
        CHECK(massingVisible(massingRole(b)));
        switch (r.pieces[k].kind) {
        case GreyPieceKind::Solid:
            ++solids;
            CHECK(greyClassOf(b, marks) == GreyClass::Building);
            break;
        case GreyPieceKind::Lining:
            ++linings;
            CHECK(greyClassOf(b, marks) == GreyClass::Enterable);
            break;
        case GreyPieceKind::Run:
            ++runs;
            CHECK(b.sloped);
            CHECK(greyClassOf(b, marks) == GreyClass::Enterable);
            break;
        }
    }
    CHECK(solids > 6);
    CHECK(linings == 2);
    CHECK(runs == 1);
    CHECK(boxes[before].id.rfind("HOST-A_P", 0) == 0);
    // The list the build checks its counts by sees the same: the host gone, the pieces in.
    std::vector<GreyBox> listed;
    greyboxList(boxes, marks, nullptr, listed);
    const GreyCounts n = greyCounts(listed);
    CHECK(n.n[static_cast<int>(GreyClass::Building)] == solids); // the anchors are interiors and HOST-A a proxy now
    CHECK(n.n[static_cast<int>(GreyClass::Enterable)] == linings + runs);
}

TEST_CASE("grey room n: a round room's ring pieces and floor strips go in as turned boxes, each listed at its own yaw") {
    auto boxes = roundWorld();
    const GreyRooms r = build(roundRow("door:B90:-:2:2.5:0:out"), boxes);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Shell);
    std::string error;
    REQUIRE(greyRoomsIntoBoxes(r, boxes, &error));
    std::vector<GreyBox> listed;
    greyboxList(boxes, GreyMarks{}, nullptr, listed);
    REQUIRE(listed.size() == r.pieces.size()); // the anchor is an interior: not built
    int turned = 0, strips = 0;
    for (std::size_t k = 0; k < listed.size(); ++k) {
        CAPTURE(listed[k].id);
        CHECK(listed[k].yaw == doctest::Approx(massingEngineYaw(r.pieces[k].box.rot)));
        turned += std::fabs(std::remainder(r.pieces[k].box.rot - r.plans[0].rot, 90.0)) > 1e-6 ? 1 : 0;
        strips += listed[k].cls == GreyClass::Enterable ? 1 : 0;
    }
    CHECK(turned > 0);   // ring pieces off the room's own quarter turns
    CHECK(strips > 1);   // the floor lining as strips: /FLOOR, /FLOOR2 and on
    bool floor2 = false;
    for (const GreyBox& g : listed) floor2 = floor2 || g.id == "RM-01_FLOOR2";
    CHECK(floor2);
}

TEST_CASE("grey room o: an id the pieces would take twice, or one a row already has, refuses and changes nothing") {
    auto boxes = world();
    const GreyRooms r = build(carvedRow("RM-01", "-"), boxes);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    REQUIRE(!r.pieces.empty());
    auto taken = boxes;
    std::string id = r.pieces[0].box.id;
    for (char& c : id) c = c == '/' ? '_' : c;
    taken.push_back(box(id.c_str(), "slab", 500.0, 500.0, 1.0, 1.0, 0.0, 1.0));
    const auto kept = taken;
    std::string error;
    CHECK_FALSE(greyRoomsIntoBoxes(r, taken, &error));
    CHECK(contains(error, "is already a row's"));
    REQUIRE(taken.size() == kept.size());
    CHECK(taken[0].source == kept[0].source);
    GreyRooms twice = r;
    twice.pieces.push_back(twice.pieces[0]);
    CHECK_FALSE(greyRoomsIntoBoxes(twice, boxes, &error));
    CHECK(contains(error, "is used twice"));
    GreyRooms stray = r;
    stray.hosts.push_back(99);
    CHECK_FALSE(greyRoomsIntoBoxes(stray, boxes, &error));
    CHECK(contains(error, "not a row"));
    CHECK(boxes.size() == world().size());
}

namespace {

double thinnest(const greyroom_detail::Aabb& a) { return std::min({a.x1 - a.x0, a.y1 - a.y0, a.z1 - a.z0}); }

} // namespace

TEST_CASE("subtract leaves no slab thinner than kGreyRoomEps, and keeps one just thicker") {
    using greyroom_detail::Aabb;
    const Aabb solid{-5.4, 5.4, -5.4, 5.4, 0.0, 3.0};
    // A door's cut through the +y wall whose outer edge stands 3.6e-15 m inside the solid's face, by rounding.
    const Aabb rounded{-0.5, 0.5, 5.0, 5.4 - 3.6e-15, 0.882, 2.982};
    REQUIRE(5.4 - rounded.y1 > 0.0);
    std::vector<Aabb> out;
    greyroom_detail::subtract(solid, rounded, out);
    CHECK(out.size() == 5); // the x slabs, the -y slab, the slabs under and over: no sheet at +y
    for (const Aabb& a : out) CHECK(thinnest(a) >= kGreyRoomEps);
    // 2e-6 m inside: a real slab, kept.
    const Aabb inside{-0.5, 0.5, 5.0, 5.4 - 2e-6, 0.882, 2.982};
    out.clear();
    greyroom_detail::subtract(solid, inside, out);
    REQUIRE(out.size() == 6);
    int thin = 0;
    for (const Aabb& a : out) thin += thinnest(a) < 1e-5 ? 1 : 0;
    CHECK(thin == 1);
    // The edge exactly on the face: no slab, as before.
    out.clear();
    greyroom_detail::subtract(solid, Aabb{-0.5, 0.5, 5.0, 5.4, 0.882, 2.982}, out);
    CHECK(out.size() == 5);
}

TEST_CASE("a narrow door through a turned host leaves no sheet across it") {
    // A 17 x 14 m host turned 238.41 degrees, an 8 x 10 m room in it, a 1.00 m door on W1 through 0.400 m of the host's
    // wall: a real build's figures, where the passage's depth read from the turned corners differed from the host's own
    // face by rounding and left a piece 1.000 x 3.6e-15 m across the door, the host's full height.
    const std::vector<MassingBox> boxes = {box("HOST-L", "slab", 1697.26, 1507.63, 17.0, 14.0, -0.46, 33.09, 238.41)};
    const GreyRooms r = build("RM-01,-,HOST-L,-,-,-,8.00,10.00,2.80,0.00,1.60,host+1.342,door:W1:4.00:1.00:2.10:0:out,-,box,-,yes\n", boxes);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    REQUIRE_FALSE(r.pieces.empty());
    for (const GreyPiece& p : r.pieces) {
        INFO(p.box.id);
        CHECK(std::min({p.box.sx, p.box.sy, p.box.z1 - p.box.z0}) >= 0.001);
    }
}

namespace {

// Any piece but a run holds the point: what one walking up a run meets over its head.
bool blockedAt(const GreyRooms& r, double x, double y, double z) {
    for (const GreyPiece& p : r.pieces)
        if (p.kind != GreyPieceKind::Run && interiorBoxHolds(p.box, x, y, z)) return true;
    return false;
}

int liningsOf(const GreyRooms& r, std::size_t room) {
    int n = 0;
    for (const GreyPiece& p : r.pieces) n += p.kind == GreyPieceKind::Lining && p.room == room ? 1 : 0;
    return n;
}

} // namespace

TEST_CASE("grey room p: a stair rising into the room above cuts that room's floor lining over its hole") {
    const auto boxes = world();
    const std::string upper = "RM-02,-,HOST-A,8,10,3,-,-,-,-,-,host+4.15,-,-,box,-,yes\n";
    const GreyRooms r = build(carvedRow("RM-01", "stair:ceiling:4:8:1.2:3:RM-02") + upper, boxes);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Carved);
    REQUIRE(r.plans[1].fate == GreyRoomFate::Carved);
    const GreyPiece* run = nullptr;
    for (const GreyPiece& p : r.pieces)
        if (p.kind == GreyPieceKind::Run) run = &p;
    REQUIRE(run != nullptr);
    CHECK(run->box.slopeTo == doctest::Approx(4.15)); // the floor above
    // Its top at the hole's far edge (w 4.5; turned 90 degrees, its u runs up +y): over the last 2.6 m, 1.8 m clear.
    const double top = run->box.cy + run->box.sx * 0.5;
    CHECK(top == doctest::Approx(4.5));
    const double pitch = (run->box.slopeTo - run->box.slopeFrom) / run->box.sx;
    int blocked = 0;
    for (int b = 1; b <= 26; ++b)
        for (int k = -1; k <= 1; ++k)
            for (int up = 1; up <= 36; ++up) {
                const double back = b * 0.1, z = run->box.slopeTo - back * pitch + up * 0.05;
                blocked += blockedAt(r, k * 0.25, top - back, z) ? 1 : 0;
            }
    CHECK(blocked == 0);
    // The lining above: /FLOOR, /FLOOR2 on, each where the whole lining was and clear of the hole, the hole's area less.
    int parts = 0;
    double area = 0.0;
    for (const GreyPiece& p : r.pieces) {
        if (p.kind != GreyPieceKind::Lining || p.room != 1) continue;
        ++parts;
        area += p.box.sx * p.box.sy;
        INFO(p.box.id);
        CHECK(p.box.id == (parts == 1 ? std::string("RM-02/FLOOR") : "RM-02/FLOOR" + std::to_string(parts)));
        CHECK(p.box.z0 == doctest::Approx(4.15));
        CHECK(p.box.z1 == doctest::Approx(4.17));
        CHECK(std::fabs(p.box.cx) + p.box.sx * 0.5 <= 4.0 + 1e-9);
        CHECK(std::fabs(p.box.cy) + p.box.sy * 0.5 <= 5.0 + 1e-9);
        const bool clear = p.box.cx + p.box.sx * 0.5 <= -0.6 + 1e-9 || p.box.cx - p.box.sx * 0.5 >= 0.6 - 1e-9 ||
                           p.box.cy + p.box.sy * 0.5 <= 1.5 + 1e-9 || p.box.cy - p.box.sy * 0.5 >= 4.5 - 1e-9;
        CHECK(clear);
    }
    CHECK(parts == 4);
    CHECK(area == doctest::Approx(80.0 - 1.2 * 3.0));
    CHECK_FALSE(blockedAt(r, 0.0, 3.0, 4.16)); // over the hole
    CHECK(blockedAt(r, 0.0, -3.0, 4.16));      // the rest of the floor above stays
    CHECK(liningsOf(r, 0) == 1);               // the room below keeps its one lining

    // No run below: each lining stays one whole piece, as before.
    const GreyRooms plain = build(carvedRow("RM-01", "-") + upper, boxes);
    REQUIRE(plain.plans[1].fate == GreyRoomFate::Carved);
    for (const GreyPiece& p : plain.pieces) {
        if (p.kind != GreyPieceKind::Lining) continue;
        CHECK(p.box.id == (p.room == 0 ? "RM-01/FLOOR" : "RM-02/FLOOR"));
        CHECK(p.box.sx == doctest::Approx(8.0));
        CHECK(p.box.sy == doctest::Approx(10.0));
    }
    CHECK(liningsOf(plain, 0) == 1);
    CHECK(liningsOf(plain, 1) == 1);
    // A stair leading out or nowhere cuts no lining of the room above.
    const GreyRooms nowhere = build(carvedRow("RM-01", "stair:ceiling:4:8:1.2:3:none") + upper, boxes);
    CHECK(liningsOf(nowhere, 1) == 1);

    // A stair that uses a built row as its run cuts the lining above as well.
    auto withRun = world();
    withRun.push_back(box("RUN-A", "ramp", 0.0, 0.0, 3.0, 1.0, 1.0, 4.0));
    const GreyRooms uses = build(carvedRow("RM-01", "stair:ceiling:4:8:1.2:3:RM-02:RUN-A") + upper, withRun);
    REQUIRE(uses.plans[0].fate == GreyRoomFate::Carved);
    REQUIRE(uses.plans[1].fate == GreyRoomFate::Carved);
    CHECK_FALSE(blockedAt(uses, 0.0, 3.0, 4.16));
    CHECK(liningsOf(uses, 1) == 4);

    // In a turned host the hole is found in the room above's own frame.
    const std::vector<MassingBox> turned{box("HOST-T", "slab", 100.0, 200.0, 20.0, 30.0, 0.0, 10.0, 30.0)};
    const GreyRooms t = build("RM-01,-,HOST-T,8,10,3,-,-,-,-,-,host+1,stair:ceiling:4:8:1.2:3:RM-02,-,box,-,yes\n"
                              "RM-02,-,HOST-T,8,10,3,-,-,-,-,-,host+4.15,-,-,box,-,yes\n",
                              turned);
    REQUIRE(t.plans[0].fate == GreyRoomFate::Carved);
    REQUIRE(t.plans[1].fate == GreyRoomFate::Carved);
    const double a = t.plans[1].rot * 3.14159265358979323846 / 180.0;
    CHECK_FALSE(blockedAt(t, 100.0 - 3.0 * std::sin(a), 200.0 + 3.0 * std::cos(a), 4.16));
    CHECK(blockedAt(t, 100.0 + 3.0 * std::sin(a), 200.0 - 3.0 * std::cos(a), 4.16));
    CHECK(liningsOf(t, 1) == 4);
}
