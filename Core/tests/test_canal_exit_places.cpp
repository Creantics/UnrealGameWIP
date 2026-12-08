// Canal exits on a synthetic bank, and a dump of the exits from an optional road network table.

#include "ftcore/MassingDress.h"
#include "ftcore/MassingPlan.h"
#include "ftcore/Roads.h"
#include "ftcore/WaterBodies.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <numbers>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

using namespace ftcore;

namespace {

constexpr double kTread = 0.28;
constexpr double kTolerance = 1e-8;

// The STEP solids are emitted from the top down, in the same order as their exits.
std::span<const RoadSolid> takeFlight(const RoadCanal& canal, const RoadWaterExit& exit, bool alongY,
                                      std::span<const RoadSolid>& remaining) {
    std::string prefix = canal.id + "-STEP-";
    if (prefix.size() > 63) prefix.resize(63); // Roads.cpp:3550-3554 formats into a 64-byte buffer.
    const auto isTread = [&](const RoadSolid& piece) {
        return piece.box.row == canal.id && piece.box.kind == "canal_steps" && piece.box.id.starts_with(prefix);
    };
    while (!remaining.empty() && !isTread(remaining.front())) remaining = remaining.subspan(1);

    // gap0 is 0.2 m before the run, the foot is 0.4 m after it, and the shelf replaces the last tread.
    const double first = (alongY ? exit.gapY0 : exit.gapX0) + 0.2 + 0.5 * kTread;
    const double last = (alongY ? exit.footY : exit.footX) - 0.4 - 1.5 * kTread;
    std::size_t count = 0;
    for (const RoadSolid& piece : remaining) {
        const double center = first + kTread * static_cast<double>(count);
        const double actual = alongY ? piece.box.cy : piece.box.cx;
        if (center > last + kTolerance || !isTread(piece) || std::abs(actual - center) > kTolerance) break;
        ++count;
    }
    REQUIRE(count > 0);
    REQUIRE(std::abs(first + kTread * static_cast<double>(count - 1) - last) <= kTolerance);
    const auto flight = remaining.first(count);
    remaining = remaining.subspan(count);
    return flight;
}

bool readFile(const char* path, std::string& bytes) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    char buffer[8192];
    while (file.read(buffer, sizeof buffer)) bytes.append(buffer, sizeof buffer);
    bytes.append(buffer, static_cast<std::size_t>(file.gcount()));
    return file.eof() && !file.bad();
}

template <typename Number>
bool parseNumber(std::string_view token, Number& value) {
    constexpr std::string_view spaces = " \t\r\n";
    const auto first = token.find_first_not_of(spaces);
    if (first == std::string_view::npos) return false;
    token = token.substr(first, token.find_last_not_of(spaces) - first + 1);
    if (token.front() == '+') {
        token.remove_prefix(1);
        if (token.empty() || token.front() == '-') return false;
    }
    const char* const end = token.data() + token.size();
    const auto parsed = std::from_chars(token.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

bool parseGrid(std::string_view text, MassingGround& ground) {
    std::array<std::string_view, 5> tokens{};
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const auto comma = text.find(',');
        if ((comma == std::string_view::npos) != (i + 1 == tokens.size())) return false;
        tokens[i] = text.substr(0, comma);
        if (comma != std::string_view::npos) text.remove_prefix(comma + 1);
    }
    return parseNumber(tokens[0], ground.samplesX) && parseNumber(tokens[1], ground.samplesY) &&
           parseNumber(tokens[2], ground.spacing) && parseNumber(tokens[3], ground.originX) &&
           parseNumber(tokens[4], ground.originY) &&
           ground.samplesX > 0 && ground.samplesY > 0 && std::isfinite(ground.spacing) && ground.spacing > 0.0 &&
           std::isfinite(ground.originX) && std::isfinite(ground.originY);
}

// The highest top of a colliding box-shaped solid whose plan holds (x, y), by Roads.cpp's own slab and top rules
// (slabHas, topAt); "none" when no such solid stands there.
std::string highestSolidTop(const RoadBuild& build, double x, double y) {
    double best = -std::numeric_limits<double>::infinity();
    const RoadSolid* who = nullptr;
    for (const RoadSolid& solid : build.solids) {
        if (!solid.collide || solid.shape != RoadShape::Cube) continue;
        const MassingFoot foot = massingBoxFoot(solid.box);
        const double turn = foot.rot * std::numbers::pi / 180.0;
        const double dx = x - foot.x, dy = y - foot.y;
        const double u = dx * std::cos(turn) + dy * std::sin(turn), w = -dx * std::sin(turn) + dy * std::cos(turn);
        if (std::abs(u) >= foot.hx || std::abs(w) >= foot.hy) continue;
        const MassingBox& box = solid.box;
        const double top = box.sloped && box.sx > 0.0 ? box.slopeFrom + (box.slopeTo - box.slopeFrom) * (u / box.sx + 0.5)
                                                       : box.z1 + box.riseU * u + box.riseW * w;
        if (top > best) {
            best = top;
            who = &solid;
        }
    }
    if (who == nullptr) return "none";
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(15) << best << " (" << who->box.id << ", " << who->box.kind << ')';
    return text.str();
}

std::string envText(const char* name) {
    std::string value;
#ifdef _MSC_VER
    char* raw = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&raw, &length, name) == 0 && raw != nullptr) value = raw;
    std::free(raw);
#else
    if (const char* raw = std::getenv(name)) value = raw;
#endif
    return value;
}

} // namespace

TEST_CASE("canal exits: places on a made-up canal") {
    const std::array<std::uint16_t, 9> heights{32960, 32960, 32960, 32960, 32960, 32960, 32960, 32960, 32960};
    const MassingGround ground{heights.data(), 3, 3, 30.0, -5.0, -5.0};

    RoadCanal canal;
    canal.id = "TEST-CANAL";
    canal.x1 = 45.0;
    canal.y1 = 10.0;
    canal.floorZ = 0.0;
    canal.waterZ = 0.75;
    canal.exitEvery = 15.0;
    canal.bridgeAt = 22.0;
    canal.lip = false;

    for (const bool openings : {false, true}) {
        canal.openings = openings;
        CAPTURE(openings);
        RoadBuild build;
        roadCanalBuild(canal, ground, build);
        REQUIRE(build.waters.size() == 1);
        const RoadWater& water = build.waters.front();
        const double bankZ = massingGroundAt(ground.grid, ground.samplesX, ground.samplesY, ground.spacing,
                                             ground.originX, ground.originY, 0.0, 0.0);
        std::array<std::size_t, 2> wallCounts{};
        std::span<const RoadSolid> remaining{build.solids};

        for (const RoadWaterExit& exit : build.exits) {
            CAPTURE(exit.id);
            REQUIRE(exit.outX == 0.0);
            REQUIRE(std::abs(exit.outY) == 1.0);
            const std::size_t side = exit.outY > 0.0 ? 1u : 0u;
            const std::size_t slot = wallCounts[side]++;
            const bool steps = exit.kind == RoadExitKind::Steps;
            // Roads.cpp:3731-3738, 3752-3758, 3829-3831. Alternate scheduled exits, then append flights.
            CHECK(steps == (slot >= 3 || (slot + side) % 2u != 0u));

            const double gapStart = exit.gapX0;
            const double exitCenter = steps ? (gapStart + 0.2 + exit.footX - 0.4) * 0.5 : exit.footX;
            if (slot < 3) {
                // Roads.cpp:3732-3735. Scheduled exit centers shift to 3.5 m from the bridge when closer.
                CHECK(std::abs(exitCenter - canal.bridgeAt) >= 3.5 - kTolerance);
            } else {
                const double landingLo = canal.bridgeAt - 0.5 * kQuayBridgeWide;
                const double landingHi = canal.bridgeAt + 0.5 * kQuayBridgeWide;
                // Roads.cpp:3776-3777, 3824-3828. An added flight's gap-to-foot span clears the landing by 0.5 m.
                CHECK((exit.footX < landingLo - 0.5 || gapStart > landingHi + 0.5));
            }

            // Roads.cpp:3596-3597, 3619-3626, 3683-3685, 3698-3699, 3710-3711. Each foot is over the water rectangle.
            CHECK((std::abs(exit.footX - water.cx) < 0.5 * water.sx &&
                   std::abs(exit.footY - water.cy) < 0.5 * water.sy));
            // Roads.cpp:3619-3626, 3710-3711. Foot elevation is the water surface paired with the foot's plan point.
            CHECK(water.z == doctest::Approx(canal.waterZ));
            // Roads.cpp:3684-3685, 3699-3700, 3712-3713. The standing point reaches beyond the outside of its bank.
            CHECK((exit.topX > canal.x0 && exit.topX < canal.x1 &&
                   (side == 0 ? exit.topY <= canal.y0 : exit.topY >= canal.y1)));
            // Roads.cpp:3463-3472, 3568-3570, 3665. The bank height comes from the flat height grid here.
            CHECK(exit.topZ == doctest::Approx(bankZ));

            if (!steps) continue;
            const auto flight = takeFlight(canal, exit, water.alongY, remaining);
            // Roads.cpp:3646-3647, 3703-3706. The fixture has 9 risers and the shelf replaces the last tread.
            CHECK(flight.size() == 8);
            double upper = exit.topZ;
            const double rise = (bankZ - canal.floorZ) / 9.0;
            for (const RoadSolid& piece : flight) {
                // Roads.cpp:3646-3647, 3668-3670, 3704-3706. Each tread drops one even riser from the preceding top.
                CHECK(upper - piece.box.z1 == doctest::Approx(rise));
                // Roads.cpp:3646-3647, 3670, 3705-3706. Each riser stays within the 0.18 m limit.
                CHECK(upper - piece.box.z1 <= 0.18 + kTolerance);
                // Roads.cpp:3655-3659, 3670, 3705. Along-wall size is the tread depth for this x-running canal.
                CHECK(piece.box.sx == doctest::Approx(kTread));
                // Roads.cpp:3645, 3655-3659, 3705. Across-wall size is the selected flight width.
                CHECK(piece.box.sy == doctest::Approx(openings ? kCanalOpeningWide : 0.9));
                upper = piece.box.z1;
            }
            // Roads.cpp:3609-3611, 3668-3670, 3703-3706. The last riser lands on the shelf at floorZ.
            CHECK(upper - canal.floorZ == doctest::Approx(rise));
            // Roads.cpp:3646-3647, 3703-3706. The final riser to the shelf also stays within the limit.
            CHECK(upper - canal.floorZ <= 0.18 + kTolerance);
        }

        // Roads.cpp:3581, 3721-3738, 3758-3784, 3817-3839. Three scheduled exits per wall, plus two low-wall flights.
        CHECK(wallCounts[0] == (openings ? 5u : 3u));
        // Roads.cpp:3581, 3721-3738, 3758-3784. The high wall's two scheduled flights already cover it.
        CHECK(wallCounts[1] == 3u);
        if (openings) {
            // Roads.cpp:3752-3759, 3849-3877. Coverage takes the farthest point from its own bank's nearest flight gap.
            CHECK(roadCanalOpeningWorst(canal, build) <= kCanalOpeningReach + kTolerance);
        }
        MESSAGE((openings ? "openings on\n" : "openings off\n") << roadExitCsv(build.exits));
    }
}

TEST_CASE("canal exits: an end wall's ladder climbs to that end's own bank") {
    // Water 18 m wide between the walls, so each end wall gets a ladder. The long banks stand 3.0 m high. Past the
    // low end the ground is 0.5 m, under the water's surface + 0.3: no ladder there. Past the high end it is 5.0 m,
    // over both long banks: that ladder's top is 5.0, not the long banks' 3.0. Both ways along.
    constexpr double kSpacing = 0.25, kOrigin = -5.0, kLength = 60.0, kAcross = 20.0;
    constexpr double kLongBank = 3.0, kLowEnd = 0.5, kHighEnd = 5.0;
    constexpr std::size_t kAlong = 281, kSide = 121; // -5 to 65 and -5 to 25, every 0.25 m
    const auto encode = [](double z) { return static_cast<std::uint16_t>(32768.0 + z * 128.0); };
    for (const bool alongY : {false, true}) {
        CAPTURE(alongY);
        const std::size_t samplesX = alongY ? kSide : kAlong, samplesY = alongY ? kAlong : kSide;
        std::vector<std::uint16_t> heights(samplesX * samplesY);
        for (std::size_t r = 0; r < samplesY; ++r) {
            for (std::size_t c = 0; c < samplesX; ++c) {
                const double along = kOrigin + kSpacing * static_cast<double>(alongY ? r : c);
                const double z = along < -0.1 ? kLowEnd : (along > kLength + 0.1 ? kHighEnd : kLongBank);
                heights[r * samplesX + c] = encode(z);
            }
        }
        const MassingGround ground{heights.data(), samplesX, samplesY, kSpacing, kOrigin, kOrigin};
        RoadCanal canal;
        canal.id = "TEST-WIDE";
        canal.x1 = alongY ? kAcross : kLength;
        canal.y1 = alongY ? kLength : kAcross;
        canal.floorZ = 0.0;
        canal.waterZ = 0.75;
        canal.exitEvery = 20.0;
        RoadBuild build;
        roadCanalBuild(canal, ground, build);

        std::size_t lowEnd = 0, highEnd = 0;
        std::array<std::size_t, 2> longWalls{};
        for (const RoadWaterExit& exit : build.exits) {
            CAPTURE(exit.id);
            const double outAlong = alongY ? exit.outY : exit.outX, outAcross = alongY ? exit.outX : exit.outY;
            if (outAlong != 0.0) {
                REQUIRE(outAcross == 0.0);
                CHECK(exit.kind == RoadExitKind::Ladder);
                if (outAlong < 0.0) {
                    ++lowEnd;
                } else {
                    ++highEnd;
                    // The top is the high end's own ground, and the lead stands past the end wall over it.
                    CHECK(exit.topZ == doctest::Approx(kHighEnd));
                    CHECK((alongY ? exit.topY : exit.topX) > kLength);
                    CHECK((alongY ? exit.topX : exit.topY) == doctest::Approx(0.5 * kAcross));
                }
            } else {
                ++longWalls[outAcross > 0.0 ? 1u : 0u];
                // The long walls' ways out keep their own bank.
                CHECK(exit.topZ == doctest::Approx(kLongBank));
            }
        }
        CHECK(lowEnd == 0u);
        CHECK(highEnd == 1u);
        // 58 m of bank between the end walls at a way out every 20 m: three on each long wall, as before.
        CHECK(longWalls[0] == 3u);
        CHECK(longWalls[1] == 3u);
    }
}

TEST_CASE("canal exits: print the places of a road network table") {
    const std::string roadsPath = envText("FTCORE_CANAL_EXITS_ROADS");
    if (roadsPath.empty()) {
        MESSAGE("Skipped canal exit dump because FTCORE_CANAL_EXITS_ROADS is unset or empty.");
        return;
    }
    std::string csv;
    REQUIRE_MESSAGE(readFile(roadsPath.c_str(), csv), "Could not read the road network table " << roadsPath);
    std::vector<RoadNetStreet> streets;
    std::vector<RoadCanal> canals;
    std::string error;
    REQUIRE_MESSAGE(importRoadNet(csv, streets, &error, &canals), error);

    std::vector<std::uint16_t> heights;
    MassingGround ground;
    const std::string fieldPath = envText("FTCORE_CANAL_EXITS_FIELD");
    if (fieldPath.empty()) {
        MESSAGE("No FTCORE_CANAL_EXITS_FIELD supplied. Using flat ground at 0 m.");
    } else {
        const std::string gridText = envText("FTCORE_CANAL_EXITS_GRID");
        REQUIRE_MESSAGE((!gridText.empty() && parseGrid(gridText, ground)),
                        "FTCORE_CANAL_EXITS_GRID must contain samplesX,samplesY,spacing,originX,originY.");
        REQUIRE(ground.samplesX <= std::numeric_limits<std::size_t>::max() / ground.samplesY);
        const std::size_t count = ground.samplesX * ground.samplesY;
        std::string bytes;
        REQUIRE_MESSAGE(readFile(fieldPath.c_str(), bytes), "Could not read the height field " << fieldPath);
        REQUIRE_MESSAGE((bytes.size() % 2 == 0 && bytes.size() / 2 == count),
                        "Height field must contain exactly samplesX * samplesY little-endian uint16 samples.");
        heights.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const unsigned int lo = static_cast<unsigned char>(bytes[2 * i]);
            const unsigned int hi = static_cast<unsigned char>(bytes[2 * i + 1]);
            heights[i] = static_cast<std::uint16_t>(lo | (hi << 8));
        }
        ground.grid = heights.data();
    }

    for (const bool openings : {false, true}) {
        RoadBuild build;
        roadNetBuild(streets, ground, build);
        std::ostringstream output;
        output.imbue(std::locale::classic());
        output << std::setprecision(15) << (openings ? "openings on\n" : "openings off\n");
        for (RoadCanal& canal : canals) {
            canal.lip = false;
            canal.openings = openings;
            roadCanalBuild(canal, ground, build);
            const RoadCanalSection section = roadCanalSection(canal);
            output << "canal " << canal.id << " rectangle=(" << canal.x0 << ',' << canal.y0 << ")-("
                   << canal.x1 << ',' << canal.y1 << ") floorZ=" << canal.floorZ << " waterZ=" << canal.waterZ
                   << " exitEvery=" << canal.exitEvery << " bridgeAt=" << canal.bridgeAt
                   << " depth=" << section.depth << " shelf=" << section.shelf << " batter=" << section.batter
                   << " deep=" << section.deep << " lip=" << section.lip << '\n';
        }
        output << roadExitCsv(build.exits);

        std::span<const RoadSolid> remaining{build.solids};
        for (const RoadWaterExit& exit : build.exits) {
            CAPTURE(exit.id);
            const auto canal = std::find_if(canals.begin(), canals.end(),
                                            [&](const RoadCanal& row) { return row.id == exit.canal; });
            const auto water = std::find_if(build.waters.begin(), build.waters.end(),
                                            [&](const RoadWater& surface) { return surface.id == exit.canal; });
            REQUIRE(canal != canals.end());
            REQUIRE(water != build.waters.end());
            if (exit.kind == RoadExitKind::Steps) {
                const auto flight = takeFlight(*canal, exit, water->alongY, remaining);
                const double lowest = flight.back().box.z1;
                output << "steps " << exit.id << " topZ=" << exit.topZ << " risers=" << flight.size() + 1
                       << " riserHeight=" << exit.topZ - flight.front().box.z1 << " lowestTreadTop=" << lowest
                       << " waterOverLowestTread=" << canal->waterZ - lowest
                       << " waterOverShelf=" << canal->waterZ - canal->floorZ << '\n';
            } else {
                const Vec2 foot{static_cast<float>(exit.footX), static_cast<float>(exit.footY)};
                const double bed = waterBodyFromCanal(*water).bedAt(foot);
                output << "ladder " << exit.id << " topZ=" << exit.topZ
                       << " waterOverFloorAtFoot=" << canal->waterZ - bed << '\n';
            }
            // What the lead stands on: the highest solid top and the ground under the top point, and under the
            // landing 0.6 m farther out (where the rescue sets the lead down).
            const auto groundAt = [&](double x, double y) {
                return ground.grid == nullptr ? 0.0
                                              : massingGroundAt(ground.grid, ground.samplesX, ground.samplesY,
                                                                ground.spacing, ground.originX, ground.originY, x, y);
            };
            const double landX = exit.topX + 0.6 * exit.outX, landY = exit.topY + 0.6 * exit.outY;
            output << "under " << exit.id << " top=(" << exit.topX << ',' << exit.topY
                   << ") solid=" << highestSolidTop(build, exit.topX, exit.topY)
                   << " ground=" << groundAt(exit.topX, exit.topY) << " landing=(" << landX << ',' << landY
                   << ") solid=" << highestSolidTop(build, landX, landY) << " ground=" << groundAt(landX, landY)
                   << '\n';
        }
        for (const RoadCanal& canal : canals)
            output << "canal " << canal.id << " roadCanalOpeningWorst=" << roadCanalOpeningWorst(canal, build) << '\n';
        std::cout << output.str();
    }
}
