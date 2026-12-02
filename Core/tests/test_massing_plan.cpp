// A world's massing table (ftcore/MassingPlan.h): the CSV reader, the roles and finishes the build
// gives each box, the corners and engine-frame meshes, the shared-top nudges and the Landscape grid.
// Made-up tables only: the real one is kept outside the repo. Ids and numbers only.

#include "AllocCounter.h"
#include "ftcore/GlassSurface.h"
#include "ftcore/MassingPlan.h"

#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace ftcore;

namespace {

constexpr const char* kHeader = "id,row,src,name,kind,cx,cy,sx,sy,rot,z0,z1,ground,cover,note,slope\n";

std::string table(const std::string& rows) {
    return std::string("\"# a comment line, quoted\"\n") + kHeader + rows;
}

bool near(double a, double b, double eps = 1e-9) { return std::fabs(a - b) <= eps; }

MassingBox flatBox(double cx, double cy, double sx, double sy, double rot, double z0, double z1) {
    MassingBox b;
    b.id = "B";
    b.kind = "slab";
    b.cover = true;
    b.cx = cx;
    b.cy = cy;
    b.sx = sx;
    b.sy = sy;
    b.rot = rot;
    b.z0 = z0;
    b.z1 = z1;
    return b;
}

MassingVec sub(const MassingVec& a, const MassingVec& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
MassingVec cross(const MassingVec& a, const MassingVec& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double dot(const MassingVec& a, const MassingVec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Every quad's (b - a) x (c - a) points into the solid, and every edge is walked once each way.
void checkMeshWinding(const MassingMesh& m) {
    MassingVec centroid;
    for (const MassingVec& p : m.v) {
        centroid.x += p.x / 8.0;
        centroid.y += p.y / 8.0;
        centroid.z += p.z / 8.0;
    }
    std::map<std::pair<int, int>, int> edges;
    for (const auto& q : m.quads) {
        const MassingVec n = cross(sub(m.v[q[1]], m.v[q[0]]), sub(m.v[q[2]], m.v[q[0]]));
        MassingVec mid;
        for (const std::uint8_t k : q) {
            mid.x += m.v[k].x / 4.0;
            mid.y += m.v[k].y / 4.0;
            mid.z += m.v[k].z / 4.0;
        }
        CHECK(dot(n, sub(mid, centroid)) < 0.0);
        for (std::size_t k = 0; k < 4; ++k) ++edges[{q[k], q[(k + 1) % 4]}];
    }
    CHECK(edges.size() == 24);
    for (const auto& [e, count] : edges) {
        CHECK(count == 1);
        CHECK(edges.count({e.second, e.first}) == 1);
    }
}

} // namespace

TEST_CASE("massing: the table is read by column name, names and notes skipped") {
    const std::string csv = table(
        "BLD-001_1,BLD-001,BLD,\"Tower (\"\"the top\"\"), north\",slab,110,500,24,60,0.0,79.5,102,80,True,a note,\n"
        "K-7,BLD-009,BLD,kit,deck,10.5,-20,8,4,30,13,13.5,13,False,\"two\nlines\",\"x 13.00 to 16.33, 0.5 thick\"\r\n"
        "\n"
        "# a comment between rows\n"
        "W1,,WALL,,barrier,0,500,1000,0.5,90,-10,60,0,False,,\n");
    std::vector<MassingBox> boxes;
    std::string error;
    REQUIRE_MESSAGE(importMassingBoxes(csv, boxes, &error), error);
    REQUIRE(boxes.size() == 3);

    const MassingBox& a = boxes[0];
    CHECK(a.id == "BLD-001_1");
    CHECK(a.kind == "slab");
    CHECK(a.source == MassingSource::Plan);
    CHECK(a.cover);
    CHECK(a.cx == 110.0);
    CHECK(a.cy == 500.0);
    CHECK(a.sx == 24.0);
    CHECK(a.sy == 60.0);
    CHECK(a.z0 == 79.5);
    CHECK(a.z1 == 102.0);
    CHECK_FALSE(a.sloped);

    const MassingBox& k = boxes[1];
    CHECK(k.id == "K-7");
    CHECK_FALSE(k.cover);
    CHECK(k.rot == 30.0);
    CHECK(k.cy == -20.0);
    CHECK(k.sloped);
    CHECK(k.slopeFrom == 13.0);
    CHECK(near(k.slopeTo, 16.33));
    CHECK(k.slopeThick == 0.5);

    CHECK(boxes[2].source == MassingSource::Wall);
    CHECK(massingRole(boxes[2]) == MassingRole::Wall);
}

TEST_CASE("massing: a slope without a thickness, and the sources") {
    const std::string csv = table("R,,INV,,ramp,0,0,10,4,0,0,10,0,True,,x 10.00 to 4.00\n"
                                  "Z1,,Z,,zone_slope,0,0,10,4,0,0,1,0,True,,x 1 to 2\n"
                                  "O1,,OPEN,,box,0,0,1,1,0,0,1,0,True,,\n"
                                  "P1,,PROXY,,crane,0,0,1,1,0,0,1,0,True,,\n");
    std::vector<MassingBox> boxes;
    std::string error;
    REQUIRE_MESSAGE(importMassingBoxes(csv, boxes, &error), error);
    REQUIRE(boxes.size() == 4);
    CHECK(boxes[0].source == MassingSource::Invented);
    CHECK(boxes[0].slopeFrom == 10.0);
    CHECK(boxes[0].slopeTo == 4.0);
    CHECK(boxes[0].slopeThick < 0.0);
    CHECK(boxes[1].source == MassingSource::Zone);
    CHECK(boxes[2].source == MassingSource::Open);
    CHECK(boxes[3].source == MassingSource::Proxy);
}

TEST_CASE("massing: errors name the line") {
    struct Bad {
        std::string csv;
        const char* says;
    };
    const Bad bad[] = {
        {"id,src,kind,cx,cy,sx,sy,rot,z0,z1,cover\nA,BLD,slab,0,0,1,1,0,0,1,True\n", "no column slope"},
        {"id,src,kind,cx,cy,sx,sy,rot,z0,z1,cover,slope,id\nA,BLD,slab,0,0,1,1,0,0,1,True,,A\n", "column id twice"},
        {table("A,,BLD,,slab,0,0,1,1,0,0,1,0,True,,\nA,,BLD,,slab,0,0,1,1,0,0,1,0,True,,\n"), "line 4: id A twice"},
        {table("A,,BLD,,slab,0,zero,1,1,0,0,1,0,True,,\n"), "line 3: A: cy is not a number"},
        {table("A,,BLD,,slab,0,,1,1,0,0,1,0,True,,\n"), "cy is not a number"},
        {table("A,,BLD,,slab,0,0,1,1,0,0,1,0,True\n"), "line 3: 14 fields where the header has 16"},
        {table("A,,BLD,,slab,0,0,1,1,0,0,1,0,True,,y 1 to 2\n"), "A: slope must be"},
        {table("A,,BLD,,slab,0,0,1,1,0,0,1,0,True,,x 1 to 2 thick\n"), "A: slope must be"},
        {table("A,,BLD,,slab,0,0,1,1,0,0,1,0,True,,\"x 1 to 2, 0 thick\"\n"), "A: slope must be"},
        {table("a1,,BLD,,slab,0,0,1,1,0,0,1,0,True,,\n"), "id must be"},
        {table("A,,XYZ,,slab,0,0,1,1,0,0,1,0,True,,\n"), "A: unknown src"},
        {table("A,,BLD,,Slab,0,0,1,1,0,0,1,0,True,,\n"), "A: kind must be"},
        {table("A,,BLD,,slab,0,0,0,1,0,0,1,0,True,,\n"), "A: sx and sy must be > 0"},
        {table("A,,BLD,,slab,0,0,1,1,0,2,1,0,True,,\n"), "A: z1 under z0"},
        {table("A,,BLD,,slab,0,0,1,1,0,0,1,0,yes,,\n"), "A: cover must be True or False"},
        {table("A,,BLD,\"open,slab,0,0,1,1,0,0,1,0,True,,\n"), "line 3: a quoted field is never closed"},
        {table("A,,BLD,\"x\"y,slab,0,0,1,1,0,0,1,0,True,,\n"), "line 3: text after a closing quote"},
        {"# only a comment\n", "no header row"},
    };
    for (const Bad& b : bad) {
        CAPTURE(b.csv);
        std::vector<MassingBox> boxes;
        std::string error;
        CHECK_FALSE(importMassingBoxes(b.csv, boxes, &error));
        CHECK_MESSAGE(error.find(b.says) != std::string::npos, error);
    }
}

TEST_CASE("massing: roles in the build's order, and finishes") {
    MassingBox b = flatBox(0, 0, 1, 1, 0, 0, 1);
    b.kind = "interior";
    b.source = MassingSource::Zone;
    CHECK(massingRole(b) == MassingRole::Zone); // a zone wins over a hidden kind
    b.source = MassingSource::Open;
    CHECK(massingRole(b) == MassingRole::Hidden); // a hidden kind wins over an open option
    for (const char* kind : {"trigger", "underpass"}) {
        b.kind = kind;
        CHECK(massingRole(b) == MassingRole::Hidden);
    }
    b.kind = "box";
    CHECK(massingRole(b) == MassingRole::Open);
    b.source = MassingSource::Proxy;
    CHECK(massingRole(b) == MassingRole::Proxy);
    b.source = MassingSource::Wall;
    CHECK(massingRole(b) == MassingRole::Wall);
    CHECK(massingBuilt(MassingRole::Wall));
    CHECK_FALSE(massingVisible(MassingRole::Wall));

    b.source = MassingSource::Plan;
    b.cover = false;
    CHECK(massingRole(b) == MassingRole::Kit);
    CHECK(massingFinish(b) == MassingFinish::Plain);
    b.kind = "wall";
    CHECK(massingFinish(b) == MassingFinish::Wall);
    b.kind = "deck";
    CHECK(massingFinish(b) == MassingFinish::Plain); // a kit deck stays plain
    b.cover = true;
    CHECK(massingRole(b) == MassingRole::Named);
    for (const char* kind : {"deck", "pier", "bridge", "quay"}) {
        b.kind = kind;
        CHECK(massingFinish(b) == MassingFinish::Deck);
    }
    b.kind = "wall";
    CHECK(massingFinish(b) == MassingFinish::Plain); // a named wall stays plain
    b.source = MassingSource::Invented;
    CHECK(massingRole(b) == MassingRole::Named);

    for (const MassingRole r : {MassingRole::Zone, MassingRole::Hidden, MassingRole::Open, MassingRole::Proxy})
        CHECK_FALSE(massingBuilt(r));
    CHECK(massingVisible(MassingRole::Kit));
    CHECK(massingVisible(MassingRole::Named));
}

TEST_CASE("massing: a flat box's corners, its nudge and its least height") {
    const MassingBox b = flatBox(100, 200, 20, 10, 90, 5, 15);
    std::array<MassingVec, 8> c;
    massingCorners(b, 0.0, c);
    // rot 90: u runs north, w runs west.
    CHECK(near(c[0].x, 105, 1e-9));
    CHECK(near(c[0].y, 190, 1e-9));
    CHECK(near(c[1].x, 105, 1e-9));
    CHECK(near(c[1].y, 210, 1e-9));
    CHECK(near(c[2].x, 95, 1e-9));
    CHECK(near(c[2].y, 210, 1e-9));
    for (std::size_t k = 0; k < 4; ++k) {
        CHECK(c[k].z == 5.0);
        CHECK(c[k + 4].z == 15.0);
        CHECK(near(c[k + 4].x, c[k].x));
        CHECK(near(c[k + 4].y, c[k].y));
    }
    massingCorners(b, -0.04, c);
    CHECK(near(c[4].z, 14.96));
    const MassingBox thin = flatBox(0, 0, 1, 1, 0, 3, 3);
    massingCorners(thin, -0.02, c);
    CHECK(near(c[4].z, 3.0 + kMassingMinHeight));
}

TEST_CASE("massing: a sloped box's top runs along u, its bottom by its kind") {
    MassingBox b = flatBox(0, 0, 10, 4, 0, 2, 9);
    b.sloped = true;
    b.slopeFrom = 13.0;
    b.slopeTo = 16.0;
    b.slopeThick = 0.5;
    std::array<MassingVec, 8> c;
    massingCorners(b, -1.0, c); // the nudge leaves sloped boxes alone
    CHECK(near(c[4].x, -5.0));
    CHECK(near(c[4].z, 13.0));
    CHECK(near(c[5].z, 16.0));
    CHECK(near(c[6].z, 16.0));
    CHECK(near(c[7].z, 13.0));
    CHECK(near(c[0].z, 12.5));
    CHECK(near(c[1].z, 15.5));

    b.slopeThick = -1.0;
    massingCorners(b, 0.0, c);
    for (std::size_t k = 0; k < 4; ++k) CHECK(c[k].z == 2.0);

    b.source = MassingSource::Zone;
    b.slopeThick = 0.5; // a zone's plate ignores the thickness
    massingCorners(b, 0.0, c);
    CHECK(near(c[4].z, 13.0 + kMassingZonePlate));
    CHECK(near(c[0].z, 12.0));
    CHECK(near(c[5].z, 16.0 + kMassingZonePlate));
}

TEST_CASE("massing: a named cliff cover is a navigation obstacle; nothing else is") {
    MassingBox b = flatBox(0, 0, 10, 4, 0, 2, 9);
    b.kind = "cliff";
    b.source = MassingSource::Invented;
    CHECK(massingNavObstacle(b));
    b.source = MassingSource::Plan;
    CHECK(massingNavObstacle(b));
    b.cover = false; // kit
    CHECK_FALSE(massingNavObstacle(b));
    b.cover = true;
    for (const MassingSource s : {MassingSource::Zone, MassingSource::Open, MassingSource::Proxy, MassingSource::Wall}) {
        b.source = s;
        CHECK_FALSE(massingNavObstacle(b));
    }
    b.source = MassingSource::Plan;
    for (const char* kind : {"deck", "plate", "ramp", "slab", "interior"}) {
        b.kind = kind;
        CHECK_FALSE(massingNavObstacle(b));
    }
}

TEST_CASE("massing: an obstacle's null strips tile its footprint, each rising at most the strip rise") {
    // A flat box is one strip over its whole footprint, the margin past its bottom and top.
    MassingBox f = flatBox(0, 0, 10, 4, 30, 2, 9);
    REQUIRE(massingNullBandCount(f) == 1);
    MassingNullBand n = massingNullBand(f, 0);
    CHECK(near(n.u0, -5.0));
    CHECK(near(n.u1, 5.0));
    CHECK(near(n.w0, -2.0));
    CHECK(near(n.w1, 2.0));
    CHECK(near(n.z0, 2.0 - kMassingNullMargin));
    CHECK(near(n.z1, 9.0 + kMassingNullMargin));

    // A 2 m slab rising 3 m over 12 m: six strips of 2 m, each covering its own share of the slab.
    MassingBox s = flatBox(0, 0, 12, 4, 0, 0, 0);
    s.sloped = true;
    s.slopeFrom = 10.0;
    s.slopeTo = 13.0;
    s.slopeThick = 2.0;
    REQUIRE(massingNullBandCount(s) == 6);
    double u = -6.0;
    for (std::size_t i = 0; i < 6; ++i) {
        n = massingNullBand(s, i);
        CHECK(near(n.u0, u, 1e-12));
        CHECK(near(n.u1, u + 2.0, 1e-12));
        CHECK(near(n.w0, -2.0));
        CHECK(near(n.w1, 2.0));
        const double top0 = 10.0 + 0.5 * static_cast<double>(i), top1 = top0 + 0.5;
        CHECK(near(n.z0, top0 - 2.0 - kMassingNullMargin, 1e-12));
        CHECK(near(n.z1, top1 + kMassingNullMargin, 1e-12));
        CHECK(n.z1 - n.z0 <= 2.0 + kMassingNullRise + 2.0 * kMassingNullMargin + 1e-12);
        u = n.u1;
    }
    CHECK(near(u, 6.0));
    // An index past the last is the last.
    CHECK(near(massingNullBand(s, 99).u0, massingNullBand(s, 5).u0));

    // Falling the other way: the same strips, the high end first.
    s.slopeFrom = 13.0;
    s.slopeTo = 10.0;
    REQUIRE(massingNullBandCount(s) == 6);
    n = massingNullBand(s, 0);
    CHECK(near(n.z1, 13.0 + kMassingNullMargin));
    CHECK(near(n.z0, 12.5 - 2.0 - kMassingNullMargin));

    // A rise that isn't a whole number of strips rounds up; one within a strip is one strip.
    s.slopeTo = 10.0 + 3.1;
    s.slopeFrom = 10.0;
    CHECK(massingNullBandCount(s) == 7);
    s.slopeTo = 10.4;
    CHECK(massingNullBandCount(s) == 1);
    n = massingNullBand(s, 0);
    CHECK(near(n.z0, 10.0 - 2.0 - kMassingNullMargin));
    CHECK(near(n.z1, 10.4 + kMassingNullMargin));

    // Without a thickness the slab reaches down to z0: each strip runs from z0.
    s.slopeTo = 13.0;
    s.slopeThick = -1.0;
    s.z0 = 4.0;
    n = massingNullBand(s, 3);
    CHECK(near(n.z0, 4.0 - kMassingNullMargin));
    CHECK(near(n.z1, 12.0 + kMassingNullMargin));

    // A cliff steep enough to want more strips than the cap gets the cap; a NaN slope gets one.
    s.slopeTo = 10.0 + kMassingNullRise * 5000.0;
    CHECK(massingNullBandCount(s) == kMassingNullMaxBands);
    s.slopeTo = std::nan("");
    CHECK(massingNullBandCount(s) == 1);
}

TEST_CASE("massing: the engine frame reads true from above") {
    // The square's centre is the origin; north is -Y; east is +X.
    const MassingVec centre = massingEnginePoint(1000, 500, 500, 7);
    CHECK(centre.x == 0.0);
    CHECK(centre.y == 0.0);
    CHECK(centre.z == 7.0);
    const MassingVec north = massingEnginePoint(1000, 500, 900, 0);
    CHECK(north.y == -400.0);
    const MassingVec east = massingEnginePoint(1000, 950, 500, 0);
    CHECK(east.x == 450.0);

    // A box turned 30 degrees counter-clockwise points its u axis where Unreal's yaw of -30 points X.
    const MassingBox b = flatBox(500, 500, 20, 2, 30, 0, 1);
    std::array<MassingVec, 8> c;
    massingCorners(b, 0.0, c);
    const MassingVec p1 = massingEnginePoint(1000, c[1].x, c[1].y, 0), p2 = massingEnginePoint(1000, c[2].x, c[2].y, 0);
    const double yaw = massingEngineYaw(b.rot) * 3.14159265358979323846 / 180.0;
    CHECK(near((p1.x + p2.x) / 2, 10.0 * std::cos(yaw), 1e-9));
    CHECK(near((p1.y + p2.y) / 2, 10.0 * std::sin(yaw), 1e-9));
}

TEST_CASE("massing: a tilted box's cube lays its top on the box's plane, its yaw on the box's rotation") {
    // Unreal's rotator as its matrix (FRotationTranslationMatrix): the rows are the images of local X, Y and Z.
    const double toRad = 3.14159265358979323846 / 180.0;
    struct Case {
        double rot, riseU, riseW;
    };
    for (const Case k : {Case{0.0, 0.0, 0.0}, Case{30.0, 0.1, 0.0}, Case{-120.0, 0.05, -0.08}, Case{75.0, -0.2, 0.15},
                         Case{200.0, 0.0, 0.12}}) {
        MassingBox b = flatBox(10, -4, 6, 2, k.rot, 1.0, 1.35);
        b.riseU = k.riseU;
        b.riseW = k.riseW;
        const double h = b.z1 - b.z0;
        const MassingCubePose pose = massingCubePose(b, h);
        CHECK(near(pose.yaw, massingEngineYaw(k.rot)));
        if (k.riseU == 0.0 && k.riseW == 0.0) {
            CHECK(pose.pitch == 0.0);
            CHECK(pose.roll == 0.0);
            CHECK(pose.lift == 0.0);
            CHECK(near(pose.scale.x, 6.0));
            CHECK(near(pose.scale.y, 2.0));
        }
        CHECK(near(pose.scale.z, h));
        const double sp = std::sin(pose.pitch * toRad), cp = std::cos(pose.pitch * toRad);
        const double sy = std::sin(pose.yaw * toRad), cy = std::cos(pose.yaw * toRad);
        const double sr = std::sin(pose.roll * toRad), cr = std::cos(pose.roll * toRad);
        const double mx[3] = {cp * cy, cp * sy, sp};
        const double my[3] = {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp};
        const double mz[3] = {-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp};
        const MassingVec centre = massingEnginePoint(0.0, b.cx, b.cy, b.z0 + 0.5 * h + pose.lift);
        const double c = std::cos(k.rot * toRad), s = std::sin(k.rot * toRad);
        for (int corner = 0; corner < 4; ++corner) {
            const double lx = (corner & 1 ? 0.5 : -0.5) * pose.scale.x, ly = (corner & 2 ? 0.5 : -0.5) * pose.scale.y,
                         lz = 0.5 * pose.scale.z;
            double e[3];
            for (int a = 0; a < 3; ++a) e[a] = lx * mx[a] + ly * my[a] + lz * mz[a];
            // Back to the plan (the engine's y runs south), then to the box's u and w about its centre.
            const double dx = e[0], dy = -e[1];
            const double u = dx * c + dy * s, w = -dx * s + dy * c;
            // Local X runs along u and local Y along -w, the cube's plan keeping the box's size.
            CHECK(near(u, (corner & 1 ? 3.0 : -3.0), 0.1));
            CHECK(near(w, (corner & 2 ? -1.0 : 1.0), 0.1));
            // The top corner lies on the plane through the top's middle rising riseU along u and riseW along w.
            CHECK(near(centre.z + e[2], b.z1 + k.riseU * u + k.riseW * w, 1e-9));
        }
    }
    // The corners read the same plane.
    MassingBox t = flatBox(0, 0, 4, 2, 0, 0.0, 0.5);
    t.riseU = 0.1;
    t.riseW = -0.05;
    std::array<MassingVec, 8> c;
    massingCorners(t, 0.0, c);
    CHECK(near(c[6].z, 0.5 + 0.1 * 2.0 - 0.05 * 1.0)); // (+u, +w) top
    CHECK(near(c[0].z, 0.0 - 0.1 * 2.0 + 0.05 * 1.0)); // (-u, -w) bottom
}

TEST_CASE("massing: meshes wind the way the engine's own cube does") {
    // Unreal's generated cube (UStaticMeshDescription::CreateCube): corners and its +Z and +X faces.
    const MassingVec cube[8] = {{1, -1, 1}, {1, 1, 1}, {-1, 1, 1}, {-1, -1, 1}, {-1, 1, -1}, {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}};
    const int plusZ[3] = {1, 0, 3}, plusX[3] = {0, 1, 7};
    CHECK(cross(sub(cube[plusZ[1]], cube[plusZ[0]]), sub(cube[plusZ[2]], cube[plusZ[0]])).z < 0.0);
    CHECK(cross(sub(cube[plusX[1]], cube[plusX[0]]), sub(cube[plusX[2]], cube[plusX[0]])).x < 0.0);

    MassingMesh m;
    massingMesh(flatBox(100, 200, 20, 10, 0, 5, 15), 1000, 0.0, m);
    checkMeshWinding(m);
    massingMesh(flatBox(100, 200, 20, 10, 137.5, -3, 9), 1000, -0.02, m);
    checkMeshWinding(m);
    MassingBox s = flatBox(300, 700, 30, 6, -20.3, 0, 1);
    s.sloped = true;
    s.slopeFrom = 13.0;
    s.slopeTo = 47.88;
    s.slopeThick = 0.5;
    massingMesh(s, 1000, 0.0, m);
    checkMeshWinding(m);
    s.slopeThick = -1.0;
    s.slopeFrom = 10.0;
    s.slopeTo = 4.0;
    massingMesh(s, 1000, 0.0, m);
    checkMeshWinding(m);
    // The mesh sits where its corners do, moved into the engine frame.
    std::array<MassingVec, 8> c;
    massingCorners(s, 0.0, c);
    for (std::size_t k = 0; k < 8; ++k) {
        const MassingVec e = massingEnginePoint(1000, c[k].x, c[k].y, c[k].z);
        CHECK(near(m.v[k].x, e.x));
        CHECK(near(m.v[k].y, e.y));
        CHECK(near(m.v[k].z, e.z));
    }
}

TEST_CASE("massing: footprints overlap only with area") {
    const MassingBox a = flatBox(0, 0, 10, 10, 0, 0, 1);
    CHECK(massingFootprintsOverlap(a, flatBox(5, 5, 10, 10, 0, 0, 1)));
    CHECK_FALSE(massingFootprintsOverlap(a, flatBox(10, 0, 10, 10, 0, 0, 1))); // sharing an edge
    CHECK_FALSE(massingFootprintsOverlap(a, flatBox(20, 0, 10, 10, 0, 0, 1)));
    // Bounding boxes overlap, the shapes don't: a diamond off the square's corner.
    CHECK_FALSE(massingFootprintsOverlap(a, flatBox(9.5, 9.5, 4, 4, 45, 0, 1)));
    CHECK(massingFootprintsOverlap(a, flatBox(6, 6, 4, 4, 45, 0, 1)));
}

TEST_CASE("massing: how far a point lies off a footprint") {
    const MassingBox a = flatBox(0, 0, 10, 4, 0, 0, 1);
    CHECK(massingFootprintGap(a, 0, 0) == 0.0);
    CHECK(massingFootprintGap(a, 5, 2) == 0.0); // the corner itself
    CHECK(near(massingFootprintGap(a, 6.5, 0), 1.5));
    CHECK(near(massingFootprintGap(a, -8, -6), 5.0)); // 3 and 4 past the corner
    // A quarter turn: u runs north, so the box is 4 m across and 10 m along.
    const MassingBox b = flatBox(0, 0, 10, 4, 90, 0, 1);
    CHECK(near(massingFootprintGap(b, 0, 6.5), 1.5));
    CHECK(near(massingFootprintGap(b, 3.5, 0), 1.5));
    CHECK(near(massingFootprintGap(b, -6.5, 0), 4.5));
    CHECK(massingFootprintGap(b, 1.9, 4.9) == 0.0);
}

namespace {

// Where a point of the mesh, in its own axes, lands in the engine frame.
MassingVec placedPoint(const MassingKitPlace& p, const MassingVec& m) {
    const double a = p.yaw * 3.14159265358979323846 / 180.0;
    const double x = m.x * p.scale.x, y = m.y * p.scale.y;
    return {p.at.x + x * std::cos(a) - y * std::sin(a), p.at.y + x * std::sin(a) + y * std::cos(a), p.at.z + m.z * p.scale.z};
}

} // namespace

TEST_CASE("massing: a mesh stands in a box's stead at its own size") {
    // Plan (100, 200) in a 1000 m square is engine (-400, 300).
    const MassingBox box = flatBox(100, 200, 10, 20, 0, 10, 30);
    MassingKitPlace p;
    REQUIRE(massingKitPlacement(box, 1000.0, {-1, -2, 0}, {1, 2, 5}, false, 0.0, 0.0, p));
    CHECK(near(p.at.x, -400.0));
    CHECK(near(p.at.y, 300.0));
    CHECK(near(p.at.z, 10.0));
    CHECK(p.scale.x == 1.0);
    CHECK(p.scale.y == 1.0);
    CHECK(p.scale.z == 1.0);
    CHECK(p.yaw == 0.0);

    // A pivot at the mesh's corner, under its base: the bounds still land on the box.
    REQUIRE(massingKitPlacement(box, 1000.0, {0, 0, -1}, {4, 2, 3}, false, 0.0, 0.0, p));
    CHECK(near(p.at.x, -402.0));
    CHECK(near(p.at.y, 299.0));
    CHECK(near(p.at.z, 11.0));

    // dz raises it off the box's bottom.
    REQUIRE(massingKitPlacement(box, 1000.0, {-1, -2, 0}, {1, 2, 5}, false, 0.0, 2.5, p));
    CHECK(near(p.at.z, 12.5));

    // A flat mesh has no size to fit, and at its own size that is fine.
    CHECK(massingKitPlacement(box, 1000.0, {-1, -2, 0}, {1, 2, 0}, false, 0.0, 0.0, p));
}

TEST_CASE("massing: a mesh takes the box's rotation, and its turn on top") {
    const MassingBox box = flatBox(100, 200, 10, 20, 90, 0, 5);
    const MassingVec lo{0, 0, 0}, hi{4, 2, 3};
    const MassingVec mid{2, 1, 1.5};
    for (const double turn : {0.0, 90.0, -90.0, 180.0, 30.0}) {
        MassingKitPlace p;
        REQUIRE(massingKitPlacement(box, 1000.0, lo, hi, false, turn, 0.0, p));
        CHECK(near(p.yaw, -90.0 + turn));
        const MassingVec at = placedPoint(p, mid);
        CHECK(near(at.x, -400.0, 1e-9));
        CHECK(near(at.y, 300.0, 1e-9));
    }
    // By the numbers at no turn: yaw -90 turns the bounds' centre (2, 1) to (1, -2).
    MassingKitPlace p;
    REQUIRE(massingKitPlacement(box, 1000.0, lo, hi, false, 0.0, 0.0, p));
    CHECK(near(p.at.x, -401.0, 1e-9));
    CHECK(near(p.at.y, 302.0, 1e-9));

    // The mesh's +X runs along the box's +u: plan north at rot 90, which is engine -Y.
    const MassingVec end = placedPoint(p, {4, 1, 0});
    CHECK(near(end.x, -400.0, 1e-9));
    CHECK(near(end.y, 298.0, 1e-9));
}

TEST_CASE("massing: a mesh fitted to a box's footprint and height") {
    const MassingBox box = flatBox(0, 0, 10, 20, 0, 5, 15);
    MassingKitPlace p;
    REQUIRE(massingKitPlacement(box, 100.0, {-1, -2, 0}, {1, 2, 5}, true, 0.0, 0.0, p));
    CHECK(near(p.scale.x, 5.0));
    CHECK(near(p.scale.y, 5.0));
    CHECK(near(p.scale.z, 2.0));
    CHECK(near(placedPoint(p, {1, 2, 5}).z, 15.0));

    // An odd quarter turn lays the mesh's X along the box's w, either way round.
    for (const double turn : {90.0, -90.0, 270.0}) {
        REQUIRE(massingKitPlacement(box, 100.0, {0, 0, 0}, {4, 2, 5}, true, turn, 0.0, p));
        CHECK(near(p.scale.x, 5.0));
        CHECK(near(p.scale.y, 5.0));
    }
    REQUIRE(massingKitPlacement(box, 100.0, {0, 0, 0}, {4, 2, 5}, true, 180.0, 0.0, p));
    CHECK(near(p.scale.x, 2.5));
    CHECK(near(p.scale.y, 10.0));

    // Scale moves an off-centre pivot too: the bounds' centre still lands on the box.
    REQUIRE(massingKitPlacement(box, 100.0, {0, 0, -1}, {4, 2, 3}, true, 0.0, 0.0, p));
    const MassingVec at = placedPoint(p, {2, 1, 1});
    CHECK(near(at.x, -50.0, 1e-9));
    CHECK(near(at.y, 50.0, 1e-9));
    CHECK(near(placedPoint(p, {2, 1, -1}).z, 5.0, 1e-9));
}

TEST_CASE("massing: a sloped box's lowest and highest corners bound a mesh") {
    MassingBox box = flatBox(0, 0, 10, 4, 0, 2, 3);
    box.sloped = true;
    box.slopeFrom = 8.0;
    box.slopeTo = 4.0;
    box.slopeThick = 1.0;
    // The top runs 8 to 4 and the underside 1 m under it: 3 at the bottom, 8 at the top.
    MassingKitPlace p;
    REQUIRE(massingKitPlacement(box, 100.0, {-1, -1, 0}, {1, 1, 1}, true, 0.0, 0.0, p));
    CHECK(near(p.at.z, 3.0));
    CHECK(near(p.scale.z, 5.0));
}

TEST_CASE("massing: a mesh that can't be placed") {
    const MassingBox box = flatBox(0, 0, 10, 20, 0, 0, 10);
    MassingKitPlace p;
    p.yaw = 77.0;
    CHECK_FALSE(massingKitPlacement(box, 100.0, {1, 0, 0}, {0, 1, 1}, false, 0.0, 0.0, p)); // inverted
    CHECK_FALSE(massingKitPlacement(box, 100.0, {0, 0, 0}, {0, 1, 1}, true, 0.0, 0.0, p));  // no X to fit
    CHECK_FALSE(massingKitPlacement(box, 100.0, {0, 0, 0}, {1, 1, 0}, true, 0.0, 0.0, p));  // no Z to fit
    CHECK(p.yaw == 77.0); // left alone
}

TEST_CASE("massing: shared tops step down, smallest first") {
    std::vector<MassingBox> boxes = {
        flatBox(0, 0, 30, 30, 0, 0, 10),   // 0: big
        flatBox(0, 0, 10, 10, 0, 0, 10),   // 1: small, same top
        flatBox(5, 0, 20, 20, 0, 0, 10.005), // 2: medium, within 1 cm
        flatBox(0, 0, 5, 5, 0, 0, 12),     // 3: a different top
        flatBox(100, 0, 5, 5, 0, 0, 10),   // 4: same top, apart
        flatBox(0, 0, 8, 8, 0, 0, 10),     // 5: excluded
    };
    MassingBox sloped = flatBox(0, 0, 9, 9, 0, 0, 10);
    sloped.sloped = true;
    sloped.slopeFrom = sloped.slopeTo = 10.0;
    boxes.push_back(sloped); // 6: sloped, never nudged
    const std::vector<bool> include = {true, true, true, true, true, false, true};
    std::vector<double> nudge;
    massingTopNudges(boxes, include, nudge);
    REQUIRE(nudge.size() == boxes.size());
    CHECK(nudge[1] == 0.0);
    CHECK(near(nudge[2], -kMassingNudgeStep));
    CHECK(near(nudge[0], -2 * kMassingNudgeStep));
    CHECK(nudge[3] == 0.0);
    CHECK(nudge[4] == 0.0);
    CHECK(nudge[5] == 0.0);
    CHECK(nudge[6] == 0.0);
}

namespace {

// A height field as Core stores it (massingHeightFromValue), `x` samples by `y`, 1 m apart from the plan origin.
std::vector<std::uint16_t> groundGrid(std::size_t x, std::size_t y, double (*height)(std::size_t ix, std::size_t iy)) {
    std::vector<std::uint16_t> g(x * y);
    for (std::size_t iy = 0; iy < y; ++iy)
        for (std::size_t ix = 0; ix < x; ++ix)
            g[iy * x + ix] = static_cast<std::uint16_t>(std::lround(32768.0 + height(ix, iy) * 128.0));
    return g;
}

std::size_t raisesOver(const std::vector<std::uint16_t>& g, std::size_t x, std::size_t y,
                       const std::vector<MassingBox>& boxes, const std::vector<bool>& include,
                       const std::vector<double>& nudges, std::vector<double>& out) {
    return massingGroundRaises(g.data(), x, y, 1.0, 0.0, 0.0, boxes, include, nudges, out);
}

} // namespace

TEST_CASE("massing: a top the ground was levelled to goes up off it") {
    // Flat ground at 4 m over 40 x 40 m.
    const auto g = groundGrid(40, 40, [](std::size_t, std::size_t) { return 4.0; });
    std::vector<MassingBox> boxes = {
        flatBox(10, 20, 6, 30, 0, -3, 4),   // 0: a quay, its top on the ground
        flatBox(30, 10, 4, 4, 0, 4, 5),     // 1: a box a metre over it
        flatBox(30, 30, 4, 4, 0, -3, 4),    // 2: on the ground, but left out
    };
    MassingBox sloped = flatBox(30, 20, 4, 4, 0, -3, 4);
    sloped.sloped = true;
    sloped.slopeFrom = sloped.slopeTo = 4.0;
    boxes.push_back(sloped); // 3: sloped, never raised
    const std::vector<bool> include = {true, true, false, true};
    std::vector<double> nudge, raise;
    massingTopNudges(boxes, include, nudge);
    CHECK(raisesOver(g, 40, 40, boxes, include, nudge, raise) == 0);
    REQUIRE(raise.size() == boxes.size());
    CHECK(near(raise[0], kMassingNudgeStep));
    CHECK(raise[1] == 0.0);
    CHECK(raise[2] == 0.0);
    CHECK(raise[3] == 0.0);

    // No ground: nothing goes up.
    CHECK(massingGroundRaises(nullptr, 40, 40, 1.0, 0, 0, boxes, include, nudge, raise) == 0);
    CHECK(raise[0] == 0.0);
    CHECK(massingGroundRaises(g.data(), 40, 40, 0.0, 0, 0, boxes, include, nudge, raise) == 0);
    CHECK(raise[0] == 0.0);
}

TEST_CASE("massing: boxes that share a top go up together, keeping their order") {
    const auto g = groundGrid(40, 40, [](std::size_t, std::size_t) { return 4.0; });
    const std::vector<MassingBox> boxes = {
        flatBox(10, 20, 6, 30, 0, -3, 4), // 0: the quay
        flatBox(10, 20, 2, 2, 0, 3, 4),   // 1: a landing on it, sharing its top
    };
    const std::vector<bool> include = {true, true};
    std::vector<double> nudge, raise;
    massingTopNudges(boxes, include, nudge);
    REQUIRE(near(nudge[0], -kMassingNudgeStep)); // the quay sits under the landing
    CHECK(raisesOver(g, 40, 40, boxes, include, nudge, raise) == 0);
    // One step would bring the quay down onto the ground; two clear both.
    CHECK(near(raise[0], 2 * kMassingNudgeStep));
    CHECK(near(raise[1], 2 * kMassingNudgeStep));
    CHECK(near((boxes[1].z1 + nudge[1] + raise[1]) - (boxes[0].z1 + nudge[0] + raise[0]), kMassingNudgeStep));
    CHECK(near(boxes[0].z1 + nudge[0] + raise[0], 4.0 + kMassingNudgeStep));
}

TEST_CASE("massing: a raised top keeps clear of the boxes over it") {
    const auto g = groundGrid(40, 40, [](std::size_t, std::size_t) { return 4.0; });
    const std::vector<MassingBox> boxes = {
        flatBox(10, 20, 6, 30, 0, -3, 4),                    // 0: the quay
        flatBox(10, 20, 2, 2, 0, 3, 4 + kMassingNudgeStep),  // 1: a plate one step over it, not sharing its top
    };
    const std::vector<bool> include = {true, true};
    std::vector<double> nudge, raise;
    massingTopNudges(boxes, include, nudge);
    REQUIRE(nudge[0] == 0.0);
    CHECK(raisesOver(g, 40, 40, boxes, include, nudge, raise) == 0);
    CHECK(near(raise[0], 2 * kMassingNudgeStep)); // one step would meet the plate's top
    CHECK(raise[1] == 0.0);
}

TEST_CASE("massing: ground meeting a side along a line, a turned box, and a top no raise clears") {
    // Ground at -3 south of y = 9 rising to 4 m at y = 10 and flat north of it.
    const auto g = groundGrid(40, 20, [](std::size_t, std::size_t iy) { return iy >= 10 ? 4.0 : -3.0; });
    std::vector<MassingBox> boxes = {
        flatBox(5, 5, 10, 10, 0, -3, 4),  // 0: its north side on the line where the ground comes up to its top
        flatBox(15, 8, 10, 2, 0, -3, 4),  // 1: y 7 to 9, wholly over the low ground
        flatBox(30, 8, 10, 2, 90, -3, 4), // 2: the same turned a quarter: y 3 to 13, over the flat ground north
    };
    const std::vector<bool> include = {true, true, true};
    std::vector<double> nudge, raise;
    massingTopNudges(boxes, include, nudge);
    REQUIRE(nudge[2] == 0.0);
    CHECK(raisesOver(g, 40, 20, boxes, include, nudge, raise) == 0);
    CHECK(raise[0] == 0.0);
    CHECK(raise[1] == 0.0);
    CHECK(near(raise[2], kMassingNudgeStep));

    // Ground rising one height step (1/128 m) a metre through the top and well past every raise: some sample point
    // always lies within kMassingSharedTop of it, so it stays and is counted.
    const auto ramp = groundGrid(40, 3, [](std::size_t ix, std::size_t) { return 4.0 + (static_cast<double>(ix) - 5.0) / 128.0; });
    const std::vector<MassingBox> one = {flatBox(20, 1, 30, 1, 0, -3, 4)};
    const std::vector<bool> all = {true};
    massingTopNudges(one, all, nudge);
    CHECK(raisesOver(ramp, 40, 3, one, all, nudge, raise) == 1);
    CHECK(raise[0] == 0.0);
}

TEST_CASE("massing: the groups left on the ground are listed by their boxes") {
    // Ground rising a height step a metre (as above): no raise clears a top lying across it.
    const auto ramp = groundGrid(40, 12, [](std::size_t ix, std::size_t) { return 4.0 + (static_cast<double>(ix) - 5.0) / 128.0; });
    const std::vector<MassingBox> boxes = {
        flatBox(20, 2, 30, 1, 0, -3, 4),  // 0: stuck
        flatBox(20, 6, 30, 1, 0, 3, 9),   // 1: well over the ground
        flatBox(20, 9, 38, 1, 0, -3, 4),  // 2: stuck (nudged under 3, which shares its top), the ground below it at its west end
        flatBox(20, 9, 2, 1, 0, 3, 4),    // 3
    };
    const std::vector<bool> include = {true, true, true, true};
    std::vector<double> nudge, raise;
    massingTopNudges(boxes, include, nudge);
    std::vector<std::vector<std::size_t>> stuck = {{99}};
    CHECK(massingGroundRaises(ramp.data(), 40, 12, 1.0, 0.0, 0.0, boxes, include, nudge, raise, &stuck) == 2);
    REQUIRE(stuck.size() == 2);
    CHECK(stuck[0] == std::vector<std::size_t>{0});
    REQUIRE(stuck[1].size() == 2);
    CHECK(stuck[1][0] == 2);
    CHECK(stuck[1][1] == 3);

    // A group that goes up isn't listed; the list is cleared each call, with no ground too.
    const auto flat = groundGrid(40, 12, [](std::size_t, std::size_t) { return 4.0; });
    CHECK(massingGroundRaises(flat.data(), 40, 12, 1.0, 0.0, 0.0, boxes, include, nudge, raise, &stuck) == 0);
    CHECK(stuck.empty());
    stuck = {{7}};
    CHECK(massingGroundRaises(nullptr, 40, 12, 1.0, 0.0, 0.0, boxes, include, nudge, raise, &stuck) == 0);
    CHECK(stuck.empty());
}

TEST_CASE("massing: the 1 m grid as a Landscape") {
    CHECK(massingLandscapeSide(1501, 1501, 126) == 1513);
    CHECK(massingLandscapeSide(127, 100, 126) == 127);
    CHECK(massingLandscapeSide(128, 2, 126) == 253);
    CHECK(massingLandscapeSide(1, 1, 126) == 127);
    CHECK(massingLandscapeSide(10, 10, 0) == 0);

    // 3 columns, 2 rows, south row first.
    const std::uint16_t grid[6] = {1, 2, 3, 4, 5, 6};
    std::uint16_t out[16];
    REQUIRE(massingLandscapeHeights(grid, 3, 2, 4, out));
    const std::uint16_t expect[16] = {
        4, 5, 6, 6, // the padding north repeats the north row
        4, 5, 6, 6, //
        4, 5, 6, 6, // the north row
        1, 2, 3, 3, // the south row, last
    };
    for (std::size_t i = 0; i < 16; ++i) CHECK(out[i] == expect[i]);
    CHECK_FALSE(massingLandscapeHeights(grid, 3, 2, 2, out));
    CHECK_FALSE(massingLandscapeHeights(nullptr, 3, 2, 4, out));

    // The 1501-sample grid from (-250, -250), padded to 1513, for a 1000 m square.
    const MassingVec corner = massingLandscapeCorner(1000, -250, -250, 1.0, 1513);
    CHECK(corner.x == -750.0);
    CHECK(corner.y == -762.0);

    CHECK(massingHeightFromValue(32768) == 0.0);
    CHECK(massingHeightFromValue(32768 + 4 * 128) == 4.0);
    CHECK(massingHeightFromValue(32768 - 33 * 128) == -33.0);
}

TEST_CASE("massing: the ground between samples, and the floor a player lands on") {
    // 3 columns, 2 rows from (10, 20), 2 m apart, south row first: heights 0, 2, 4 m south and 1, 3, 5 m north.
    const auto v = [](double m) { return static_cast<std::uint16_t>(32768 + m * 128); };
    const std::uint16_t grid[6] = {v(0), v(2), v(4), v(1), v(3), v(5)};
    CHECK(near(massingGroundAt(grid, 3, 2, 2.0, 10, 20, 10, 20), 0.0));
    CHECK(near(massingGroundAt(grid, 3, 2, 2.0, 10, 20, 14, 22), 5.0));
    CHECK(near(massingGroundAt(grid, 3, 2, 2.0, 10, 20, 11, 21), 1.5)); // the middle of the first cell
    CHECK(near(massingGroundAt(grid, 3, 2, 2.0, 10, 20, 13, 20), 3.0));
    CHECK(near(massingGroundAt(grid, 3, 2, 2.0, 10, 20, -50, -50), 0.0)); // clamped to the edge
    CHECK(near(massingGroundAt(grid, 3, 2, 2.0, 10, 20, 99, 21), 4.5));
    CHECK(massingGroundAt(nullptr, 3, 2, 2.0, 10, 20, 11, 21) == 0.0);
    CHECK(massingGroundAt(grid, 3, 2, 0.0, 10, 20, 11, 21) == 0.0);
    CHECK(massingGroundAt(grid, 3, 2, 2.0, 10, 20, std::nan(""), 21) == 0.0);

    // A deck at 5 m, a roof at 12 m over part of it, a ramp from 0 to 4 m turned 90 degrees (its u runs
    // north), and a box left out.
    std::vector<MassingBox> boxes = {flatBox(0, 0, 10, 10, 0, 0, 5), flatBox(2, 0, 4, 4, 0, 5, 12),
                                     flatBox(30, 0, 8, 2, 90, 0, 0), flatBox(-20, 0, 4, 4, 0, 0, 50)};
    boxes[2].sloped = true;
    boxes[2].slopeFrom = 0.0;
    boxes[2].slopeTo = 4.0;
    const std::vector<bool> include = {true, true, true, false};
    CHECK(near(massingFloorAt(boxes, include, -3, 0, 1.0, 100), 5.0));
    CHECK(near(massingFloorAt(boxes, include, 2, 0, 1.0, 100), 12.0));
    CHECK(near(massingFloorAt(boxes, include, 2, 0, 1.0, 6.0), 5.0)); // the roof is over the ceiling
    CHECK(near(massingFloorAt(boxes, include, 2, 0, 7.0, 6.0), 7.0)); // the ground is never lowered
    CHECK(near(massingFloorAt(boxes, include, 30, 0, -1.0, 100), 2.0));
    CHECK(near(massingFloorAt(boxes, include, 30, 3, -1.0, 100), 3.5));
    CHECK(near(massingFloorAt(boxes, include, 30, -4, -1.0, 100), 0.0));
    CHECK(near(massingFloorAt(boxes, include, 31.5, 0, -1.0, 100), -1.0)); // off the ramp's 2 m width
    CHECK(near(massingFloorAt(boxes, include, -20, 0, 1.0, 100), 1.0));    // left out
    CHECK(near(massingFloorAt(boxes, {true}, 2, 0, 1.0, 100), 5.0));       // include shorter than the table
    int on = 99;
    CHECK(near(massingFloorAt(boxes, include, 2, 0, 1.0, 6.0, &on), 5.0));
    CHECK(on == 0);
    CHECK(near(massingFloorAt(boxes, include, 50, 50, 1.0, 100, &on), 1.0));
    CHECK(on == -1);

    // Standing on the deck under the roof (which starts at 5 m): inside the roof's box. On the roof, or
    // on the ground beside the deck, nothing is in the way; on the ground under the deck, the deck is.
    CHECK(massingBlockingAt(boxes, include, 2, 0, 5.0, 1.8) == 1);
    CHECK(massingBlockingAt(boxes, include, 2, 0, 12.0, 1.8) == -1);
    CHECK(massingBlockingAt(boxes, include, -3, 0, 5.0, 1.8) == -1);
    CHECK(massingBlockingAt(boxes, include, 8, 0, 0.0, 1.8) == -1);
    CHECK(massingBlockingAt(boxes, include, -3, 0, 0.0, 1.8) == 0);
    // On the ramp at 2 m its top is the floor; a metre lower the ramp is in the way.
    CHECK(massingBlockingAt(boxes, include, 30, 0, 2.0, 1.8) == -1);
    CHECK(massingBlockingAt(boxes, include, 30, 0, 1.0, 1.8) == 2);
    CHECK(massingBlockingAt(boxes, include, -20, 0, 1.0, 1.8) == -1); // left out
}

TEST_CASE("massing: a spawn's footing") {
    // 21 columns by 5 rows from (0, 0), 1 m apart: the ground is 3 m high up to x = 4 and drops in one cell to 0 m
    // from x = 5 on.
    const auto v = [](double m) { return static_cast<std::uint16_t>(32768 + m * 128); };
    std::vector<std::uint16_t> grid(21 * 5);
    for (std::size_t r = 0; r < 5; ++r)
        for (std::size_t c = 0; c < 21; ++c) grid[r * 21 + c] = v(c <= 4 ? 3.0 : 0.0);
    const auto footing = [&](const std::vector<MassingBox>& boxes, const std::vector<bool>& include, double x,
                             double y, double floor) {
        return massingSpawnFooting(grid.data(), 21, 5, 1.0, 0.0, 0.0, boxes, include, x, y, floor, floor + 6.0, 1.8);
    };
    const std::vector<MassingBox> none;
    const std::vector<bool> noneIncluded;

    // On the drop's top sample: half a metre east is half way down it.
    MassingFooting f = footing(none, noneIncluded, 4.0, 2.0, 3.0);
    CHECK(near(f.step, 1.5));
    CHECK(near(f.x, 4.5));
    CHECK(near(f.y, 2.0));
    CHECK(f.skipped == 0);
    CHECK_FALSE(massingFootingHolds(f));
    // Two metres past the drop the ground is flat.
    f = footing(none, noneIncluded, 7.0, 2.0, 0.0);
    CHECK(near(f.step, 0.0));
    CHECK(near(f.x, 7.0));
    CHECK(near(f.y, 2.0));
    CHECK(massingFootingHolds(f));
    // A floor that isn't the ground's steps at the spawn itself.
    f = footing(none, noneIncluded, 7.0, 2.0, 1.0);
    CHECK(near(f.step, 1.0));
    CHECK(near(f.x, 7.0));
    CHECK_FALSE(massingFootingHolds(f));
    // Just inside the tolerance, and just over it.
    CHECK(massingFootingHolds(footing(none, noneIncluded, 7.0, 2.0, kMassingFootingTolerance)));
    CHECK_FALSE(massingFootingHolds(footing(none, noneIncluded, 7.0, 2.0, kMassingFootingTolerance + 0.01)));

    // A 2 m square box on the flat with its top at 5 m: at its centre the footing holds; 0.3 m from its east
    // edge, half a metre east is off the box and 5 m down.
    std::vector<MassingBox> boxes = {flatBox(15, 2, 2, 2, 0, 0, 5)};
    std::vector<bool> include = {true};
    f = footing(boxes, include, 15.0, 2.0, 5.0);
    CHECK(near(f.step, 0.0));
    CHECK(f.skipped == 0);
    CHECK(massingFootingHolds(f));
    f = footing(boxes, include, 15.7, 2.0, 5.0);
    CHECK(near(f.step, 5.0));
    CHECK(near(f.x, 16.2));
    CHECK(near(f.y, 2.0));
    CHECK_FALSE(massingFootingHolds(f));
    // Standing inside the box on the ground under it, every point is in the way: none is measured.
    f = footing(boxes, include, 15.0, 2.0, 0.0);
    CHECK(f.skipped == kMassingFootingPoints);
    CHECK(near(f.step, 0.0));

    // A box with its top at 4 m (under the ceiling) whose west face stands 0.2 m east of a ground spawn: the
    // four points on it are a wall in the way, skipped, not a 4 m step. Left out, it isn't there at all.
    boxes = {flatBox(12.2, 2, 2, 2, 0, 0, 4)};
    f = footing(boxes, include, 11.0, 2.0, 0.0);
    CHECK(f.skipped == 4);
    CHECK(near(f.step, 0.0));
    CHECK(massingFootingHolds(f));
    f = footing(boxes, {false}, 11.0, 2.0, 0.0);
    CHECK(f.skipped == 0);
    CHECK(near(f.step, 0.0));

    // No radius (zero, negative or not a number) reads the spawn alone: on the drop's top sample, nothing steps.
    for (const double radius : {0.0, -1.0, std::nan("")}) {
        f = massingSpawnFooting(grid.data(), 21, 5, 1.0, 0.0, 0.0, none, noneIncluded, 4.0, 2.0, 3.0, 9.0, 1.8, radius);
        CHECK(near(f.step, 0.0));
    }
    // A wider radius reaches further down the drop.
    f = massingSpawnFooting(grid.data(), 21, 5, 1.0, 0.0, 0.0, none, noneIncluded, 4.0, 2.0, 3.0, 9.0, 1.8, 1.0);
    CHECK(near(f.step, 3.0));
    CHECK(near(f.x, 5.0));

    // An empty grid reads a flat ground at 0.
    f = massingSpawnFooting(nullptr, 0, 0, 1.0, 0.0, 0.0, none, noneIncluded, 3.0, 3.0, 0.0, 6.0, 1.8);
    CHECK(near(f.step, 0.0));
    CHECK(massingFootingHolds(f));
    f = massingSpawnFooting(nullptr, 0, 0, 1.0, 0.0, 0.0, none, noneIncluded, 3.0, 3.0, 2.0, 8.0, 1.8);
    CHECK(near(f.step, 2.0));
}

// ---- The photographed look: a box's surface class, the street table and the road mask ----

namespace {

MassingBox lookBox(const std::string& id, const std::string& row, MassingSource src, const std::string& kind, bool cover) {
    MassingBox b = flatBox(0, 0, 4, 4, 0, 0, 3);
    b.id = id;
    b.row = row;
    b.source = src;
    b.kind = kind;
    b.cover = cover;
    return b;
}

} // namespace

TEST_CASE("massing: the row column is optional and kept when there") {
    std::vector<MassingBox> boxes;
    std::string error;
    const std::string with = "id,row,src,kind,cx,cy,sx,sy,rot,z0,z1,cover,slope\nA-1,ROW-7,BLD,box,0,0,2,2,0,0,3,True,\n";
    REQUIRE(importMassingBoxes(with, boxes, &error));
    REQUIRE(boxes.size() == 1);
    CHECK(boxes[0].row == "ROW-7");
    const std::string without = "id,src,kind,cx,cy,sx,sy,rot,z0,z1,cover,slope\nA-1,BLD,box,0,0,2,2,0,0,3,True,\n";
    REQUIRE(importMassingBoxes(without, boxes, &error));
    REQUIRE(boxes.size() == 1);
    CHECK(boxes[0].row.empty());
    CHECK(boxes[0].id == "A-1");
}

TEST_CASE("massing look: each kind of built box wears its class") {
    const auto cls = [](const MassingBox& b) { return massingLookSurface(b); };
    // Kerbs and the other added walls.
    CHECK(cls(lookBox("V1-KB-0001", "V1-KERB", MassingSource::Invented, "wall", false)) == MassingLookSurface::PoleConcrete);
    CHECK(cls(lookBox("V1-KB-P0001", "V1-KERB", MassingSource::Invented, "wall", false)) == MassingLookSurface::PoleConcrete);
    CHECK(cls(lookBox("CL-001-KL1", "CL-001", MassingSource::Invented, "kerb", false)) == MassingLookSurface::PoleConcrete);
    CHECK(cls(lookBox("V1-SCH-0001", "V1-SCH", MassingSource::Invented, "wall", true)) == MassingLookSurface::PoleConcrete);
    // Flights, toe stairs, ramps and landings.
    CHECK(cls(lookBox("V1-FL-ST-1", "V1-FL", MassingSource::Invented, "ramp", false)) == MassingLookSurface::PavingSlab);
    CHECK(cls(lookBox("V1-FL-ST-2", "V1-FL", MassingSource::Invented, "landing", false)) == MassingLookSurface::PavingSlab);
    CHECK(cls(lookBox("BLD-008_1", "BLD-008", MassingSource::Plan, "ramp", true)) == MassingLookSurface::PavingSlab);
    // Terraces (cast courts), cliff cover plates, the seawall, breakwater and quay.
    CHECK(cls(lookBox("V1-NBD-1", "V1-NBD", MassingSource::Invented, "terrace", true)) == MassingLookSurface::BoardConcrete);
    CHECK(cls(lookBox("BLD-020_1", "BLD-020", MassingSource::Plan, "terrace", true)) == MassingLookSurface::BoardConcrete);
    CHECK(cls(lookBox("V1-CLF-0001", "V1-CLIFF", MassingSource::Invented, "cliff", true)) == MassingLookSurface::BoardConcrete);
    CHECK(cls(lookBox("V1-ISH-1", "V1-ISH", MassingSource::Invented, "seawall", true)) == MassingLookSurface::BoardConcrete);
    CHECK(cls(lookBox("V1-BRK-1", "V1-BRK", MassingSource::Invented, "breakwater", true)) == MassingLookSurface::BoardConcrete);
    CHECK(cls(lookBox("BLD-050_1", "BLD-050", MassingSource::Plan, "quay", true)) == MassingLookSurface::BoardConcrete);
    // A deck's piles (FloatSpec::deckPosts): the fix pass's boxes, Invented with no cover.
    CHECK(cls(lookBox("PL-D-1", "PLINTH", MassingSource::Invented, "pile", false)) == MassingLookSurface::BoardConcrete);
    // Decks, piers and bridges.
    for (const char* kind : {"deck", "pier", "bridge"})
        CHECK(cls(lookBox("BLD-060_1", "BLD-060", MassingSource::Plan, kind, true)) == MassingLookSurface::OakPlank);
    CHECK(cls(lookBox("V1-MOLE-1", "V1-MOLE", MassingSource::Invented, "pier", true)) == MassingLookSurface::OakPlank);
    // Cranes, boats (steel hulls), masts, posts, barriers and gates.
    for (const char* kind : {"crane", "boat", "mast", "post", "barrier", "gate"})
        CHECK(cls(lookBox("BLD-070_1", "BLD-070", MassingSource::Plan, kind, true)) == MassingLookSurface::GalvSteel);
    // A box the build doesn't make: a zone, an open option, a proxy, a hidden kind.
    CHECK(cls(lookBox("Z1_1", "Z1", MassingSource::Zone, "zone", true)) == MassingLookSurface::BoardConcrete);
    CHECK(cls(lookBox("OPEN-B1_1", "OPEN-B1", MassingSource::Open, "cliff", false)) == MassingLookSurface::BoardConcrete);
    CHECK(cls(lookBox("PORT-INV_1", "PORT-INV", MassingSource::Proxy, "crane", false)) == MassingLookSurface::BoardConcrete);
    CHECK(cls(lookBox("BLD-003_1", "BLD-003", MassingSource::Plan, "interior", true)) == MassingLookSurface::BoardConcrete);
}

TEST_CASE("massing look: a building's finish follows its row; a terrace house's its own id") {
    int seen[6] = {};
    for (int i = 1; i <= 300; ++i) {
        const std::string row = "BLD-" + std::to_string(100 + i);
        // Every part of the row but a kit house (a wall, a plate, a box) wears the same finish.
        const MassingLookSurface first = massingLookSurface(lookBox(row + "_1", row, MassingSource::Plan, "box", true));
        REQUIRE(massingLookIsBuilding(first));
        CHECK(massingLookSurface(lookBox(row + "_2", row, MassingSource::Plan, "wall", false)) == first);
        CHECK(massingLookSurface(lookBox(row + "_3", row, MassingSource::Plan, "plate", true)) == first);
        ++seen[static_cast<int>(first) - static_cast<int>(MassingLookSurface::BuildingA)];
    }
    // Render, tile and board concrete lead; brick next; breeze block and cladding are rare but present.
    const int brick = seen[0], breeze = seen[1], clad = seen[2], render = seen[3], tile = seen[4], board = seen[5];
    CHECK(render > brick);
    CHECK(tile > brick);
    CHECK(board > breeze);
    CHECK(breeze > 0);
    CHECK(clad > 0);
    CHECK(breeze < 40);
    CHECK(clad < 40);
    // A terrace row of kit houses varies house by house: no finish takes more than half of 300 houses.
    int houses[6] = {};
    for (int i = 1; i <= 300; ++i) {
        const MassingLookSurface h =
            massingLookSurface(lookBox("BLD-032_" + std::to_string(i), "BLD-032", MassingSource::Plan, "kit", false));
        REQUIRE(massingLookIsBuilding(h));
        ++houses[static_cast<int>(h) - static_cast<int>(MassingLookSurface::BuildingA)];
    }
    for (const int n : houses) CHECK(n < 150);
    CHECK(houses[3] > 30); // render
    CHECK(houses[4] > 30); // tile
    // A table with no row column goes by the id up to its last '_': the parts still agree.
    const MassingBox a = lookBox("BLD-205_1", "", MassingSource::Plan, "box", true);
    const MassingBox b = lookBox("BLD-205_2", "", MassingSource::Plan, "wall", false);
    CHECK(massingLookSurface(a) == massingLookSurface(b));
    CHECK(massingLookSurface(a) == massingLookSurface(lookBox("X", "BLD-205", MassingSource::Plan, "box", true)));
    CHECK_FALSE(massingLookIsBuilding(MassingLookSurface::PoleConcrete));
    CHECK_FALSE(massingLookIsBuilding(MassingLookSurface::GalvSteel));
}

TEST_CASE("massing look: the surface ids") {
    CHECK(massingLookSurfaceId(MassingLookSurface::PoleConcrete) == "pole_concrete");
    CHECK(massingLookSurfaceId(MassingLookSurface::PavingSlab) == "paving_slab");
    CHECK(massingLookSurfaceId(MassingLookSurface::BoardConcrete) == "board_concrete");
    CHECK(massingLookSurfaceId(MassingLookSurface::OakPlank) == "oak_plank");
    CHECK(massingLookSurfaceId(MassingLookSurface::GalvSteel) == "galv_steel");
    CHECK(massingLookSurfaceId(MassingLookSurface::BuildingA) == "soot_brick");
    CHECK(massingLookSurfaceId(MassingLookSurface::BuildingB) == "breeze_block");
    CHECK(massingLookSurfaceId(MassingLookSurface::BuildingC) == "alu_cladding");
    CHECK(massingLookSurfaceId(MassingLookSurface::BuildingRender) == "pole_concrete");
    CHECK(massingLookSurfaceId(MassingLookSurface::BuildingTile) == "ceramic_tile");
    CHECK(massingLookSurfaceId(MassingLookSurface::BuildingBoard) == "board_concrete");
    CHECK(massingLookSurfaceId(MassingLookSurface::Lawn) == "lawn");
    CHECK(massingLookSurfaceId(MassingLookSurface::InteriorPlaster) == "interior_plaster");
    CHECK(massingLookSurfaceId(MassingLookSurface::InteriorTimber) == "interior_timber");
    CHECK(massingLookSurfaceId(MassingLookSurface::Glass) == "glass");
    CHECK(kMassingLookSurfaceCount == 15);
    CHECK(static_cast<std::size_t>(MassingLookSurface::Glass) + 1 == kMassingLookSurfaceCount);
}

TEST_CASE("massing look: a lining picks interior plaster or timber; a window is built and wears glass") {
    const std::string header = "id,src,kind,cx,cy,sx,sy,rot,z0,z1,cover,slope,lining\n";
    const std::string rows = "RM-W,INV,wall,0,0,4,0.2,0,0,3,False,,plaster\n"
                             "RM-F,INV,wall,0,0,4,4,0,-0.2,0,False,,timber\n"
                             "RM-N,INV,wall,0,0,4,0.2,0,0,3,False,,\n"
                             "RM-P,BLD,window,0,0,1,0.1,0,1,2,False,,\n";
    std::vector<MassingBox> boxes;
    std::string error;
    REQUIRE(importMassingBoxes(header + rows, boxes, &error));
    REQUIRE(boxes.size() == 4);
    CHECK(boxes[0].lining == MassingLining::Plaster);
    CHECK(boxes[1].lining == MassingLining::Timber);
    CHECK(boxes[2].lining == MassingLining::None);
    CHECK(massingLookSurface(boxes[0]) == MassingLookSurface::InteriorPlaster);
    CHECK(massingLookSurface(boxes[1]) == MassingLookSurface::InteriorTimber);
    CHECK(massingLookSurface(boxes[2]) == MassingLookSurface::PoleConcrete); // an empty lining: an added wall, as before
    CHECK(massingVisible(massingRole(boxes[3])));
    CHECK(massingLookSurface(boxes[3]) == MassingLookSurface::Glass);
    for (const MassingLookSurface s : {MassingLookSurface::InteriorPlaster, MassingLookSurface::InteriorTimber, MassingLookSurface::Glass})
        CHECK_FALSE(massingLookIsBuilding(s));
    // A lining on a box the build doesn't make changes nothing.
    MassingBox hidden = boxes[0];
    hidden.kind = "interior";
    CHECK(massingLookSurface(hidden) == MassingLookSurface::BoardConcrete);
    // A lining that isn't plaster or timber fails the table.
    CHECK_FALSE(importMassingBoxes(header + "RM-X,INV,wall,0,0,4,0.2,0,0,3,False,,brick\n", boxes, &error));
}

TEST_CASE("massing look: a lining on a row that is not kind wall fails the table") {
    const std::string header = "id,src,kind,cx,cy,sx,sy,rot,z0,z1,cover,slope,lining\n";
    std::vector<MassingBox> boxes;
    std::string error;
    // Leg: a building row with a lining would leave layout, so the table fails and names the row.
    CHECK_FALSE(importMassingBoxes(header + "RM-B,BLD,box,0,0,4,4,0,0,3,True,,plaster\n", boxes, &error));
    CHECK(error.find("RM-B") != std::string::npos);
    CHECK(error.find("kind wall only") != std::string::npos);
    CHECK_FALSE(importMassingBoxes(header + "RM-I,INV,interior,0,0,4,4,0,0,3,False,,timber\n", boxes, &error));
    // Control: the same row as kind wall, and the building row without a lining, both pass.
    CHECK(importMassingBoxes(header + "RM-B,BLD,wall,0,0,4,4,0,0,3,True,,plaster\n", boxes, &error));
    CHECK(importMassingBoxes(header + "RM-B,BLD,box,0,0,4,4,0,0,3,True,,\n", boxes, &error));
}

TEST_CASE("massing look: a table without the lining column gives every row the surface it had") {
    const std::string body = "A-1,BLD,box,0,0,2,2,0,0,3,True,\n"
                             "A-2,INV,wall,0,0,2,0.2,0,0,3,False,\n"
                             "A-3,BLD,stand,0,0,1,1,0,0,1,False,\n"
                             "A-4,BLD,deck,0,0,4,4,0,0,0.3,True,\n";
    std::vector<MassingBox> without, with;
    std::string error;
    REQUIRE(importMassingBoxes("id,src,kind,cx,cy,sx,sy,rot,z0,z1,cover,slope\n" + body, without, &error));
    std::string lined = body;
    for (std::size_t at = lined.find('\n'); at != std::string::npos; at = lined.find('\n', at + 2)) lined.insert(at, ",");
    REQUIRE(importMassingBoxes("id,src,kind,cx,cy,sx,sy,rot,z0,z1,cover,slope,lining\n" + lined, with, &error));
    REQUIRE(without.size() == 4);
    REQUIRE(with.size() == 4);
    CHECK(massingLookSurface(without[1]) == MassingLookSurface::PoleConcrete);
    CHECK(massingLookSurface(without[2]) == MassingLookSurface::GalvSteel);
    CHECK(massingLookSurface(without[3]) == MassingLookSurface::OakPlank);
    CHECK(massingLookIsBuilding(massingLookSurface(without[0])));
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(without[i].lining == MassingLining::None);
        CHECK(with[i].lining == MassingLining::None);
        CHECK(massingLookSurface(without[i]) == massingLookSurface(with[i]));
    }
}

TEST_CASE("massing streets: the table is read by id, width_m and pts") {
    const std::string header = "id,zone,district,kind,width_m,length_m,z_min,z_max,n_pts,pts,note\n";
    std::vector<MassingStreet> streets;
    std::string error;
    // The note column is never kept, whatever it holds.
    const std::string good = "# a comment\n" + header +
                             "ST-1,1,4,street,18.0,100,4,4,2,10.0:20.0;30.0:20.0,\"a; note: with, commas\"\n"
                             "ST-2,1,4,stair,6,50,4,9,3,0:0:4;5:0:5.5;5:10:7,-\n"
                             "ST-3,1,4,lane,3.5,0,0,0,1,7.5:8.5,-\n";
    REQUIRE(importMassingStreets(good, streets, &error));
    REQUIRE(streets.size() == 3);
    CHECK(streets[0].id == "ST-1");
    CHECK(near(streets[0].width, 18.0));
    REQUIRE(streets[0].points.size() == 2);
    CHECK(near(streets[0].points[1].x, 30.0));
    CHECK(near(streets[0].points[1].y, 20.0));
    REQUIRE(streets[1].points.size() == 3);
    CHECK(near(streets[1].points[2].x, 5.0));
    CHECK(near(streets[1].points[2].y, 10.0));
    CHECK(near(streets[1].points[2].z, 0.0)); // z is dropped
    REQUIRE(streets[2].points.size() == 1);

    CHECK_FALSE(importMassingStreets("id,width_m\nST-1,6\n", streets, &error));
    CHECK(error.find("no column pts") != std::string::npos);
    CHECK_FALSE(importMassingStreets("", streets, &error));
    CHECK(error.find("no header") != std::string::npos);
    CHECK_FALSE(importMassingStreets("id,width_m,pts\nST-1,0,1:1;2:2\n", streets, &error));
    CHECK(error.find("line 2") != std::string::npos);
    CHECK(error.find("width_m") != std::string::npos);
    CHECK_FALSE(importMassingStreets("id,width_m,pts\nST-1,six,1:1;2:2\n", streets, &error));
    CHECK_FALSE(importMassingStreets("id,width_m,pts\nST-1,6,1:1;2\n", streets, &error));
    CHECK(error.find("pts") != std::string::npos);
    CHECK_FALSE(importMassingStreets("id,width_m,pts\nST-1,6,1:1;2:x\n", streets, &error));
    CHECK_FALSE(importMassingStreets("id,width_m,pts\nST-1,6,1:1;\n", streets, &error));
    CHECK_FALSE(importMassingStreets("id,width_m,pts\nST-1,6,\n", streets, &error));
    CHECK_FALSE(importMassingStreets("id,width_m,pts\nST-1,6,1:1;2:2\nST-1,6,3:3\n", streets, &error));
    CHECK(error.find("twice") != std::string::npos);
    CHECK_FALSE(importMassingStreets("id,width_m,pts\nst 1,6,1:1\n", streets, &error));
    CHECK_FALSE(importMassingStreets("id,width_m,pts\nST-1,6\n", streets, &error));
    CHECK(error.find("fields") != std::string::npos);
    CHECK(streets.empty()); // cleared first
}

TEST_CASE("massing streets: pavement_m sets the carriageway, kerb to kerb") {
    std::vector<MassingStreet> streets;
    std::string error;
    REQUIRE(importMassingStreets("id,kind,width_m,pts,pavement_m\n"
                                 "ST-1,lane,6,0:0;10:0,1.5\n"
                                 "ST-2,street,18,0:0;10:0,\n"
                                 "ST-3,street,8,0:0,0\n",
                                 streets, &error));
    REQUIRE(streets.size() == 3);
    CHECK(near(streets[0].pavement, 1.5));
    CHECK(near(massingCarriageway(streets[0]), 3.0));
    CHECK(streets[1].pavement == 0.0); // empty: no pavements
    CHECK(near(massingCarriageway(streets[1]), 18.0));
    CHECK(near(massingCarriageway(streets[2]), 8.0));
    // Without the column every street is carriageway.
    REQUIRE(importMassingStreets("id,width_m,pts\nST-1,6,0:0\n", streets, &error));
    CHECK(streets[0].pavement == 0.0);

    CHECK_FALSE(importMassingStreets("id,width_m,pts,pavement_m\nST-1,6,0:0,3\n", streets, &error)); // nothing left
    CHECK(error.find("pavement_m") != std::string::npos);
    CHECK(error.find("line 2") != std::string::npos);
    CHECK_FALSE(importMassingStreets("id,width_m,pts,pavement_m\nST-1,6,0:0,-1\n", streets, &error));
    CHECK_FALSE(importMassingStreets("id,width_m,pts,pavement_m\nST-1,6,0:0,wide\n", streets, &error));
    CHECK_FALSE(importMassingStreets("id,width_m,pts,pavement_m,pavement_m\nST-1,6,0:0,1,1\n", streets, &error));
    CHECK(error.find("twice") != std::string::npos);
}

TEST_CASE("massing streets: the foot column marks a pedestrian way, blank or missing leaves it open") {
    std::vector<MassingStreet> streets;
    std::string error;
    REQUIRE(importMassingStreets("id,kind,width_m,pts,foot\n"
                                 "ST-1,core_lane,6,0:0;10:0,pedestrian\n"
                                 "ST-2,core_lane,6,0:0;10:0,\n"
                                 "ST-3,core_lane,6,0:0;10:0, pedestrian \n",
                                 streets, &error));
    REQUIRE(streets.size() == 3);
    CHECK(streets[0].foot);
    CHECK_FALSE(streets[1].foot);
    CHECK(streets[2].foot); // trimmed
    CHECK(streets[0].kind == "core_lane"); // the kind is kept
    REQUIRE(importMassingStreets("id,width_m,pts\nST-1,6,0:0\n", streets, &error));
    CHECK_FALSE(streets[0].foot); // no column: no street is marked

    CHECK_FALSE(importMassingStreets("id,width_m,pts,foot\nST-1,6,0:0,yes\n", streets, &error));
    CHECK(error.find("foot") != std::string::npos);
    CHECK(error.find("line 2") != std::string::npos);
    CHECK_FALSE(importMassingStreets("id,width_m,pts,foot,foot\nST-1,6,0:0,,\n", streets, &error));
    CHECK(error.find("twice") != std::string::npos);
}

TEST_CASE("massing streets: sections drop the shared surfaces and pave the kerbed band") {
    std::vector<MassingStreet> streets;
    REQUIRE(importMassingStreets("id,kind,width_m,pts,pavement_m\n"
                                 "CL-1,core_lane,6,0:0;10:0,1.5\n"
                                 "LN-1,lane,4,0:0;0:10,\n"
                                 "LS-1,link_street,8,0:0;5:5,\n"
                                 "ST-1,street,10,0:0;20:0,\n"
                                 "ST-2,street,14,0:0;20:0,4\n"
                                 "RD-1,road,18,0:0;0:20,\n"
                                 "EX-1,expressway,24,0:0;30:0,\n",
                                 streets));
    REQUIRE(streets.size() == 7);
    // Nothing asked: nothing changes.
    std::vector<MassingStreet> same = streets;
    std::size_t paved = 99;
    CHECK(massingStreetSections(same, MassingStreetSections{}, &paved) == 0);
    CHECK(paved == 0);
    REQUIRE(same.size() == 7);
    CHECK(near(same[0].pavement, 1.5));
    CHECK(same[3].pavement == 0.0);

    MassingStreetSections sections;
    sections.sharedUpTo = 6.0;
    sections.kerbFrom = 10.0;
    sections.kerbTo = 18.0;
    sections.pavementShare = 0.2;
    CHECK(massingStreetSections(streets, sections, &paved) == 2); // the core lane and the lane, 6 m and under
    CHECK(paved == 2);                                             // the 10 and 18 m streets; the 14 m keeps its own
    REQUIRE(streets.size() == 5);
    CHECK(streets[0].id == "LS-1");
    CHECK(streets[0].pavement == 0.0); // 8 m: under the band, no kerb
    CHECK(streets[1].id == "ST-1");
    CHECK(near(streets[1].pavement, 2.0));
    CHECK(near(massingCarriageway(streets[1]), 6.0));
    CHECK(near(streets[2].pavement, 4.0)); // the table's own pavements stay
    CHECK(near(streets[3].pavement, 3.6));
    CHECK(streets[4].pavement == 0.0); // 24 m: over the band
    // A bad share leaves the pavements alone but still drops the shared surfaces.
    REQUIRE(importMassingStreets("id,width_m,pts\nCL-1,6,0:0\nST-1,10,0:0\n", streets));
    sections.pavementShare = 0.5;
    CHECK(massingStreetSections(streets, sections, &paved) == 1);
    CHECK(paved == 0);
    REQUIRE(streets.size() == 1);
    CHECK(streets[0].pavement == 0.0);
}

TEST_CASE("massing streets: points move to the engine frame") {
    std::vector<MassingStreet> streets;
    REQUIRE(importMassingStreets("id,width_m,pts\nST-1,6,100:200;-50:900\n", streets));
    massingStreetsToEngine(streets, 1000.0);
    REQUIRE(streets[0].points.size() == 2);
    CHECK(near(streets[0].points[0].x, -400.0)); // x - side/2
    CHECK(near(streets[0].points[0].y, 300.0));  // side/2 - y
    CHECK(near(streets[0].points[1].x, -550.0));
    CHECK(near(streets[0].points[1].y, -400.0));
}

TEST_CASE("massing road mask: a street reads 255 inside, 128 at its edge and 0 from the feather out") {
    constexpr std::size_t n = 100;
    std::vector<std::uint8_t> mask(n * n, 7);
    MassingStreet s;
    s.id = "S";
    s.width = 6.0;
    s.points = {{-60.0, 0.5, 0.0}, {60.0, 0.5, 0.0}}; // along x, past the mask's edges; pixel row 50 is centred at y = 0.5
    massingRoadMask({s}, n, 100.0, kMassingRoadFeather, mask.data());
    const auto at = [&](std::size_t ix, std::size_t iy) { return static_cast<int>(mask[iy * n + ix]); };
    CHECK(at(50, 50) == 255); // on the centre line
    CHECK(at(50, 51) == 255); // 1 m off
    CHECK(at(50, 52) == 191); // 2 m: 0.5 + 1/4
    CHECK(at(50, 53) == 128); // 3 m: the edge
    CHECK(at(50, 54) == 64);  // 4 m
    CHECK(at(50, 55) == 0);   // 5 m: the feather's end
    CHECK(at(50, 45) == 0);
    CHECK(at(50, 49) == 255);
    CHECK(at(50, 47) == 128); // the other side's edge, 3 m
    // The outermost ring stays empty even where the street runs through it; the rest of the row is full.
    CHECK(at(0, 50) == 0);
    CHECK(at(n - 1, 50) == 0);
    CHECK(at(1, 50) == 255);
    CHECK(at(n - 2, 50) == 255);
    // Every byte was written.
    CHECK(at(10, 10) == 0);
    CHECK(at(0, 0) == 0);
}

TEST_CASE("massing road mask: the width sets the edge, the max of streets wins, a lone point is a disc") {
    constexpr std::size_t n = 100;
    std::vector<std::uint8_t> mask(n * n);
    MassingStreet wide, narrow, dot;
    wide.width = 12.0;
    wide.points = {{-30.5, 0.5, 0.0}, {-10.5, 0.5, 0.0}}; // along x, on pixel row 50
    narrow.width = 2.0;
    narrow.points = {{-19.5, -40.0, 0.0}, {-19.5, 40.0, 0.0}}; // along y, on pixel column 30
    dot.width = 4.0;
    dot.points = {{-30.5, -30.5, 0.0}}; // pixel (19, 19)
    massingRoadMask({wide, narrow, dot}, n, 100.0, kMassingRoadFeather, mask.data());
    const auto at = [&](std::size_t ix, std::size_t iy) { return static_cast<int>(mask[iy * n + ix]); };
    // Wide: its edge is 6 m off the centre line; past the segment's ends it rounds off.
    CHECK(at(25, 56) == 128);
    CHECK(at(25, 55) == 191);
    CHECK(at(25, 58) == 0);
    // Narrow: even on its centre line it reads 191 (0.5 + 1/4), 128 at its edge 1 m off and 0 from 3 m.
    CHECK(at(30, 20) == 191);
    CHECK(at(31, 20) == 128);
    CHECK(at(32, 20) == 64);
    CHECK(at(33, 20) == 0);
    // Where they cross, the wide street's 255 is not lowered by the narrow one's 191.
    CHECK(at(30, 50) == 255);
    // The disc: 255 at its centre, 128 at its 2 m edge, 0 from 4 m.
    CHECK(at(19, 19) == 255);
    CHECK(at(21, 19) == 128);
    CHECK(at(19, 21) == 128);
    CHECK(at(23, 19) == 0);
    // Nothing else is touched.
    CHECK(at(80, 80) == 0);
}

TEST_CASE("massing road mask: a street with pavements masks its carriageway only") {
    constexpr std::size_t n = 100;
    std::vector<std::uint8_t> mask(n * n);
    MassingStreet lane;
    lane.width = 10.0;
    lane.pavement = 2.0; // a 6 m carriageway
    lane.points = {{-60.0, 0.5, 0.0}, {60.0, 0.5, 0.0}}; // pixel row 50 centred on it
    massingRoadMask({lane}, n, 100.0, kMassingRoadFeather, mask.data());
    const auto at = [&](std::size_t ix, std::size_t iy) { return static_cast<int>(mask[iy * n + ix]); };
    CHECK(at(50, 50) == 255);
    CHECK(at(50, 53) == 128); // the kerb, 3 m off: as a 6 m street's edge
    CHECK(at(50, 55) == 0);   // the street's own edge, 5 m off, reads as ground
    CHECK(at(50, 47) == 128);

    // The same street without pavements reads to its full width.
    lane.pavement = 0.0;
    massingRoadMask({lane}, n, 100.0, kMassingRoadFeather, mask.data());
    CHECK(at(50, 55) == 128);
}

TEST_CASE("massing road mask: an empty table, a bad size or a bad feather leaves zeros") {
    std::vector<std::uint8_t> mask(16 * 16, 9);
    massingRoadMask({}, 16, 16.0, kMassingRoadFeather, mask.data());
    for (const std::uint8_t b : mask) CHECK(b == 0);
    MassingStreet s;
    s.width = 4.0;
    s.points = {{0.0, 0.0, 0.0}};
    std::fill(mask.begin(), mask.end(), std::uint8_t{9});
    massingRoadMask({s}, 16, 16.0, 0.0, mask.data());
    for (const std::uint8_t b : mask) CHECK(b == 0);
    massingRoadMask({s}, 0, 16.0, kMassingRoadFeather, mask.data()); // no size: nothing written, nothing read
}

// ---- A window box's pane (OR:37829) ----
// The chain the build runs, predicted before it: the box, the pane's yaw and scale (massingWindowPane), a point on the
// pane taken in the engine frame from the box alone, its local position on the engine's centred cube (1 m a side at
// scale 1, so -50..50 cm), gUV as the glass pane material maps it, and the seal by glassDetail.
namespace {
constexpr double kPaneTestPi = 3.14159265358979323846;
constexpr double kPaneTestSide = 1000.0;

// A point in the engine frame (m) to a cube's local position (cm): Unreal's yaw turns the cube's local x to
// (cos yaw, sin yaw).
MassingVec paneLocalCm(MassingVec p, MassingVec c, double yawDeg, MassingVec s) {
    const double y = yawDeg * kPaneTestPi / 180.0;
    const double dx = p.x - c.x, dy = p.y - c.y, dz = p.z - c.z;
    const double lx = dx * std::cos(y) + dy * std::sin(y), ly = -dx * std::sin(y) + dy * std::cos(y);
    return {lx / s.x * 100.0, ly / s.y * 100.0, dz / s.z * 100.0};
}

// The glass pane material's seal at a local position: GlassPaneCode's
// "float2 gUV = saturate(LocalPos.yz / 100.0 + 0.5);" (Source/ForgottenThird/FTBuildLookMaterialsCommandlet.cpp :1309),
// then glassDetail's seal (Core/src/GlassSurface.cpp :68) at PaneSize (w, h).
float paneSealAt(MassingVec localCm, double w, double h) {
    const float u = std::clamp(static_cast<float>(localCm.y / 100.0 + 0.5), 0.f, 1.f);
    const float v = std::clamp(static_cast<float>(localCm.z / 100.0 + 0.5), 0.f, 1.f);
    return glassDetail(u, v, static_cast<float>(w), static_cast<float>(h), 0.37f, 0.15f, 0.f, -1.f, -1.f).seal;
}

MassingVec paneMove(MassingVec a, MassingVec d, double k) { return {a.x + d.x * k, a.y + d.y * k, a.z + d.z * k}; }

// The box's own axes in the engine frame, from the box alone, as the build lays its cube at massingEngineYaw(rot):
// u (the cube's local x) and w (its local y).
void paneBoxAxes(const MassingBox& b, MassingVec& u, MassingVec& w) {
    const double y = massingEngineYaw(b.rot) * kPaneTestPi / 180.0;
    u = {std::cos(y), std::sin(y), 0.0};
    w = {-std::sin(y), std::cos(y), 0.0};
}

MassingBox paneWindowBox(double cx, double cy, double sx, double sy, double rot) {
    MassingBox b;
    b.id = "WIN";
    b.kind = "window";
    b.cx = cx;
    b.cy = cy;
    b.sx = sx;
    b.sy = sy;
    b.rot = rot;
    b.z0 = 8.3;
    b.z1 = 9.5;
    return b;
}
} // namespace

TEST_CASE("massing: a window box's pane lays the glass material's thin x across the wall, at any rot") {
    struct Case {
        const char* name;
        double sx, sy, rot;
    };
    // A wall along plan x (BK-15's form), a wall along plan y, and two boxes at a rot not a multiple of 90.
    const Case cases[] = {{"wall along plan x", 2.0, 0.395, 0.0},
                          {"wall along plan y", 0.3, 1.6, 0.0},
                          {"rot 27, thin along its w", 1.8, 0.35, 27.0},
                          {"rot -63.5, thin along its u", 0.25, 1.4, -63.5}};
    for (const Case& k : cases) {
        CAPTURE(k.name);
        const MassingBox b = paneWindowBox(789.1, 403.2025, k.sx, k.sy, k.rot);
        const double h = b.z1 - b.z0;
        const MassingWindowPane pane = massingWindowPane(b, h);
        REQUIRE(pane.ok);
        MassingVec u, w;
        paneBoxAxes(b, u, w);
        const bool thinU = k.sx < k.sy;
        const MassingVec across = thinU ? u : w, along = thinU ? w : u;
        const double width = thinU ? k.sy : k.sx;
        CHECK(pane.thinAlongU == thinU);
        CHECK(pane.depth == doctest::Approx(thinU ? k.sx : k.sy));
        CHECK(pane.paneW == doctest::Approx(width));
        CHECK(pane.paneH == doctest::Approx(h));
        CHECK(pane.scale.x == doctest::Approx(kMassingPaneThick));
        CHECK(pane.scale.y == doctest::Approx(width));
        CHECK(pane.scale.z == doctest::Approx(h));
        const MassingVec c = massingEnginePoint(kPaneTestSide, b.cx, b.cy, b.z0 + h * 0.5);
        // Without the quarter turn the thin side would take: the negative leg.
        const double wrongYaw = pane.yaw + (thinU ? 90.0 : -90.0);
        for (const double sgn : {1.0, -1.0}) {
            CAPTURE(sgn);
            const MassingVec face = paneMove(c, across, sgn * kMassingPaneThick * 0.5);
            const MassingVec l = paneLocalCm(face, c, pane.yaw, pane.scale);
            // The centre of the pane's local +x or -x face: gUV (0.5, 0.5), seal 0.
            CHECK(l.x == doctest::Approx(sgn * 50.0).epsilon(1e-9));
            CHECK(std::abs(l.y) < 1e-9);
            CHECK(std::abs(l.z) < 1e-9);
            CHECK(paneSealAt(l, pane.paneW, pane.paneH) == 0.f);
            // 0.005 m in from the edge along the wall, from its top and from its bottom: seal 1.
            const MassingVec sideEdge = paneMove(face, along, sgn * (width * 0.5 - 0.005));
            const MassingVec topEdge = paneMove(face, {0.0, 0.0, 1.0}, h * 0.5 - 0.005);
            const MassingVec bottomEdge = paneMove(face, {0.0, 0.0, 1.0}, -(h * 0.5 - 0.005));
            CHECK(paneSealAt(paneLocalCm(sideEdge, c, pane.yaw, pane.scale), pane.paneW, pane.paneH) == 1.f);
            CHECK(paneSealAt(paneLocalCm(topEdge, c, pane.yaw, pane.scale), pane.paneW, pane.paneH) == 1.f);
            CHECK(paneSealAt(paneLocalCm(bottomEdge, c, pane.yaw, pane.scale), pane.paneW, pane.paneH) == 1.f);
            // 0.02 m in from that edge the seal is gone: the seal is the edge's alone.
            const MassingVec inner = paneMove(face, along, sgn * (width * 0.5 - 0.02));
            CHECK(paneSealAt(paneLocalCm(inner, c, pane.yaw, pane.scale), pane.paneW, pane.paneH) == 0.f);
            // The negative leg: at the wrong yaw the face centre is not on the cube's x face, and the edge point
            // reads the pane's middle (seal 0, not 1).
            const MassingVec lw = paneLocalCm(face, c, wrongYaw, pane.scale);
            CHECK(std::abs(lw.x - sgn * 50.0) > 1.0);
            CHECK(paneSealAt(paneLocalCm(sideEdge, c, wrongYaw, pane.scale), pane.paneW, pane.paneH) == 0.f);
        }
    }
}

TEST_CASE("massing: control: BK-15's present form, a deep cube in the pane material, seals its whole +y face") {
    // 2.0 x 0.395 x 1.2 at yaw 0, no pane function: the cube at massingEngineYaw(rot), scale (sx, sy, h), the
    // material's default PaneSize 1.5 x 2.5. Its +y face centre is local (0, 50, 0): gUV.x 1, edge distance 0, seal 1.
    const MassingBox b = paneWindowBox(789.1, 403.2025, 2.0, 0.395, 0.0);
    const double h = b.z1 - b.z0;
    MassingVec u, w;
    paneBoxAxes(b, u, w);
    const MassingVec c = massingEnginePoint(kPaneTestSide, b.cx, b.cy, b.z0 + h * 0.5);
    const MassingVec face = paneMove(c, w, b.sy * 0.5);
    const MassingVec l = paneLocalCm(face, c, massingEngineYaw(b.rot), {b.sx, b.sy, h});
    CHECK(l.y == doctest::Approx(50.0));
    MESSAGE("control: BK-15 present form +y face centre seal " << paneSealAt(l, 1.5, 2.5));
    CHECK(paneSealAt(l, 1.5, 2.5) == doctest::Approx(1.0));
}

TEST_CASE("massing: a window box keeps the glass look under -Windows, and an odd box has no pane") {
    const MassingBox b = paneWindowBox(789.1, 403.2025, 2.0, 0.395, 0.0);
    // FTBuildMassingWorld :3580 puts WindowLook of the box's surface on it, and WindowLook is loaded only for a
    // building surface (massingLookIsBuilding): a window's stays null, so the window master never reaches it.
    CHECK(massingLookSurface(b) == MassingLookSurface::Glass);
    CHECK_FALSE(massingLookIsBuilding(MassingLookSurface::Glass));
    MassingBox square = b;
    square.sy = square.sx;
    CHECK_FALSE(massingWindowPane(square, 1.2).ok);
    MassingBox sloped = b;
    sloped.sloped = true;
    CHECK_FALSE(massingWindowPane(sloped, 1.2).ok);
    MassingBox tilted = b;
    tilted.riseU = 0.1;
    CHECK_FALSE(massingWindowPane(tilted, 1.2).ok);
    CHECK_FALSE(massingWindowPane(b, 0.0).ok);
    // No allocation.
    const MassingBox other = paneWindowBox(1.0, 2.0, 0.3, 1.6, 27.0);
    const auto before = ftcore_test::allocStats().count;
    double sum = 0.0;
    for (int i = 0; i < 16; ++i) sum += massingWindowPane((i & 1) ? b : other, 1.2).yaw;
    const auto after = ftcore_test::allocStats().count;
    CHECK(sum != 0.0);
    if (ftcore_test::allocHookInstalled()) CHECK(after == before);
}
