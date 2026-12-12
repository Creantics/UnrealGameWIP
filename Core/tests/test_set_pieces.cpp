// The story's set pieces (SetPieces.h, row 2.6): the shipped table, the reader's refusals, the course, the guide, the
// water and its level, the goal in mode and the race's clock, and each piece played to its goal by its pilot with the
// shipped tunings.

#include "AllocCounter.h"
#include "TestAssets.h"

#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include "ftcore/SetPieces.h"
#include "ftcore/VehicleDrive.h"
#include "ftcore/WaterBodies.h"

#include <cmath>
#include <string>

namespace {

constexpr float kTestPi = 3.14159265358979f;

ftcore::SetPieceTable shippedPieces() {
    std::string text, error;
    ftcore::SetPieceTable table;
    REQUIRE(ftcore_test::readProjectData("Field/set_pieces.json", text));
    const bool ok = ftcore::importSetPieceTable(text, table, &error);
    INFO(error);
    REQUIRE(ok);
    return table;
}

ftcore::VehicleTuning shippedTuning(const std::string& name) {
    std::string text, error;
    ftcore::VehicleTuning t;
    REQUIRE(ftcore_test::readProjectData("Vehicles/" + name + ".json", text));
    const bool ok = ftcore::importVehicleTuning(text, t, &error);
    INFO(name << ": " << error);
    REQUIRE(ok);
    return t;
}

bool refused(const std::string& json, const std::string& want) {
    ftcore::SetPieceTable table;
    std::string error;
    const bool ok = ftcore::importSetPieceTable(json, table, &error);
    INFO(json << " -> " << error);
    CHECK(table.rows.empty());
    return !ok && error.find(want) != std::string::npos;
}

std::string onePiece(const std::string& body) { return "{\"version\": 1, \"pieces\": [" + body + "]}"; }

// A vehicle piece driven headless by its pilot from a start `aside` m off the course line, heading `skew` radians off
// its facing. Returns the event that ended it (or None after `cap` s) and how long it took.
struct DriveResult {
    ftcore::SetPieceEvent end = ftcore::SetPieceEvent::None;
    float seconds = 0.f;
    bool latched = false;
    float metres = 0.f;
};
DriveResult drivePiece(const ftcore::SetPieceRow& row, float yaw, float aside, float skew, float cap) {
    const ftcore::VehicleTuning tuning = shippedTuning(row.vehicle);
    ftcore::VehicleDrive car;
    car.setTuning(tuning);
    const ftcore::Vec2 start{12.f, -7.f};
    const ftcore::SetPieceCourse course = ftcore::setPieceCourse(row, start, 3.f, yaw);
    const ftcore::Vec2 at{start.x - course.dir.y * aside, start.y + course.dir.x * aside};
    ftcore::VehicleState s = car.parked(at.x * 100.f, at.y * 100.f, yaw + skew);
    ftcore::SetPieceRun run;
    run.begin(row, course);
    DriveResult r;
    constexpr float dt = 1.f / 60.f;
    for (float t = 0.f; t < cap; t += dt) {
        const ftcore::Vec2 p{s.x / 100.f, s.y / 100.f};
        const ftcore::SetPiecePilot pilot = ftcore::setPiecePilot(row, course, p, s.heading, s.speed() / 100.f);
        ftcore::VehicleInput in;
        in.throttle = pilot.throttle;
        in.brake = pilot.brake;
        in.steer = pilot.steer;
        in.guide = ftcore::setPieceGuide(row, course, p);
        car.step(s, in, dt);
        r.latched = r.latched || s.latched;
        const ftcore::SetPieceEvent e = run.tick({{s.x / 100.f, s.y / 100.f}, true}, dt);
        if (e != ftcore::SetPieceEvent::None) {
            r.end = e;
            r.seconds = run.time();
            r.metres = run.modeMetres();
            return r;
        }
    }
    r.seconds = cap;
    return r;
}

} // namespace

TEST_CASE("set pieces: the shipped table holds the four story set pieces, each with what it needs") {
    const ftcore::SetPieceTable table = shippedPieces();
    CHECK(table.rows.size() == 4);
    const ftcore::SetPieceRow* swim = table.find("214", 5, 0);
    const ftcore::SetPieceRow* drive = table.find("212", 4, 0);
    const ftcore::SetPieceRow* skiff = table.find("401", 14, 0);
    const ftcore::SetPieceRow* bike = table.find("112", 38, 0);
    REQUIRE(swim);
    REQUIRE(drive);
    REQUIRE(skiff);
    REQUIRE(bike);
    CHECK(table.find("214", 5, 1) == nullptr);
    CHECK(table.find("214", 11, 0) == nullptr);
    CHECK(swim->kind == ftcore::SetPieceKind::Swim);
    CHECK(drive->kind == ftcore::SetPieceKind::Drive);
    CHECK(skiff->kind == ftcore::SetPieceKind::Skiff);
    CHECK(bike->kind == ftcore::SetPieceKind::RailBike);
    // The swim is in water a swimmer can't stand in; the skiff has water; the race alone has a clock.
    CHECK(swim->hasWater);
    CHECK(swim->water.depth >= ftcore::kWaterSwimDepth);
    CHECK(skiff->hasWater);
    CHECK(bike->seconds > 0.f);
    CHECK(swim->seconds == 0.f);
    CHECK(drive->seconds == 0.f);
    CHECK(skiff->seconds == 0.f);
    // Each vehicle's own file loads; the guided ones latch to a guide, faster on it than off it.
    for (const ftcore::SetPieceRow* r : {drive, skiff, bike}) {
        const ftcore::VehicleTuning t = shippedTuning(r->vehicle);
        if (r->guide) {
            INFO(r->vehicle);
            CHECK(t.guideSpeedCap > 0.f);
            CHECK(t.guideSpeedCap > t.speedCap);
        }
    }
    CHECK_FALSE(drive->guide);
    CHECK(skiff->guide);
    CHECK(bike->guide);
    // One level toggle: the black water stands higher from the skiff's scene on.
    CHECK(swim->water.level.fromScene == "401");
    CHECK(swim->water.level.rise > 0.f);
    CHECK(std::string(ftcore::setPieceKindName(ftcore::SetPieceKind::RailBike)) == "railbike");
    CHECK(ftcore::setPieceRides(ftcore::SetPieceKind::Skiff));
    CHECK_FALSE(ftcore::setPieceRides(ftcore::SetPieceKind::Swim));
}

TEST_CASE("set pieces: the reader refuses a row that can't be played, naming its path") {
    const std::string ok = R"({"scene": "212", "beat": 4, "step": 0, "kind": "drive", "distance": 50, "radius": 5, "vehicle": "microvan"})";
    {
        ftcore::SetPieceTable table;
        std::string error;
        CHECK(ftcore::importSetPieceTable(onePiece(ok), table, &error));
        CHECK(table.rows.size() == 1);
    }
    CHECK(refused(onePiece(R"({"scene": "212", "beat": 4, "step": 0, "kind": "fly", "distance": 50, "radius": 5, "vehicle": "microvan"})"), "pieces[0].kind"));
    CHECK(refused(onePiece(R"({"scene": "212", "beat": 4, "step": 0, "kind": "drive", "distance": 50, "radius": 5})"), "needs a vehicle"));
    CHECK(refused(onePiece(R"({"scene": "212", "beat": 4, "step": 0, "kind": "drive", "distance": 50, "radius": 5, "vehicle": "Micro Van"})"), "pieces[0].vehicle"));
    CHECK(refused(onePiece(R"({"scene": "214", "beat": 5, "step": 0, "kind": "swim", "distance": 40, "radius": 3})"), "a swim needs water"));
    CHECK(refused(onePiece(R"({"scene": "214", "beat": 5, "step": 0, "kind": "swim", "distance": 40, "radius": 3, "water": {"halfWidth": 10, "depth": 1}})"), "a swim needs water"));
    CHECK(refused(onePiece(R"({"scene": "214", "beat": 5, "step": 0, "kind": "swim", "distance": 40, "radius": 3, "vehicle": "skiff", "water": {"halfWidth": 10, "depth": 5}})"), "takes no vehicle"));
    CHECK(refused(onePiece(R"({"scene": "212", "beat": 4, "step": 0, "kind": "drive", "distance": 5, "radius": 5, "vehicle": "microvan"})"), "pieces[0].radius"));
    CHECK(refused(onePiece(R"({"scene": "212", "beat": 4, "step": 0, "kind": "drive", "distance": 50, "radius": 5, "vehicle": "microvan", "seconds": 5})"), "pieces[0].seconds"));
    CHECK(refused(onePiece(R"({"scene": "212", "beat": 4, "step": 0, "kind": "drive", "distance": 5000, "radius": 5, "vehicle": "microvan"})"), "pieces[0].distance"));
    CHECK(refused(onePiece(R"({"scene": "212", "beat": 4, "step": 0, "kind": "drive", "distance": 50, "radius": 5, "vehicle": "microvan", "speed": 3})"), "unknown key speed"));
    CHECK(refused(onePiece(R"({"scene": "214", "beat": 5, "step": 0, "kind": "swim", "distance": 40, "radius": 3, "water": {"halfWidth": 10, "depth": 5, "level": {"rise": 1}}})"), "level.fromScene"));
    CHECK(refused(onePiece(ok + "," + ok), "given twice"));
    CHECK(refused(R"({"version": 2, "pieces": []})", "version"));
    CHECK(refused("{\"version\": 1}", "pieces: expected an array"));
}

TEST_CASE("set pieces: the course runs along the start's facing; the guide's offset and the water follow it") {
    ftcore::SetPieceRow row;
    row.kind = ftcore::SetPieceKind::Skiff;
    row.distance = 100.f;
    row.radius = 5.f;
    row.vehicle = "skiff";
    row.guide = true;
    row.hasWater = true;
    row.water.halfWidth = 8.f;
    row.water.depth = 3.f;
    row.water.level.rise = 1.5f;
    row.water.level.fromScene = "401";
    const ftcore::SetPieceCourse c = ftcore::setPieceCourse(row, {10.f, 20.f}, 2.f, kTestPi / 2.f); // facing +y
    CHECK(c.goal.x == doctest::Approx(10.f).epsilon(1e-4));
    CHECK(c.goal.y == doctest::Approx(120.f));
    CHECK(ftcore::setPieceAlong(c, {10.f, 70.f}) == doctest::Approx(50.f));
    // 90 degrees toward +y of a +y facing is -x.
    CHECK(ftcore::setPieceAside(c, {7.f, 70.f}) == doctest::Approx(3.f));
    const ftcore::VehicleGuide g = ftcore::setPieceGuide(row, c, {7.f, 70.f});
    CHECK(g.present);
    CHECK(g.offset == doctest::Approx(300.f));
    CHECK(g.dirY == doctest::Approx(1.f));
    CHECK_FALSE(ftcore::setPieceGuide(row, c, {10.f, 20.f - ftcore::kSetPieceGuideMargin - 1.f}).present);
    CHECK_FALSE(ftcore::setPieceGuide(row, c, {10.f, 120.f + ftcore::kSetPieceGuideMargin + 1.f}).present);
    ftcore::SetPieceRow plain = row;
    plain.guide = false;
    CHECK_FALSE(ftcore::setPieceGuide(plain, c, {10.f, 70.f}).present);

    const ftcore::WaterBody low = ftcore::setPieceWater(row, c, false);
    const ftcore::WaterBody high = ftcore::setPieceWater(row, c, true);
    // A ride's surface is its floor (z 2): dry there at the low level; its bed 3 m under the surface.
    CHECK(low.level == doctest::Approx(2.f));
    CHECK(high.level == doctest::Approx(3.5f));
    CHECK(low.bed == doctest::Approx(-1.f));
    CHECK(high.bed == doctest::Approx(0.5f));
    // A swim's water stands its depth over the floor, so the lead swims on flat ground; the bed is the floor.
    ftcore::SetPieceRow swim = row;
    swim.kind = ftcore::SetPieceKind::Swim;
    swim.vehicle.clear();
    swim.guide = false;
    const ftcore::WaterBody swimLow = ftcore::setPieceWater(swim, c, false);
    const ftcore::WaterBody swimHigh = ftcore::setPieceWater(swim, c, true);
    CHECK(swimLow.bed == doctest::Approx(2.f));
    CHECK(swimLow.level == doctest::Approx(5.f));
    CHECK(swimHigh.level == doctest::Approx(6.5f));
    CHECK(swimHigh.bed == doctest::Approx(2.f));
    for (const ftcore::Vec2 p : {ftcore::Vec2{10.f, 20.f}, ftcore::Vec2{10.f, 120.f}, ftcore::Vec2{17.5f, 70.f},
                                  ftcore::Vec2{10.f, 20.f - ftcore::kSetPieceWaterMargin + 0.5f}})
        CHECK(low.covers(p));
    CHECK_FALSE(low.covers({19.f, 70.f}));
    CHECK_FALSE(low.covers({10.f, 120.f + ftcore::kSetPieceWaterMargin + 1.f}));
    // No toggle without a scene; no body without water.
    ftcore::SetPieceRow still = row;
    still.water.level = {};
    CHECK(ftcore::setPieceWater(still, c, true).level == doctest::Approx(2.f));
    ftcore::SetPieceRow dry = row;
    dry.hasWater = false;
    CHECK_FALSE(ftcore::setPieceWater(dry, c, false).covers({10.f, 70.f}));
}

TEST_CASE("set pieces: the goal counts only in the piece's own mode; a race's clock sends it back to the start") {
    ftcore::SetPieceRow row;
    row.kind = ftcore::SetPieceKind::RailBike;
    row.distance = 50.f;
    row.radius = 4.f;
    row.seconds = 10.f;
    row.vehicle = "railbike";
    const ftcore::SetPieceCourse c = ftcore::setPieceCourse(row, {0.f, 0.f}, 0.f, 0.f);
    ftcore::SetPieceRun run;
    run.begin(row, c);
    CHECK(run.tries() == 1);
    // On foot at the goal: nothing.
    CHECK(run.tick({{0.f, 0.f}, false}, 0.1f) == ftcore::SetPieceEvent::None);
    CHECK(run.tick({{50.f, 0.f}, false}, 0.1f) == ftcore::SetPieceEvent::None);
    CHECK(run.otherMetres() == doctest::Approx(50.f));
    CHECK(run.modeMetres() == doctest::Approx(0.f));
    // The clock runs out: TimedOut, and a restart is a fresh try.
    ftcore::SetPieceEvent e = ftcore::SetPieceEvent::None;
    for (int i = 0; i < 200 && e == ftcore::SetPieceEvent::None; ++i) e = run.tick({{10.f, 0.f}, true}, 0.1f);
    CHECK(e == ftcore::SetPieceEvent::TimedOut);
    CHECK(run.time() >= 10.f);
    run.restart();
    CHECK(run.tries() == 2);
    CHECK(run.time() == 0.f);
    CHECK(run.bestAlong() == 0.f);
    // Seated, inside the radius: reached once, then quiet.
    CHECK(run.tick({{0.f, 0.f}, true}, 0.1f) == ftcore::SetPieceEvent::None);
    CHECK(run.tick({{47.f, 1.f}, true}, 0.1f) == ftcore::SetPieceEvent::Reached);
    CHECK(run.done());
    CHECK(run.modeMetres() == doctest::Approx(std::sqrt(47.f * 47.f + 1.f)));
    CHECK(run.tick({{47.f, 1.f}, true}, 0.1f) == ftcore::SetPieceEvent::None);
    // No clock: never times out.
    ftcore::SetPieceRow untimed = row;
    untimed.seconds = 0.f;
    ftcore::SetPieceRun calm;
    calm.begin(untimed, c);
    e = ftcore::SetPieceEvent::None;
    for (int i = 0; i < 5000 && e == ftcore::SetPieceEvent::None; ++i) e = calm.tick({{0.f, 0.f}, true}, 0.1f);
    CHECK(e == ftcore::SetPieceEvent::None);
}

TEST_CASE("set pieces: the van drive reaches its goal under the pilot, from any facing and a bad start") {
    const ftcore::SetPieceTable table = shippedPieces();
    const ftcore::SetPieceRow& row = *table.find("212", 4, 0);
    for (const float yaw : {0.f, 0.7f, -2.2f, 3.0f}) {
        for (const float skew : {0.f, 0.5f, -0.6f}) {
            const DriveResult r = drivePiece(row, yaw, 1.5f, skew, 120.f);
            INFO("yaw " << yaw << " skew " << skew << " took " << r.seconds);
            CHECK(r.end == ftcore::SetPieceEvent::Reached);
            CHECK(r.seconds < 40.f);
            CHECK(r.metres >= row.distance - row.radius - 2.f);
            CHECK_FALSE(r.latched);
        }
    }
}

TEST_CASE("set pieces: the skiff and the rail bike latch to their guide and run it to the goal; the bike beats its clock") {
    const ftcore::SetPieceTable table = shippedPieces();
    for (const ftcore::SetPieceRow* row : {table.find("401", 14, 0), table.find("112", 38, 0)}) {
        REQUIRE(row);
        for (const float yaw : {0.f, 1.2f, -2.5f}) {
            for (const float aside : {0.f, 0.4f, -0.5f}) {
                const DriveResult r = drivePiece(*row, yaw, aside, 0.1f, 300.f);
                INFO(row->vehicle << " yaw " << yaw << " aside " << aside << " took " << r.seconds);
                CHECK(r.end == ftcore::SetPieceEvent::Reached);
                CHECK(r.latched);
                if (row->seconds > 0.f) CHECK(r.seconds < row->seconds * 0.8f);
            }
        }
    }
}

TEST_CASE("set pieces: the swim crosses its water, deep enough to swim the whole way, in both levels") {
    const ftcore::SetPieceTable table = shippedPieces();
    const ftcore::SetPieceRow& row = *table.find("214", 5, 0);
    const ftcore::SetPieceCourse c = ftcore::setPieceCourse(row, {267.46f, 1006.74f}, 0.f, 86.f * kTestPi / 180.f);
    for (const bool raised : {false, true}) {
        const ftcore::WaterBody w = ftcore::setPieceWater(row, c, raised);
        ftcore::SetPieceRun run;
        run.begin(row, c);
        ftcore::Vec2 p = c.start;
        ftcore::SetPieceEvent e = ftcore::SetPieceEvent::None;
        constexpr float dt = 1.f / 30.f;
        float minColumn = 1e9f;
        for (int i = 0; i < 3600 && e == ftcore::SetPieceEvent::None; ++i) {
            CHECK(w.covers(p));
            minColumn = std::fmin(minColumn, std::fmin(w.level - w.bedAt(p), w.level - c.z)); // the floor under the lead is z
            const ftcore::SetPiecePilot pilot = ftcore::setPiecePilot(row, c, p, 0.f, 0.f);
            p = {p.x + pilot.swim.x * ftcore::kWaterSwimSpeed * dt, p.y + pilot.swim.y * ftcore::kWaterSwimSpeed * dt};
            e = run.tick({p, true}, dt);
        }
        INFO("raised " << raised);
        CHECK(e == ftcore::SetPieceEvent::Reached);
        CHECK(minColumn > ftcore::kWaterSwimDepth);
        CHECK(run.time() == doctest::Approx((row.distance - row.radius) / ftcore::kWaterSwimSpeed).epsilon(0.05));
    }
}

TEST_CASE("set pieces: a run's ticks, the pilot, the guide and the water allocate nothing") {
    if (!ftcore_test::allocHookInstalled()) return;
    const ftcore::SetPieceTable table = shippedPieces();
    const ftcore::SetPieceRow& row = *table.find("112", 38, 0);
    const ftcore::SetPieceCourse c = ftcore::setPieceCourse(row, {0.f, 0.f}, 0.f, 0.3f);
    ftcore::SetPieceRun run;
    run.begin(row, c);
    const auto before = ftcore_test::allocStats().count;
    float sink = 0.f;
    for (int i = 0; i < 2000; ++i) {
        const ftcore::Vec2 p{static_cast<float>(i) * 0.2f, 0.1f};
        const ftcore::SetPiecePilot pilot = ftcore::setPiecePilot(row, c, p, 0.3f, 10.f);
        const ftcore::VehicleGuide g = ftcore::setPieceGuide(row, c, p);
        const ftcore::WaterBody w = ftcore::setPieceWater(row, c, (i & 1) != 0);
        if (run.tick({p, true}, 1.f / 60.f) == ftcore::SetPieceEvent::TimedOut) run.restart();
        sink += pilot.steer + g.offset + w.level;
    }
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(std::isfinite(sink));
}
