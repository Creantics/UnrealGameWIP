// GreyRoom: rooms for the grey build, carved into a host box or drawn as a shell (made-up ids and numbers only).
#include "ftcore/GreyRoom.h"

#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <cmath>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

const char* const kHeader = "room,anchor,host,w,d,h,pw,pd,ph,u,v,floor,openings,keeps,shape,scenes\n";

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
    return std::string(id) + ",-,HOST-A,8,10,3,-,-,-," + uv + "," + floor + "," + openings + ",-,box,-\n";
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
                        "POST-B;POST-A,box,1-01;1-02\n");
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
    const std::string good = "-,HOST-A,8,10,3,-,-,-,-,-,host+0,-,-,box,-\n";
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "ROOM-1," + good, out, &error));
    CHECK(contains(error, "RM-"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01," + good + "RM-01," + good, out, &error));
    CHECK(contains(error, "used twice"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01,-,HOST-A,8\n", out, &error));
    CHECK(contains(error, "16 columns"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01,-,HOST-A,8,10,3,-,-,-,-,-,host+0,hatch:U1:5:1:2:0:out,-,box,-\n", out, &error));
    CHECK(contains(error, "kind"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01,-,HOST-A,8,10,3,-,-,-,-,-,host+0,door:Q:5:1:2:0:out,-,box,-\n", out, &error));
    CHECK(contains(error, "face"));
    CHECK_FALSE(greyRoomsParse(std::string(kHeader) + "RM-01,-,HOST-A,8,ten,3,-,-,-,-,-,host+0,-,-,box,-\n", out, &error));
    CHECK(contains(error, "number"));
    CHECK_FALSE(greyRoomsParse("room,host\nRM-01,HOST-A\n", out, &error));
    CHECK(contains(error, "header"));
}

TEST_CASE("grey room 3: each dimension on record, else proposed and marked; neither refuses with the dimension named") {
    const auto boxes = world();
    const GreyRooms a = build("RM-01,-,HOST-A,8,10,3,-,-,-,-,-,host+1,-,-,box,-\n", boxes);
    CHECK(a.plans[0].fate == GreyRoomFate::Carved);
    CHECK(a.plans[0].source[2] == GreySizeSource::Record);
    CHECK_FALSE(a.plans[0].proposed);
    const GreyRooms b = build("RM-01,-,HOST-A,8,10,-,-,-,3.5,-,-,host+1,-,-,box,-\n", boxes);
    CHECK(b.plans[0].source[2] == GreySizeSource::Proposed);
    CHECK(b.plans[0].size[2] == doctest::Approx(3.5));
    CHECK(b.plans[0].proposed);
    const GreyRooms c = build("RM-01,-,HOST-A,8,-,3,-,-,-,-,-,host+1,-,-,box,-\n", boxes);
    CHECK(c.plans[0].fate == GreyRoomFate::Refused);
    CHECK(contains(c.plans[0].why, "no depth on record or proposed"));
    CHECK(c.refused == 1);
}

TEST_CASE("grey room 4: an anchor gives the room its centre, turn and floor") {
    const GreyRooms r = build("RM-01,ANC-B,HOST-A,8,10,3,-,-,-,-,-,anchor,-,-,box,-\n", world());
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
    const GreyRooms tight = build("RM-01,-,HOST-A,8,3,3,-,-,-,-,-,host+1,stair:ceiling:4:1:1.2:1:none,-,box,-\n", boxes);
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
    const GreyRooms r = build("RM-01,ANC-A,none,6,8,3,-,-,-,-,-,anchor,-,-,box,-\n", world());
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
    const GreyRooms r = build("RM-01,-,HOST-T,8,10,3,-,-,-,2,3,host+1,door:W0:4:1.6:2.2:0:out,-,box,-\n", boxes);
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
    const GreyRooms r = build("RM-01,ANC-D,none,6,8,3,-,-,-,-,-,anchor,door:N:3:1.6:2.2:0:out,-,box,-\n", boxes);
    CHECK(contains(r.plans[0].why, "of a diagonal"));
}

TEST_CASE("grey room 18: the same input gives the same pieces in the same order") {
    const std::string body = carvedRow("RM-01", "door:U0:5:1.6:2.2:0:out;roof:ceiling:4:5:2:2:out", "-4.2,0") +
                             carvedRow("RM-02", "window:W0:4:2:1:1:out", "4.2,0") + "RM-03,ANC-A,none,6,8,3,-,-,-,-,-,anchor,-,-,box,-\n";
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
    const auto rs = rows("RM-01,ANC-A,none,6,8,3,-,-,-,-,-,anchor,door:U1:4:1.6:2.2:0:out,-,box,2-01\n");
    GreyRooms r;
    greyRoomsBuild(rs, boxes, nullptr, r);
    const std::string line = greyRoomLine(rs[0], r.plans[0], boxes);
    CHECK(line.rfind("RM-01 shell at ANC-A; w 6.00 record, d 8.00 record, h 3.00 record; floor 2.00", 0) == 0);
    CHECK(contains(line, "1 openings"));
    CHECK(contains(line, "shell pieces"));
    CHECK_FALSE(contains(line, "2-01"));
}

TEST_CASE("grey room 20: a row with neither an anchor nor a host has no record: skipped and counted, not refused") {
    const GreyRooms r = build("RM-01,-,none,8,10,3,-,-,-,-,-,host+0,-,-,box,-\n" + carvedRow("RM-02", "-"), world());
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
}

TEST_CASE("grey room c: a built row inside a room refuses it unless the room keeps it; a row turned 90 degrees counts") {
    auto boxes = world();
    boxes.push_back(box("POST-A", "post", 50.0, 50.0, 0.5, 0.5, 2.0, 4.0));
    boxes.push_back(box("WALL-A", "wall", 50.5, 48.0, 10.0, 0.5, 2.0, 4.0, 90.0)); // long side along y, through the room
    const GreyRooms refused = build("RM-01,ANC-A,none,6,8,3,-,-,-,-,-,anchor,-,POST-A,box,-\n", boxes);
    CHECK(refused.plans[0].fate == GreyRoomFate::Refused);
    CHECK(contains(refused.plans[0].why, "WALL-A"));
    CHECK_FALSE(contains(refused.plans[0].why, "POST-A"));
    const GreyRooms kept = build("RM-01,ANC-A,none,6,8,3,-,-,-,-,-,anchor,-,POST-A;WALL-A,box,-\n", boxes);
    CHECK(kept.plans[0].fate == GreyRoomFate::Shell);
    CHECK(kept.plans[0].kept == 2);
    boxes[4].rot = 0.0; // the wall moved clear of the room: keeping the post alone is enough
    boxes[4].cy = 60.0;
    CHECK(build("RM-01,ANC-A,none,6,8,3,-,-,-,-,-,anchor,-,POST-A,box,-\n", boxes).plans[0].fate == GreyRoomFate::Shell);
}

TEST_CASE("grey room d: rooms stacked in one host need the slab between them") {
    const auto boxes = world();
    const std::string lower = "RM-01,-,HOST-A,8,10,3,-,-,-,-,-,host+1,-,-,box,-\n";
    const GreyRooms touching = build(lower + "RM-02,-,HOST-A,8,10,3,-,-,-,-,-,host+4,-,-,box,-\n", boxes);
    CHECK(touching.plans[0].fate == GreyRoomFate::Refused);
    CHECK(touching.plans[1].fate == GreyRoomFate::Refused);
    CHECK(contains(touching.plans[0].why, "slab of RM-02"));
    const GreyRooms slab = build(lower + "RM-02,-,HOST-A,8,10,3,-,-,-,-,-,host+4.15,-,-,box,-\n", boxes);
    CHECK(slab.plans[0].fate == GreyRoomFate::Carved);
    CHECK(slab.plans[1].fate == GreyRoomFate::Carved);
    CHECK(solidAt(slab, 0.0, 0.0, 4.07));
}

TEST_CASE("grey room e: a round room is drawn as its bounding square and logged so; unequal sides refuse") {
    const auto boxes = world();
    const auto rs = rows("RM-01,ANC-A,none,8,8,3,-,-,-,-,-,anchor,-,-,round,-\n");
    GreyRooms r;
    greyRoomsBuild(rs, boxes, nullptr, r);
    REQUIRE(r.plans[0].fate == GreyRoomFate::Shell);
    CHECK(contains(greyRoomLine(rs[0], r.plans[0], boxes), "round, drawn as its bounding square"));
    CHECK(contains(build("RM-01,ANC-A,none,8,6,3,-,-,-,-,-,anchor,-,-,round,-\n", boxes).plans[0].why, "equal width and depth"));
}

TEST_CASE("grey room f: each dimension's source in the log line is record or proposed, and a proposed one marks the room") {
    const auto boxes = world();
    const auto rs = rows("RM-01,-,HOST-A,8,-,-,-,10,3,-,-,host+1,-,-,box,-\n");
    GreyRooms r;
    greyRoomsBuild(rs, boxes, nullptr, r);
    const std::string line = greyRoomLine(rs[0], r.plans[0], boxes);
    CHECK(contains(line, "w 8.00 record, d 10.00 proposed, h 3.00 proposed"));
    CHECK(contains(line, "marked: a proposed size"));
    CHECK(r.plans[0].proposed);
    const auto none = rows("RM-01,-,HOST-A,8,-,3,-,-,-,-,-,host+1,-,-,box,-\n");
    GreyRooms n;
    greyRoomsBuild(none, boxes, nullptr, n);
    CHECK(contains(greyRoomLine(none[0], n.plans[0], boxes), "d - none"));
}

TEST_CASE("grey room burial: under the ground when its lowest ground stands over its top") {
    CHECK(greyBurial(80.0, 80.0, 53.8, 58.2) == GreyBurial::Buried);
    CHECK(greyBurial(5.0, 9.0, 6.0, 10.0) == GreyBurial::Part);
    CHECK(greyBurial(1.0, 2.0, 3.0, 6.0) == GreyBurial::Open);
}
