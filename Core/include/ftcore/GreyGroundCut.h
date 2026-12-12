#pragma once

// GreyGroundCut: the ground lowered under the grey build's carved rooms (GreyRoom.h), so the ground the build lays as its
// Landscape doesn't stand inside a room's clear volume. Header-only, plain C++20, no exceptions; allocates (build time
// only).
//
// The ground is a height field as MassingPlan.h reads it: 16-bit samples (massingHeightFromValue: 1/128 m a step),
// south-west first, rows running north, `spacing` apart from (originX, originY) in the plan frame. Rooms are placed on the
// field as it was (a street+ floor reads the ground at its centre), and the cut is made after: a field the cut has changed
// is never read back for a room's floor.
//
// A sample goes down to the room's floor less `margin`, rounded down to a whole step, and never up: the new sample is the
// lower of the old one and the cut. Ground already under the floor (a door's sill on the street) doesn't move. Where two
// rooms reach one sample, the lower floor wins, whatever their order. Cutting a cut field again changes nothing.
//
// The Landscape built from the field can't step in less than one spacing, while a room's wall is kGreyRoomWall thick, so
// wherever the ground outside stands over the floor the slope between the two lies on one side of the wall or the other.
// GreyCutReach picks the side:
// - Inside: the samples within the room's clear footprint go down, nothing else. Nothing outside moves, but the cells that
//   cross a wall still slope up to the ground outside: a wedge of ground up to one spacing wide may stay in the room.
// - Cells: every corner of every cell that overlaps the clear footprint goes down. No ground is left in the clear volume
//   (every point of such a cell lies between its corners), but the slope then lies outside the walls: the ground there
//   drops by as much as the room was buried, up to one spacing out and a further cell of slope.
// - CellsInHost: as Cells, but a sample moves only when all four cells round it lie within the footprint of the room's own
//   host (its box, as the plan names it): a sample on a host's face, or within a spacing of it, would tilt the cell outside.
//   So no ground outside the host moves, anywhere. Where a wall stands within a spacing of the host's face, the slope stays
//   in the room, up to two spacings in from that face; elsewhere the room is clear. It needs the boxes the rooms were built
//   on; a room whose host isn't among them cuts nothing.
// Only carved rooms are cut; shells, refused rooms and skipped rows cut nothing.

#include "ftcore/GreyRoom.h"
#include "ftcore/MassingPlan.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ftcore {

inline constexpr double kGreyGroundCutMargin = 0.05; // m under the floor; over kMassingSharedTop, so no top reads as shared
inline constexpr double kGreyGroundCutEps = 1e-6;    // m, a footprint only touching a cell's edge doesn't overlap it

enum class GreyCutReach : std::uint8_t { Inside, Cells, CellsInHost };

// One plan's share: the samples its cut would lower from the field as given, and the most it would lower one (m). A
// sample two rooms reach counts for each.
struct GreyGroundCutRoom {
    std::size_t samples = 0;
    double deepest = 0.0;
};

struct GreyGroundCuts {
    std::vector<std::uint16_t> grid;      // the field after the cut, the input's size and order
    std::vector<GreyGroundCutRoom> rooms; // one per plan, in plan order
    std::size_t samples = 0;              // samples lowered, each once
    double deepest = 0.0;                 // the most any sample went down (m)
    int roomsCut = 0;                     // carved rooms that lowered at least one sample
};

namespace greycut_detail {

// The 16-bit sample for a height, rounded down (the sample's height is at most h), clamped to the format's range.
inline std::uint16_t valueAtOrUnder(double h) {
    const double v = std::floor(h * 128.0 + 32768.0);
    if (!(v > 0.0)) return 0; // NaN reads as 0 too
    if (v >= 65535.0) return 65535;
    return static_cast<std::uint16_t>(v);
}

// The index range [lo, hi] of samples along one axis whose coordinate origin + i * spacing lies in [a, b], clamped to
// [0, n - 1]; false when none does.
inline bool sampleRange(double a, double b, double origin, double spacing, std::size_t n, std::size_t& lo, std::size_t& hi) {
    if (n == 0) return false;
    const double fa = std::ceil((a - origin) / spacing - kGreyGroundCutEps);
    const double fb = std::floor((b - origin) / spacing + kGreyGroundCutEps);
    const double last = static_cast<double>(n - 1);
    if (fb < 0.0 || fa > last || fa > fb) return false;
    lo = static_cast<std::size_t>(std::max(0.0, fa));
    hi = static_cast<std::size_t>(std::min(last, fb));
    return true;
}

} // namespace greycut_detail

// Lowers the field under every carved room of `built` (see above) into out.grid; out.rooms gets one entry per plan. `boxes`
// are the boxes the rooms were built on (their hosts), read by CellsInHost only. A field with no samples, a spacing that
// isn't positive and finite, a margin that is negative or not finite, CellsInHost with no boxes: out.grid is the input
// unchanged, nothing counted, false. Otherwise true, whether or not a sample moved. Same input, same output.
inline bool greyGroundCut(const GreyRooms& built, const std::vector<MassingBox>* boxes, const std::uint16_t* grid, std::size_t samplesX,
                          std::size_t samplesY, double spacing, double originX, double originY, GreyCutReach reach, double margin,
                          GreyGroundCuts& out) {
    out = GreyGroundCuts{};
    const std::size_t count = samplesX * samplesY;
    if (grid != nullptr) out.grid.assign(grid, grid + count);
    out.rooms.resize(built.plans.size());
    if (grid == nullptr || count == 0 || !(spacing > 0.0) || !std::isfinite(spacing) || !(margin >= 0.0) || !std::isfinite(margin) ||
        (reach == GreyCutReach::CellsInHost && boxes == nullptr))
        return false;

    std::vector<std::uint16_t>& cut = out.grid;
    std::vector<bool> corners; // Cells: the samples one room's cells reach, over its window
    for (std::size_t r = 0; r < built.plans.size(); ++r) {
        const GreyRoomPlan& p = built.plans[r];
        if (p.fate != GreyRoomFate::Carved) continue;
        const double hu = p.size[0] * 0.5, hw = p.size[1] * 0.5;
        if (!(hu > 0.0) || !(hw > 0.0)) continue;
        const bool inHost = reach == GreyCutReach::CellsInHost;
        if (inHost && p.host >= boxes->size()) continue;
        const MassingBox* host = inHost ? &(*boxes)[p.host] : nullptr;
        const double hc = host ? std::cos(host->rot * greyroom_detail::kDeg) : 1.0, hs = host ? std::sin(host->rot * greyroom_detail::kDeg) : 0.0;
        const std::uint16_t target = greycut_detail::valueAtOrUnder(p.floor - margin);
        const double c = std::cos(p.rot * greyroom_detail::kDeg), s = std::sin(p.rot * greyroom_detail::kDeg);
        const double ac = std::fabs(c), as = std::fabs(s);
        // The footprint's bounds in the plan; Cells reaches a further spacing round them (a cell's far corners).
        const double ex = ac * hu + as * hw, ey = as * hu + ac * hw;
        const double grow = reach == GreyCutReach::Inside ? 0.0 : spacing;
        std::size_t i0 = 0, i1 = 0, j0 = 0, j1 = 0;
        if (!greycut_detail::sampleRange(p.cx - ex - grow, p.cx + ex + grow, originX, spacing, samplesX, i0, i1) ||
            !greycut_detail::sampleRange(p.cy - ey - grow, p.cy + ey + grow, originY, spacing, samplesY, j0, j1))
            continue;
        GreyGroundCutRoom& share = out.rooms[r];
        const auto lower = [&](std::size_t i, std::size_t j) {
            const std::size_t at = j * samplesX + i;
            if (host != nullptr) {
                // The four cells round the sample: their outer corners, a spacing off each way, all within the host.
                for (int k = 0; k < 4; ++k) {
                    const double hx = originX + (static_cast<double>(i) + (k & 1 ? 1.0 : -1.0)) * spacing - host->cx;
                    const double hy = originY + (static_cast<double>(j) + (k & 2 ? 1.0 : -1.0)) * spacing - host->cy;
                    if (std::fabs(hx * hc + hy * hs) > host->sx * 0.5 + kGreyGroundCutEps ||
                        std::fabs(-hx * hs + hy * hc) > host->sy * 0.5 + kGreyGroundCutEps)
                        return;
                }
            }
            if (target >= grid[at]) return;
            const double drop = (static_cast<double>(grid[at]) - static_cast<double>(target)) / 128.0;
            share.samples += 1;
            share.deepest = std::max(share.deepest, drop);
            if (target < cut[at]) cut[at] = target;
        };
        if (reach == GreyCutReach::Inside) {
            for (std::size_t j = j0; j <= j1; ++j)
                for (std::size_t i = i0; i <= i1; ++i) {
                    const double dx = originX + static_cast<double>(i) * spacing - p.cx;
                    const double dy = originY + static_cast<double>(j) * spacing - p.cy;
                    const double u = dx * c + dy * s, w = -dx * s + dy * c;
                    if (std::fabs(u) <= hu + kGreyGroundCutEps && std::fabs(w) <= hw + kGreyGroundCutEps) lower(i, j);
                }
        } else {
            // A cell (i, j) spans samples i..i+1 and j..j+1. It overlaps the footprint when neither the plan's axes nor
            // the room's own separate them (a touch along an edge is no overlap).
            // Each sample is a corner of up to four cells: marked first, lowered once.
            const double half = spacing * 0.5, reachUW = half * (ac + as);
            const std::size_t wide = i1 - i0 + 1;
            corners.assign(wide * (j1 - j0 + 1), false);
            for (std::size_t j = j0; j < j1; ++j)
                for (std::size_t i = i0; i < i1; ++i) {
                    const double dx = originX + (static_cast<double>(i) + 0.5) * spacing - p.cx;
                    const double dy = originY + (static_cast<double>(j) + 0.5) * spacing - p.cy;
                    if (std::fabs(dx) >= half + ex - kGreyGroundCutEps || std::fabs(dy) >= half + ey - kGreyGroundCutEps) continue;
                    const double u = dx * c + dy * s, w = -dx * s + dy * c;
                    if (std::fabs(u) >= hu + reachUW - kGreyGroundCutEps || std::fabs(w) >= hw + reachUW - kGreyGroundCutEps) continue;
                    const std::size_t at = (j - j0) * wide + (i - i0);
                    corners[at] = corners[at + 1] = corners[at + wide] = corners[at + wide + 1] = true;
                }
            for (std::size_t j = j0; j <= j1; ++j)
                for (std::size_t i = i0; i <= i1; ++i)
                    if (corners[(j - j0) * wide + (i - i0)]) lower(i, j);
        }
        if (share.samples > 0) out.roomsCut += 1;
    }
    for (std::size_t at = 0; at < count; ++at)
        if (cut[at] < grid[at]) {
            out.samples += 1;
            out.deepest = std::max(out.deepest, (static_cast<double>(grid[at]) - static_cast<double>(cut[at])) / 128.0);
        }
    return true;
}

} // namespace ftcore
