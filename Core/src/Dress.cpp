#include "ftcore/Dress.h"

#include "ftcore/Json.h"
#include "SeedMix.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <utility>

namespace ftcore {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kPierM = 0.2;        // the least wall beside an opening
constexpr double kGlassM = 0.02;      // the glass and frame piece's own thickness at the face
constexpr double kBandProudM = 0.03;  // a band stands this much prouder than the panels
constexpr double kParapetThickM = 0.2;
constexpr double kEps = 1e-6;
constexpr std::size_t kTouchMax = 32;
constexpr std::uint32_t kSaltDay = 0x9e3779b9u, kSaltLit = 0x85ebca6bu, kSaltUnit = 0xc2b2ae35u,
                        kSaltShutDay = 0x27d4eb2fu, kSaltShutNight = 0x165667b1u, kSaltPlant = 0xd3a2646cu,
                        kSaltTank = 0xfd7046c5u, kSaltSign = 0xb55a4f09u;

bool isSpace(char c) { return c == ' ' || c == '\t'; }

bool sameFacts(const DressFacts& a, const DressFacts& b) {
    const bool ground = (std::isnan(a.groundZ) && std::isnan(b.groundZ)) || a.groundZ == b.groundZ;
    return a.floors == b.floors && a.cls == b.cls && a.shop == b.shop && a.door == b.door && ground;
}

bool parseInt(std::string_view s, int lo, int hi, int& out) {
    if (s.empty() || s.size() > 9) return false;
    int v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    if (v < lo || v > hi) return false;
    out = v;
    return true;
}

// A finite decimal number: optional sign, digits, optional fraction. No allocation.
bool parseReal(std::string_view s, double& out) {
    if (s.empty() || s.size() > 32) return false;
    std::size_t i = 0;
    double sign = 1.0;
    if (s[i] == '-' || s[i] == '+') {
        sign = s[i] == '-' ? -1.0 : 1.0;
        ++i;
    }
    double v = 0.0;
    bool digits = false;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        v = v * 10.0 + (s[i] - '0');
        digits = true;
        ++i;
    }
    if (i < s.size() && s[i] == '.') {
        ++i;
        double scale = 0.1;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            v += (s[i] - '0') * scale;
            scale *= 0.1;
            digits = true;
            ++i;
        }
    }
    if (!digits || i != s.size()) return false;
    out = sign * v;
    return std::isfinite(out);
}

bool validClass(std::string_view s) {
    if (s.empty() || s.size() >= kDressClassChars) return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

std::uint32_t hash32(std::uint32_t seed, std::uint32_t salt) { return detail::mixSeed(seed ^ salt); }

double unit01(std::uint32_t seed, std::uint32_t salt) { return hash32(seed, salt) / 4294967296.0; }

// A bijection of [0, n) from the seed, with no regular stride: three invertible rounds on the b-bit words (b the
// fewest bits that hold n - 1: a multiply by an odd key plus a key, then an xor with the word shifted right), walked
// round until the word falls under n (a permutation of [0, 2^b) restricted to [0, n) by cycle-walking stays a
// permutation). No allocation.
struct Shuffle {
    std::uint32_t n = 1, mask = 0, shift = 1;
    std::array<std::uint32_t, 3> mul{}, add{};
    Shuffle(std::uint32_t count, std::uint32_t seed, std::uint32_t salt) {
        n = count == 0 ? 1 : count;
        int bits = 0;
        while (bits < 32 && (std::uint64_t{1} << bits) < n) ++bits;
        mask = bits >= 32 ? 0xffffffffu : static_cast<std::uint32_t>((std::uint64_t{1} << bits) - 1);
        shift = static_cast<std::uint32_t>(std::max(1, (bits + 1) / 2));
        for (std::uint32_t r = 0; r < 3; ++r) {
            mul[r] = hash32(seed, salt + 0x632be5abu * (r + 1)) | 1u;
            add[r] = hash32(seed, salt ^ (0x5bd1e995u * (r + 1)));
        }
    }
    std::uint32_t round(std::uint32_t x) const {
        for (std::size_t r = 0; r < 3; ++r) {
            x = (x * mul[r] + add[r]) & mask;
            x ^= x >> shift;
        }
        return x;
    }
    std::uint32_t operator()(std::uint32_t i) const {
        if (n <= 1) return 0;
        std::uint32_t x = round(i);
        while (x >= n) x = round(x);
        return x;
    }
};

// The three counts of n by largest remainder of the shares (ties to the earlier). Then, among the states with a share
// over 0, at least 2 show from 2 windows and all show from 6 (each one taken from the state with the most); a state
// whose share is 0 never shows.
std::array<std::uint32_t, 3> quota3(const std::array<double, 3>& shares, std::uint32_t n) {
    std::array<std::uint32_t, 3> c{};
    std::array<double, 3> rem{};
    std::uint32_t used = 0;
    for (int i = 0; i < 3; ++i) {
        const double x = shares[i] * n;
        c[i] = static_cast<std::uint32_t>(std::floor(x + 1e-9));
        rem[i] = x - c[i];
        used += c[i];
    }
    while (used < n) {
        int best = 0;
        for (int i = 1; i < 3; ++i)
            if (rem[i] > rem[best] + 1e-12) best = i;
        ++c[best];
        rem[best] = -1.0;
        ++used;
    }
    while (used > n) { // shares summing a hair over 1
        int best = 0;
        for (int i = 1; i < 3; ++i)
            if (c[i] > c[best]) best = i;
        --c[best];
        --used;
    }
    int nonZero = 0;
    for (int i = 0; i < 3; ++i) {
        if (shares[i] > 0.0) {
            ++nonZero;
        } else if (c[i] > 0) { // a zero share wins: hand any count on to the largest share
            int most = 0;
            for (int j = 1; j < 3; ++j)
                if (shares[j] > shares[most]) most = j;
            c[most] += c[i];
            c[i] = 0;
        }
    }
    const int want = std::min(nonZero, n >= 6 ? 3 : (n >= 2 ? 2 : 1));
    for (;;) {
        int shown = 0;
        for (int i = 0; i < 3; ++i) shown += c[i] > 0 ? 1 : 0;
        if (shown >= want) break;
        int give = -1;
        for (int i = 0; i < 3; ++i)
            if (c[i] == 0 && shares[i] > 0.0 && (give < 0 || shares[i] > shares[give])) give = i;
        int most = 0;
        for (int j = 1; j < 3; ++j)
            if (c[j] > c[most]) most = j;
        if (give < 0 || c[most] < 2) break;
        --c[most];
        ++c[give];
    }
    return c;
}

// The count of n a share deals with the block's carry: share n plus the carry, rounded down, the rest carried on, so a
// run of boxes dealt in order meets the share to within one over the whole run. No allocation.
std::uint32_t dealOf(double share, std::uint32_t n, double& carry) {
    if (n == 0) return 0;
    const double x = share * n + carry;
    const double q = std::clamp(std::floor(x), 0.0, static_cast<double>(n));
    carry = std::clamp(x - q, 0.0, 0.999999);
    return static_cast<std::uint32_t>(q);
}

double classBay(const DressRules& rules, const DressFacts& facts) {
    const DressClassRule* r = rules.classRule(facts.clsName());
    return r && r->bayM > 0.0 ? r->bayM : rules.defaultBayM;
}

// The window sill on storey k of a span: sillM over its floor, lifted on a party band to clear the neighbour's roof by
// 0.1 m.
double sillZ(const DressSpan& s, const DressStoreys& st, const DressRules& rules, int k) {
    const double z = st.bottom(k) + rules.sillM;
    return s.party ? std::max(z, s.zFrom + 0.1) : z;
}

// Breaks up lines of one state on a face's grid of window states (rows x cols, row-major): while a row or a column
// holds one state (in a grid of at least 2 x 2), one of its cells trades states with a cell of another state outside
// it, chosen so that no row or column it touches turns uniform. Each trade leaves one uniform line fewer, so it ends;
// it stops early when no such trade exists (a face with one state only). The counts of each state are kept.
// No allocation.
void breakLines(std::uint8_t* g, int rows, int cols) {
    if (rows < 2 || cols < 2) return;
    auto at = [&](int r, int c) -> std::uint8_t& { return g[r * cols + c]; };
    auto rowOne = [&](int r) {
        for (int c = 1; c < cols; ++c)
            if (at(r, c) != at(r, 0)) return false;
        return true;
    };
    auto colOne = [&](int c) {
        for (int r = 1; r < rows; ++r)
            if (at(r, c) != at(0, c)) return false;
        return true;
    };
    for (int guard = 0; guard < rows * cols; ++guard) {
        int lineRow = -1, lineCol = -1;
        for (int r = 0; r < rows && lineRow < 0; ++r)
            if (rowOne(r)) lineRow = r;
        if (lineRow < 0)
            for (int c = 0; c < cols && lineCol < 0; ++c)
                if (colOne(c)) lineCol = c;
        if (lineRow < 0 && lineCol < 0) return;
        bool traded = false;
        const int cells = lineRow >= 0 ? cols : rows;
        for (int i = 0; i < cells && !traded; ++i) {
            const int r = lineRow >= 0 ? lineRow : i, c = lineRow >= 0 ? i : lineCol;
            for (int r2 = 0; r2 < rows && !traded; ++r2) {
                for (int c2 = 0; c2 < cols && !traded; ++c2) {
                    if ((lineRow >= 0 && r2 == lineRow) || (lineCol >= 0 && c2 == lineCol)) continue;
                    if (at(r2, c2) == at(r, c)) continue;
                    std::swap(at(r, c), at(r2, c2));
                    if (rowOne(r) || rowOne(r2) || colOne(c) || colOne(c2)) {
                        std::swap(at(r, c), at(r2, c2));
                    } else {
                        traded = true;
                    }
                }
            }
        }
        if (!traded) return;
    }
}

// The grid breakLines works on: faces of up to kGridMax windows are evened out; a bigger one keeps its shuffle.
constexpr int kGridMax = 4096;

// The range a storey's height must lie in for its box to be dressed (dressStoreys): at least the window with its sill
// and 0.2 m over; at most twice storeyM (or the shop storey, if that is taller).
double storeyLeast(const DressRules& rules) { return rules.sillM + rules.windowHM + 0.2; }
double storeyMost(const DressRules& rules) { return std::max(2.0 * rules.storeyM, rules.shopStoreyM); }

// How a span is cut: the storeys wholly in it and its bays.
struct SpanCut {
    int first = 0, last = -1; // storeys, inclusive; last < first: none
    int bays = 1;
    double bayW = 0.0;
    bool ground = false;      // it starts at the ground (storey 0 is in it and it is not a party band)
    int storeys() const { return last >= first ? last - first + 1 : 0; }
};

SpanCut cutSpan(const DressSpan& s, const DressStoreys& st, const DressRules& rules, const DressFacts& facts) {
    SpanCut c;
    // A span from the ground takes the storeys wholly in it. A party band takes each storey whose window, its sill
    // lifted to clear the neighbour's roof (sillZ), still fits under the storey's top with 0.2 m over; its wall starts
    // at that roof. dressFrontage keeps a band only when it is tall enough for that on its top storey.
    const double eps = 0.01;
    c.first = st.n;
    c.last = -1;
    for (int k = 0; k < st.n; ++k) {
        const bool in = s.party ? (st.top(k) <= s.zTo + eps && sillZ(s, st, rules, k) + rules.windowHM + 0.2 <= st.top(k) + eps)
                                : (st.bottom(k) >= s.zFrom - eps && st.top(k) <= s.zTo + eps);
        if (in) {
            c.first = std::min(c.first, k);
            c.last = std::max(c.last, k);
        }
    }
    const double len = s.u1 - s.u0;
    const double bay = len < rules.shortFaceM ? rules.shortBayM : classBay(rules, facts);
    c.bays = std::max(1, static_cast<int>(std::lround(len / bay)));
    c.bayW = len / c.bays;
    c.ground = !s.party && c.first == 0 && c.last >= 0;
    return c;
}

// The box's frame point of a face position: along u, out from the face by `out`.
void faceToBox(const MassingBox& box, DressSide side, double u, double out, double& x, double& y) {
    switch (side) {
    case DressSide::NegX: x = -box.sx / 2 - out; y = u - box.sy / 2; break;
    case DressSide::PosX: x = box.sx / 2 + out; y = u - box.sy / 2; break;
    case DressSide::NegY: x = u - box.sx / 2; y = -box.sy / 2 - out; break;
    case DressSide::PosY: x = u - box.sx / 2; y = box.sy / 2 + out; break;
    }
}

bool xSide(DressSide side) { return side == DressSide::NegX || side == DressSide::PosX; }

DressPiece facePiece(const MassingBox& box, DressSide side, DressKind kind, std::uint16_t span, int storey, int bay,
                     double u0, double u1, double z0, double z1, double out0, double out1) {
    DressPiece p;
    p.kind = kind;
    p.span = span;
    p.storey = static_cast<std::int16_t>(storey);
    p.bay = static_cast<std::int16_t>(bay);
    double x = 0.0, y = 0.0;
    faceToBox(box, side, (u0 + u1) / 2, (out0 + out1) / 2, x, y);
    p.cx = static_cast<float>(x);
    p.cy = static_cast<float>(y);
    p.cz = static_cast<float>((z0 + z1) / 2);
    const double along = (u1 - u0) / 2, across = (out1 - out0) / 2;
    p.hx = static_cast<float>(xSide(side) ? across : along);
    p.hy = static_cast<float>(xSide(side) ? along : across);
    p.hz = static_cast<float>((z1 - z0) / 2);
    return p;
}

// Everything dressBox lays for one box, through `emit` (a counter or the out vector).
struct Dresser {
    const MassingBox& box;
    const DressFacts& facts;
    const std::vector<DressSpan>& spans;
    const DressRules& rules;
    std::uint32_t seed;
    DressStoreys st;
    int longestGround = -1;
    bool walkways = false;
    int signs = 0;

    Dresser(const MassingBox& b, const DressFacts& f, const std::vector<DressSpan>& s, const DressRules& r, std::uint32_t sd)
        : box(b), facts(f), spans(s), rules(r), seed(sd), st(dressStoreys(b, f, r)) {
        double best = -1.0;
        for (std::size_t i = 0; i < spans.size(); ++i) {
            const SpanCut c = cutSpan(spans[i], st, rules, facts);
            const double len = spans[i].u1 - spans[i].u0;
            if (c.ground && len > best + kEps) {
                best = len;
                longestGround = static_cast<int>(i);
            }
        }
        const DressClassRule* cr = rules.classRule(facts.clsName());
        walkways = cr && cr->walkways && st.n >= rules.walkwayMinFloors && facts.shop != 1 && st.n >= 2;
        signs = facts.shop == 1 ? (cr ? cr->signsPerShop : 1) : 0;
    }

    // The counts the quotas are dealt over.
    struct Counts {
        std::array<std::uint32_t, 4> sideWindows{};
        std::uint32_t windows = 0, shops = 0;
    };
    Counts count() const {
        Counts n;
        for (std::size_t i = 0; i < spans.size(); ++i) {
            const SpanCut c = cutSpan(spans[i], st, rules, facts);
            if (c.storeys() == 0) continue;
            const int upper = c.storeys() - (c.ground ? 1 : 0);
            const std::uint32_t w = static_cast<std::uint32_t>(upper * c.bays);
            n.sideWindows[static_cast<int>(spans[i].side)] += w;
            n.windows += w;
            const bool deep = c.ground && facts.door == 1 && static_cast<int>(i) == longestGround;
            if (c.ground && facts.shop == 1) n.shops += static_cast<std::uint32_t>(c.bays - (deep ? 1 : 0));
        }
        return n;
    }

    template <class Emit>
    void panels(Emit& emit, DressSide side, std::uint16_t span, int storey, int bay, double ua, double ub, double za,
                double zb, double oa, double ob, double oz0, double oz1, double depth) const {
        auto put = [&](double u0, double u1, double z0, double z1) {
            if (u1 - u0 < 0.01 || z1 - z0 < 0.01) return;
            const double foot = st.groundZ + rules.plinthM;
            if (rules.plinthM > 0.0 && z0 <= st.groundZ + kEps && z1 > foot + 0.01) {
                emit(facePiece(box, side, DressKind::Plinth, span, storey, bay, u0, u1, z0, foot, 0.0, depth));
                emit(facePiece(box, side, DressKind::WallPanel, span, storey, bay, u0, u1, foot, z1, 0.0, depth));
            } else {
                const DressKind k = (rules.plinthM > 0.0 && z0 <= st.groundZ + kEps) ? DressKind::Plinth : DressKind::WallPanel;
                emit(facePiece(box, side, k, span, storey, bay, u0, u1, z0, z1, 0.0, depth));
            }
        };
        put(ua, oa, za, zb);
        put(ob, ub, za, zb);
        put(oa, ob, za, oz0);
        put(oa, ob, oz1, zb);
    }

    // The upper windows' width on a span's bays.
    double windowW(const SpanCut& c) const {
        return std::min(c.bayW < 2.5 ? rules.narrowWindowWM : rules.windowWM, std::max(0.0, c.bayW - 2 * kPierM));
    }

    template <class Emit>
    void run(Emit& emit, DressCarry& carry) const {
        const Counts n = count();
        const Shuffle litShuffle(n.windows, seed, kSaltLit), unitShuffle(n.windows, seed, kSaltUnit);
        const std::uint32_t lit = dealOf(rules.nightLitShare, n.windows, carry.lit), units = dealOf(rules.unitShare, n.windows, carry.unit);
        const Shuffle shutDay(n.shops, seed, kSaltShutDay), shutNight(n.shops, seed, kSaltShutNight);
        const std::uint32_t open = dealOf(rules.shutterDayOpen, n.shops, carry.shutDay),
                            openLit = dealOf(rules.shutterNightOpenLit, n.shops, carry.shutNight);
        std::array<std::uint32_t, 4> sideIndex{};
        std::uint32_t boxIndex = 0, shopIndex = 0;
        const double reveal = rules.revealM;
        // A span's window states, row-major over its window storeys and its bays, evened out by breakLines.
        std::array<std::uint8_t, kGridMax> litGrid{}, dayGrid{}, unitGrid{};
        for (std::size_t si = 0; si < spans.size(); ++si) {
            const DressSpan& s = spans[si];
            const std::uint16_t span = static_cast<std::uint16_t>(si);
            const SpanCut c = cutSpan(s, st, rules, facts);
            if (c.storeys() == 0) continue;
            const int side = static_cast<int>(s.side);
            const Shuffle dayShuffle(n.sideWindows[side], seed ^ static_cast<std::uint32_t>(side * 7919), kSaltDay);
            const std::array<std::uint32_t, 3> day = quota3(rules.dayStates, n.sideWindows[side]);
            const bool deep = c.ground && facts.door == 1 && static_cast<int>(si) == longestGround;
            const int firstRow = c.first + (c.ground ? 1 : 0), rows = c.last - firstRow + 1, cols = c.bays;
            const bool grid = rows > 0 && rows * cols <= kGridMax;
            const std::uint32_t sideStart = sideIndex[side], boxStart = boxIndex;
            // The states of window i (row-major) on this span: from the grid when it was evened out, else as shuffled.
            auto dayOf = [&](std::uint32_t i) {
                const std::uint32_t di = dayShuffle(sideStart + i);
                return static_cast<std::uint8_t>(di < day[0] ? 0 : (di < day[0] + day[1] ? 1 : 2));
            };
            auto litOf = [&](std::uint32_t i) { return static_cast<std::uint8_t>(litShuffle(boxStart + i) < lit ? 1 : 0); };
            auto unitOf = [&](std::uint32_t i) { return static_cast<std::uint8_t>(unitShuffle(boxStart + i) < units ? 1 : 0); };
            if (rows > 0) {
                const std::uint32_t cells = static_cast<std::uint32_t>(rows * cols);
                sideIndex[side] += cells;
                boxIndex += cells;
                if (grid) {
                    for (std::uint32_t i = 0; i < cells; ++i) {
                        dayGrid[i] = dayOf(i);
                        litGrid[i] = litOf(i);
                        unitGrid[i] = unitOf(i);
                    }
                    breakLines(dayGrid.data(), rows, cols);
                    breakLines(litGrid.data(), rows, cols);
                }
            }
            for (int k = c.first; k <= c.last; ++k) {
                const double za = std::max(st.bottom(k), s.zFrom), zb = st.top(k), h = st.top(k) - st.bottom(k);
                for (int b = 0; b < c.bays; ++b) {
                    const double ua = s.u0 + b * c.bayW, ub = ua + c.bayW, mid = (ua + ub) / 2;
                    const double room = std::max(0.0, c.bayW - 2 * kPierM);
                    if (k == 0 && c.ground) {
                        if (deep && b == c.bays / 2) {
                            const double w = std::min(rules.deepDoorWM, room), top = za + std::min(rules.deepDoorHM, h - 0.2);
                            DressPiece p = facePiece(box, s.side, DressKind::DeepDoor, span, k, b, mid - w / 2, mid + w / 2, za, top, 0.0, kGlassM);
                            p.depth = static_cast<float>(rules.deepDoorDepthM);
                            emit(p);
                            panels(emit, s.side, span, k, b, ua, ub, za, zb, mid - w / 2, mid + w / 2, za, top, rules.deepDoorDepthM);
                        } else if (facts.shop == 1) {
                            const double box_ = rules.shutterBoxM;
                            const double glass = std::min(rules.shopGlassM, h - box_ - 0.05);
                            DressPiece p = facePiece(box, s.side, DressKind::ShopFront, span, k, b, ua + kPierM, ub - kPierM, za, za + glass, 0.0, kGlassM);
                            p.depth = static_cast<float>(reveal);
                            emit(p);
                            DressPiece sh = facePiece(box, s.side, DressKind::Shutter, span, k, b, ua + kPierM, ub - kPierM, za + glass, za + glass + box_, reveal, reveal + box_ / 2);
                            const std::uint32_t i = shopIndex++;
                            sh.state = static_cast<std::uint8_t>((shutDay(i) < open ? 1 : 0) | (shutNight(i) < openLit ? 2 : 0));
                            emit(sh);
                            panels(emit, s.side, span, k, b, ua, ub, za, zb, ua + kPierM, ub - kPierM, za, za + glass, reveal);
                        } else if (b == c.bays / 2) {
                            const double w = std::min(rules.doorWM, room), top = za + std::min(rules.doorHM, h - 0.2);
                            DressPiece p = facePiece(box, s.side, DressKind::Door, span, k, b, mid - w / 2, mid + w / 2, za, top, 0.0, kGlassM);
                            p.depth = static_cast<float>(reveal);
                            emit(p);
                            panels(emit, s.side, span, k, b, ua, ub, za, zb, mid - w / 2, mid + w / 2, za, top, reveal);
                        } else {
                            const double w = std::min(rules.highWindowWM, room);
                            const double z0 = za + std::min(rules.highWindowSillM, h - rules.highWindowHM - 0.2);
                            const double z1 = z0 + rules.highWindowHM;
                            DressPiece p = facePiece(box, s.side, DressKind::HighWindow, span, k, b, mid - w / 2, mid + w / 2, z0, z1, 0.0, kGlassM);
                            p.depth = static_cast<float>(reveal);
                            emit(p);
                            panels(emit, s.side, span, k, b, ua, ub, za, zb, mid - w / 2, mid + w / 2, z0, z1, reveal);
                        }
                        continue;
                    }
                    // dressStoreys' range keeps every storey tall enough for the window; cutSpan keeps a party band's.
                    const double w = windowW(c);
                    const double z0 = sillZ(s, st, rules, k), z1 = z0 + rules.windowHM;
                    DressPiece p = facePiece(box, s.side, DressKind::Window, span, k, b, mid - w / 2, mid + w / 2, z0, z1, 0.0, kGlassM);
                    p.depth = static_cast<float>(reveal);
                    const std::uint32_t wi = static_cast<std::uint32_t>((k - firstRow) * cols + b);
                    const std::uint8_t dayState = grid ? dayGrid[wi] : dayOf(wi);
                    const bool litOn = grid ? litGrid[wi] != 0 : litOf(wi) != 0;
                    const bool unitOn = grid ? unitGrid[wi] != 0 : unitOf(wi) != 0;
                    p.state = static_cast<std::uint8_t>(dayState | (litOn ? 4 : 0));
                    emit(p);
                    panels(emit, s.side, span, k, b, ua, ub, za, zb, mid - w / 2, mid + w / 2, z0, z1, reveal);
                    if (unitOn && rules.unitSizeM[0] <= w + 2 * kPierM) {
                        const double uz1 = z0 - 0.15, uz0 = uz1 - rules.unitSizeM[2];
                        if (uz0 > za + 0.05)
                            emit(facePiece(box, s.side, DressKind::Unit, span, k, b, mid - rules.unitSizeM[0] / 2, mid + rules.unitSizeM[0] / 2,
                                           uz0, uz1, reveal, reveal + rules.unitSizeM[1]));
                    }
                }
                if (k > c.first && rules.bandM > 0.0)
                    emit(facePiece(box, s.side, DressKind::Band, span, -1, -1, s.u0, s.u1, za - rules.bandM / 2, za + rules.bandM / 2, 0.0, reveal + kBandProudM));
            }
            if (c.ground && walkways && static_cast<int>(si) == longestGround) {
                for (int k = std::max(1, c.first); k <= c.last; ++k) {
                    const double line = st.bottom(k);
                    emit(facePiece(box, s.side, DressKind::WalkwaySlab, span, -1, -1, s.u0, s.u1, line - 0.2, line, reveal, reveal + rules.walkwayDepthM));
                    emit(facePiece(box, s.side, DressKind::WalkwayRail, span, -1, -1, s.u0, s.u1, line, line + rules.walkwayRailM,
                                   reveal + rules.walkwayDepthM - 0.05, reveal + rules.walkwayDepthM));
                }
            }
            if (c.ground && signs > 0 && static_cast<int>(si) == longestGround && rules.signFromStorey - 1 < st.n) {
                const double foot = st.bottom(rules.signFromStorey - 1) + 0.3;
                const double tall = rules.signMinHM + unit01(seed, kSaltSign) * (rules.signMaxHM - rules.signMinHM);
                const double top = std::min(foot + tall, box.z1 - 0.1);
                if (top - foot >= rules.signMinHM * 0.5) {
                    // A sign stands on the wall between two bays' openings (at the span's first and last bay lines),
                    // or, on a span of one bay, beside the opening at each end; narrowed to leave 0.05 m each side, and
                    // left out under 0.2 m wide. The widest opening it passes sets the wall: the windows, and on the
                    // ground storey the shop fronts, door or high windows.
                    double opening = windowW(c);
                    if (foot < st.top(0) && c.ground) {
                        const double room = std::max(0.0, c.bayW - 2 * kPierM);
                        opening = std::max(opening, facts.shop == 1 ? room : std::min(std::max(rules.doorWM, rules.highWindowWM), room));
                        if (facts.door == 1) opening = std::max(opening, std::min(rules.deepDoorWM, room));
                    }
                    const double wall = c.bays >= 2 ? c.bayW - opening : (c.bayW - opening) / 2;
                    const double sw = std::min(rules.signWM, wall - 0.1);
                    if (sw >= 0.2) {
                        double at[2] = {0.0, 0.0};
                        int nAt = 0;
                        if (c.bays >= 2) {
                            at[nAt++] = s.u0 + c.bayW;
                            if (c.bays >= 3) at[nAt++] = s.u0 + (c.bays - 1) * c.bayW;
                        } else {
                            at[nAt++] = s.u0 + wall / 2;
                            at[nAt++] = s.u1 - wall / 2;
                        }
                        for (int i = 0; i < std::min(signs, nAt); ++i)
                            emit(facePiece(box, s.side, DressKind::Sign, span, -1, -1, at[i] - sw / 2, at[i] + sw / 2, foot, top, reveal, reveal + rules.signDM));
                    }
                }
            }
        }
        roof(emit);
    }

    template <class Emit>
    void roof(Emit& emit) const {
        auto put = [&](DressKind kind, double x0, double x1, double y0, double y1, double z0, double z1) {
            DressPiece p;
            p.kind = kind;
            p.span = kDressRoofSpan;
            p.cx = static_cast<float>((x0 + x1) / 2);
            p.cy = static_cast<float>((y0 + y1) / 2);
            p.cz = static_cast<float>((z0 + z1) / 2);
            p.hx = static_cast<float>((x1 - x0) / 2);
            p.hy = static_cast<float>((y1 - y0) / 2);
            p.hz = static_cast<float>((z1 - z0) / 2);
            emit(p);
        };
        const double hx = box.sx / 2, hy = box.sy / 2, top = box.z1, t = kParapetThickM;
        if (rules.parapetM > 0.0 && box.sx > 2 * t && box.sy > 2 * t) {
            put(DressKind::Parapet, -hx, -hx + t, -hy, hy, top, top + rules.parapetM);
            put(DressKind::Parapet, hx - t, hx, -hy, hy, top, top + rules.parapetM);
            put(DressKind::Parapet, -hx + t, hx - t, -hy, -hy + t, top, top + rules.parapetM);
            put(DressKind::Parapet, -hx + t, hx - t, hy - t, hy, top, top + rules.parapetM);
        }
        // The plant box (2 x 1.6 m) in the +x -y corner and the tank (1.2 m square) in the -x +y corner, each 0.1 m
        // inside the parapet: on a roof 4 m or more each way they stand at least 0.2 m apart.
        if (box.sx >= 4.0 && box.sy >= 4.0) {
            const double in = t + 0.1;
            if (unit01(seed, kSaltPlant) < rules.plantShare)
                put(DressKind::Plant, hx - in - 2.0, hx - in, -hy + in, -hy + in + 1.6, top, top + 1.4);
            if (unit01(seed, kSaltTank) < rules.tankShare)
                put(DressKind::Tank, -hx + in, -hx + in + 1.2, hy - in - 1.2, hy - in, top, top + 1.8);
        }
    }
};

// ---- the rules reader ----

bool noteKey(std::string_view key) { return key == "about" || (!key.empty() && key[0] == '_'); }

struct Reader {
    std::string* error;
    std::string where;

    bool fail(const std::string& what) {
        if (error) *error = where.empty() ? what : where + ": " + what;
        return false;
    }
    bool num(JsonValue v, std::string_view key, double lo, double hi, double& out) {
        if (!v.isNumber() || !std::isfinite(v.number())) return fail("expected a number for " + std::string(key));
        const double x = v.number();
        if (x < lo || x > hi)
            return fail("expected " + std::string(key) + " in " + std::to_string(lo) + ".." + std::to_string(hi) + ", got " + std::string(v.raw()));
        out = x;
        return true;
    }
    bool integer(JsonValue v, std::string_view key, int lo, int hi, int& out) {
        if (!v.isInteger()) return fail("expected an integer for " + std::string(key));
        const std::int64_t x = v.integer();
        if (x < lo || x > hi) return fail("expected " + std::string(key) + " in " + std::to_string(lo) + ".." + std::to_string(hi));
        out = static_cast<int>(x);
        return true;
    }
    bool object(JsonValue v, std::string_view key) {
        if (!v.isObject()) return fail("expected an object for " + std::string(key));
        return true;
    }
};

struct NumKey {
    std::string_view key;
    double* to;
    double lo, hi;
};

// Reads an object of number keys; refuses an unknown key.
bool readNums(Reader& r, JsonValue obj, std::string_view name, const NumKey* keys, std::size_t n) {
    if (!r.object(obj, name)) return false;
    for (std::uint32_t i = 0; i < obj.size(); ++i) {
        const std::string_view k = obj.key(i);
        if (noteKey(k)) continue;
        bool found = false;
        for (std::size_t j = 0; j < n; ++j) {
            if (keys[j].key == k) {
                if (!r.num(obj.value(i), std::string(name) + "." + std::string(k), keys[j].lo, keys[j].hi, *keys[j].to)) return false;
                found = true;
                break;
            }
        }
        if (!found) return r.fail("unknown key " + std::string(name) + "." + std::string(k));
    }
    return true;
}

} // namespace

std::string_view DressFacts::clsName() const {
    std::size_t n = 0;
    while (n < cls.size() && cls[n] != '\0') ++n;
    return std::string_view(cls.data(), n);
}

bool dressFactSet(DressFacts& facts, std::string_view key, std::string_view value, bool overwrite) {
    if (key == "floors") {
        int v = 0;
        if (!parseInt(value, 1, 200, v)) return false;
        if (facts.floors < 0 || overwrite) facts.floors = v;
        return true;
    }
    if (key == "class" || key == "cls") {
        if (!validClass(value)) return false;
        if (facts.cls[0] == '\0' || overwrite) {
            facts.cls.fill('\0');
            std::memcpy(facts.cls.data(), value.data(), value.size());
        }
        return true;
    }
    if (key == "shop" || key == "door") {
        int v = 0;
        if (!parseInt(value, 0, 1, v)) return false;
        int& to = key == "shop" ? facts.shop : facts.door;
        if (to < 0 || overwrite) to = v;
        return true;
    }
    if (key == "ground" || key == "ground_z") {
        double v = 0.0;
        if (!parseReal(value, v)) return false;
        if (std::isnan(facts.groundZ) || overwrite) facts.groundZ = v;
        return true;
    }
    return false;
}

int parseDressNote(std::string_view note, DressFacts& facts) {
    int set = 0;
    std::size_t i = 0;
    while (i < note.size()) {
        while (i < note.size() && isSpace(note[i])) ++i;
        std::size_t j = i;
        while (j < note.size() && !isSpace(note[j])) ++j;
        const std::string_view tok = note.substr(i, j - i);
        i = j;
        const std::size_t eq = tok.find('=');
        if (eq == std::string_view::npos || eq == 0) continue;
        const DressFacts before = facts;
        if (dressFactSet(facts, tok.substr(0, eq), tok.substr(eq + 1), false) && !sameFacts(before, facts)) ++set;
    }
    return set;
}

std::string_view dressKindName(DressKind kind) {
    switch (kind) {
    case DressKind::WallPanel: return "WallPanel";
    case DressKind::Plinth: return "Plinth";
    case DressKind::Band: return "Band";
    case DressKind::Window: return "Window";
    case DressKind::ShopFront: return "ShopFront";
    case DressKind::Shutter: return "Shutter";
    case DressKind::Door: return "Door";
    case DressKind::HighWindow: return "HighWindow";
    case DressKind::DeepDoor: return "DeepDoor";
    case DressKind::WalkwaySlab: return "WalkwaySlab";
    case DressKind::WalkwayRail: return "WalkwayRail";
    case DressKind::Unit: return "Unit";
    case DressKind::Sign: return "Sign";
    case DressKind::Parapet: return "Parapet";
    case DressKind::Plant: return "Plant";
    case DressKind::Tank: return "Tank";
    case DressKind::Count: break;
    }
    return "";
}

const DressClassRule* DressRules::classRule(std::string_view name) const {
    if (name.empty()) return nullptr;
    for (const DressClassRule& c : classes)
        if (c.name == name) return &c;
    return nullptr;
}

bool parseDressRules(std::string_view json, DressRules& out, std::string* error) {
    JsonDocument doc;
    std::string jsonError;
    if (!doc.parse(json, &jsonError)) {
        if (error) *error = "bad JSON: " + jsonError;
        return false;
    }
    const JsonValue root = doc.root();
    Reader r{error, ""};
    if (!root.isObject()) return r.fail("expected an object");
    DressRules d; // from the defaults, never from what `out` held
    for (std::uint32_t i = 0; i < root.size(); ++i) {
        const std::string_view k = root.key(i);
        const JsonValue v = root.value(i);
        if (noteKey(k)) continue;
        if (k == "version") {
            if (!v.isInteger() || v.integer() != 1) return r.fail("expected version 1");
        } else if (k == "storeyM") {
            if (!r.num(v, k, 2.7, 4.0, d.storeyM)) return false;
        } else if (k == "shopStoreyM") {
            if (!r.num(v, k, 2.7, 4.5, d.shopStoreyM)) return false;
        } else if (k == "parapetM") {
            if (!r.num(v, k, 0.0, 2.0, d.parapetM)) return false;
        } else if (k == "plinthM") {
            if (!r.num(v, k, 0.0, 2.0, d.plinthM)) return false;
        } else if (k == "bandM") {
            if (!r.num(v, k, 0.0, 0.5, d.bandM)) return false;
        } else if (k == "nightLitShare") {
            if (!r.num(v, k, 0.0, 1.0, d.nightLitShare)) return false;
        } else if (k == "partyGapM") {
            if (!r.num(v, k, 0.0, 2.0, d.partyGapM)) return false;
        } else if (k == "wall") {
            if (!v.isString()) return r.fail("expected a string for wall");
            d.wall = std::string(v.string());
        } else if (k == "bays") {
            const NumKey keys[] = {{"defaultM", &d.defaultBayM, 1.5, 6.0}, {"shortFaceM", &d.shortFaceM, 0.0, 20.0}, {"shortM", &d.shortBayM, 1.5, 6.0}};
            if (!readNums(r, v, k, keys, std::size(keys))) return false;
        } else if (k == "window") {
            const NumKey keys[] = {{"wM", &d.windowWM, 0.3, 3.0}, {"hM", &d.windowHM, 0.3, 3.0}, {"sillM", &d.sillM, 0.0, 2.0},
                                   {"narrowWM", &d.narrowWindowWM, 0.3, 3.0}, {"revealM", &d.revealM, 0.05, 1.0}};
            if (!readNums(r, v, k, keys, std::size(keys))) return false;
        } else if (k == "dayStates") {
            const NumKey keys[] = {{"clear", &d.dayStates[0], 0.0, 1.0}, {"blind", &d.dayStates[1], 0.0, 1.0}, {"curtain", &d.dayStates[2], 0.0, 1.0}};
            if (!readNums(r, v, k, keys, std::size(keys))) return false;
        } else if (k == "shop") {
            const NumKey keys[] = {{"glassM", &d.shopGlassM, 1.0, 4.0}, {"shutterBoxM", &d.shutterBoxM, 0.1, 1.0},
                                   {"shutterDayOpen", &d.shutterDayOpen, 0.0, 1.0}, {"shutterNightOpenLit", &d.shutterNightOpenLit, 0.0, 1.0}};
            if (!readNums(r, v, k, keys, std::size(keys))) return false;
        } else if (k == "door") {
            const NumKey keys[] = {{"wM", &d.doorWM, 0.6, 3.0}, {"hM", &d.doorHM, 1.8, 3.0}};
            if (!readNums(r, v, k, keys, std::size(keys))) return false;
        } else if (k == "highWindow") {
            const NumKey keys[] = {{"wM", &d.highWindowWM, 0.3, 2.0}, {"hM", &d.highWindowHM, 0.3, 2.0}, {"sillM", &d.highWindowSillM, 0.5, 3.0}};
            if (!readNums(r, v, k, keys, std::size(keys))) return false;
        } else if (k == "deepDoor") {
            const NumKey keys[] = {{"wM", &d.deepDoorWM, 0.6, 4.0}, {"hM", &d.deepDoorHM, 1.8, 4.0}, {"depthM", &d.deepDoorDepthM, 0.05, 1.5}};
            if (!readNums(r, v, k, keys, std::size(keys))) return false;
        } else if (k == "walkway") {
            if (!r.object(v, k)) return false;
            for (std::uint32_t j = 0; j < v.size(); ++j) {
                const std::string_view wk = v.key(j);
                if (noteKey(wk)) continue;
                if (wk == "minFloors") {
                    if (!r.integer(v.value(j), "walkway.minFloors", 1, 60, d.walkwayMinFloors)) return false;
                } else if (wk == "depthM") {
                    if (!r.num(v.value(j), "walkway.depthM", 0.5, 3.0, d.walkwayDepthM)) return false;
                } else if (wk == "railM") {
                    if (!r.num(v.value(j), "walkway.railM", 0.5, 1.5, d.walkwayRailM)) return false;
                } else {
                    return r.fail("unknown key walkway." + std::string(wk));
                }
            }
        } else if (k == "unit") {
            if (!r.object(v, k)) return false;
            for (std::uint32_t j = 0; j < v.size(); ++j) {
                const std::string_view uk = v.key(j);
                if (noteKey(uk)) continue;
                if (uk == "sizeM") {
                    const JsonValue a = v.value(j);
                    if (!a.isArray() || a.size() != 3) return r.fail("expected unit.sizeM as three numbers");
                    for (std::uint32_t e = 0; e < 3; ++e)
                        if (!r.num(a[e], "unit.sizeM", 0.1, 2.0, d.unitSizeM[e])) return false;
                } else if (uk == "share") {
                    if (!r.num(v.value(j), "unit.share", 0.0, 1.0, d.unitShare)) return false;
                } else {
                    return r.fail("unknown key unit." + std::string(uk));
                }
            }
        } else if (k == "sign") {
            if (!r.object(v, k)) return false;
            for (std::uint32_t j = 0; j < v.size(); ++j) {
                const std::string_view sk = v.key(j);
                if (noteKey(sk)) continue;
                if (sk == "wM") {
                    if (!r.num(v.value(j), "sign.wM", 0.2, 2.0, d.signWM)) return false;
                } else if (sk == "dM") {
                    if (!r.num(v.value(j), "sign.dM", 0.1, 1.0, d.signDM)) return false;
                } else if (sk == "hM") {
                    const JsonValue a = v.value(j);
                    if (!a.isArray() || a.size() != 2) return r.fail("expected sign.hM as [min, max]");
                    if (!r.num(a[0], "sign.hM", 0.5, 8.0, d.signMinHM) || !r.num(a[1], "sign.hM", 0.5, 8.0, d.signMaxHM)) return false;
                } else if (sk == "fromStorey") {
                    if (!r.integer(v.value(j), "sign.fromStorey", 1, 20, d.signFromStorey)) return false;
                } else {
                    return r.fail("unknown key sign." + std::string(sk));
                }
            }
        } else if (k == "roof") {
            const NumKey keys[] = {{"plantShare", &d.plantShare, 0.0, 1.0}, {"tankShare", &d.tankShare, 0.0, 1.0}};
            if (!readNums(r, v, k, keys, std::size(keys))) return false;
        } else if (k == "classes") {
            if (!r.object(v, k)) return false;
            d.classes.clear();
            for (std::uint32_t j = 0; j < v.size(); ++j) {
                const std::string_view name = v.key(j);
                if (noteKey(name)) continue;
                if (!validClass(name)) return r.fail("expected a class name of 1.." + std::to_string(kDressClassChars - 1) + " letters, digits, '_' or '-'");
                const JsonValue c = v.value(j);
                if (!r.object(c, "classes." + std::string(name))) return false;
                DressClassRule rule;
                rule.name = std::string(name);
                rule.bayM = 0.0; // unset: defaultM, once every key is read
                for (std::uint32_t e = 0; e < c.size(); ++e) {
                    const std::string_view ck = c.key(e);
                    const std::string path = "classes." + std::string(name) + "." + std::string(ck);
                    if (noteKey(ck)) continue;
                    if (ck == "bayM") {
                        if (!r.num(c.value(e), path, 1.5, 6.0, rule.bayM)) return false;
                    } else if (ck == "walkways") {
                        if (!c.value(e).isBool()) return r.fail("expected true or false for " + path);
                        rule.walkways = c.value(e).boolean();
                    } else if (ck == "signsPerShop") {
                        if (!r.integer(c.value(e), path, 0, 2, rule.signsPerShop)) return false;
                    } else if (ck == "wall") {
                        if (!c.value(e).isString()) return r.fail("expected a string for " + path);
                        rule.wall = std::string(c.value(e).string());
                    } else {
                        return r.fail("unknown key " + path);
                    }
                }
                if (d.classRule(rule.name)) return r.fail("class " + rule.name + " given twice");
                d.classes.push_back(std::move(rule));
            }
        } else if (k == "meshByKind") {
            if (!r.object(v, k)) return false;
            for (std::uint32_t j = 0; j < v.size(); ++j) {
                const std::string_view mk = v.key(j);
                if (noteKey(mk)) continue;
                std::size_t kind = kDressKinds;
                for (std::size_t e = 0; e < kDressKinds; ++e)
                    if (dressKindName(static_cast<DressKind>(e)) == mk) kind = e;
                if (kind == kDressKinds) return r.fail("unknown piece kind meshByKind." + std::string(mk));
                if (!v.value(j).isString()) return r.fail("expected a mesh name for meshByKind." + std::string(mk));
                d.meshByKind[kind] = std::string(v.value(j).string());
            }
        } else {
            return r.fail("unknown key " + std::string(k));
        }
    }
    // The sets and fits.
    const double daySum = d.dayStates[0] + d.dayStates[1] + d.dayStates[2];
    if (std::fabs(daySum - 1.0) > 1e-4) return r.fail("expected dayStates to sum to 1, got " + std::to_string(daySum));
    if (d.sillM + d.windowHM + 0.2 > d.storeyM) return r.fail("expected a window (sillM + hM) to fit a storey with 0.2 m over");
    // A bay of 2.5 m or more takes wM, a narrower one narrowWM. A span is cut into bays evenly, so a bay runs down to
    // 2/3 of the bay it is cut from, and a span shorter than its bay is one bay of its own length, never under 2/3 of
    // shortM (dressFrontage leaves shorter spans out). So narrowWM must fit 2/3 of shortM, of defaultM and of every
    // class's bayM.
    if (d.windowWM + 2 * kPierM > 2.5 + kEps) return r.fail("expected window.wM to leave 0.2 m of wall each side on a 2.5 m bay");
    if (d.narrowWindowWM + 2 * kPierM > d.shortBayM * 2.0 / 3.0 + kEps)
        return r.fail("expected window.narrowWM to leave 0.2 m of wall each side on 2/3 of bays.shortM");
    if (d.narrowWindowWM + 2 * kPierM > d.defaultBayM * 2.0 / 3.0 + kEps)
        return r.fail("expected window.narrowWM to leave 0.2 m of wall each side on 2/3 of bays.defaultM");
    for (DressClassRule& c : d.classes) {
        if (c.bayM <= 0.0) c.bayM = d.defaultBayM; // a class with no bayM takes defaultM, wherever "bays" stands
        if (d.narrowWindowWM + 2 * kPierM > c.bayM * 2.0 / 3.0 + kEps)
            return r.fail("expected window.narrowWM to leave 0.2 m of wall each side on 2/3 of classes." + c.name + ".bayM");
    }
    if (d.narrowWindowWM > d.windowWM + kEps) return r.fail("expected window.narrowWM <= window.wM");
    if (d.shopGlassM + d.shutterBoxM + 0.05 > d.shopStoreyM) return r.fail("expected the shop glass and shutter box to fit the shop storey");
    // The ground storey is never lower than the least storey (dressStoreys' range): the door, the high window and the
    // deep doorway must fit it with 0.2 m over. Their widths are clamped to the bay, 0.2 m of wall each side.
    const double least = storeyLeast(d);
    if (d.doorHM + 0.2 > least + kEps) return r.fail("expected door.hM to fit the least storey (window sillM + hM + 0.2) with 0.2 m over");
    if (d.highWindowSillM + d.highWindowHM + 0.2 > least + kEps) return r.fail("expected the high window to fit the least storey (window sillM + hM + 0.2)");
    if (d.deepDoorHM + 0.2 > least + kEps) return r.fail("expected deepDoor.hM to fit the least storey (window sillM + hM + 0.2) with 0.2 m over");
    if (d.signMinHM > d.signMaxHM) return r.fail("expected sign.hM min <= max");
    if (d.deepDoorDepthM < d.revealM) return r.fail("expected deepDoor.depthM >= window.revealM");
    out = std::move(d);
    if (error) error->clear();
    return true;
}

// ---- frontage ----

void dressFrontage(const MassingBox& box, double groundZ, const std::vector<MassingBox>& neighbours, const DressRules& rules,
                   std::vector<DressSpan>& out, std::uint32_t* skewed) {
    struct Touch {
        double a0, a1, top;
    };
    std::array<std::array<Touch, kTouchMax>, 4> touch{};
    std::array<std::size_t, 4> nTouch{};
    const double rot = box.rot * kPi / 180.0, c = std::cos(rot), s = std::sin(rot);
    const double hx = box.sx / 2, hy = box.sy / 2, radius = std::hypot(hx, hy);
    std::uint32_t skew = 0;
    for (const MassingBox& n : neighbours) {
        if (n.id == box.id) continue;
        const double dx = n.cx - box.cx, dy = n.cy - box.cy;
        if (std::hypot(dx, dy) > radius + std::hypot(n.sx / 2, n.sy / 2) + rules.partyGapM) continue;
        const double d = n.rot - box.rot;
        double m = std::fmod(d, 90.0);
        if (m < 0.0) m += 90.0;
        if (std::min(m, 90.0 - m) > 0.5) {
            ++skew;
            continue;
        }
        const long quarter = std::lround(d / 90.0);
        const bool swap = (quarter % 2) != 0;
        const double nhx = (swap ? n.sy : n.sx) / 2, nhy = (swap ? n.sx : n.sy) / 2;
        const double lx = dx * c + dy * s, ly = -dx * s + dy * c;
        auto add = [&](DressSide side, double gap, double a0, double a1) {
            if (gap < -0.05 || gap >= rules.partyGapM || a1 - a0 <= 0.05) return;
            const int i = static_cast<int>(side);
            if (nTouch[i] < kTouchMax) touch[i][nTouch[i]++] = Touch{a0, a1, n.z1};
        };
        add(DressSide::NegX, -hx - (lx + nhx), std::max(-hy, ly - nhy) + hy, std::min(hy, ly + nhy) + hy);
        add(DressSide::PosX, (lx - nhx) - hx, std::max(-hy, ly - nhy) + hy, std::min(hy, ly + nhy) + hy);
        add(DressSide::NegY, -hy - (ly + nhy), std::max(-hx, lx - nhx) + hx, std::min(hx, lx + nhx) + hx);
        add(DressSide::PosY, (ly - nhy) - hy, std::max(-hx, lx - nhx) + hx, std::min(hx, lx + nhx) + hx);
    }
    if (skewed) *skewed = skew;
    // An unset ground (NaN) is the box's z0, as dressStoreys takes it.
    const double ground = std::isnan(groundZ) ? box.z0 : groundZ;
    const double shortest = rules.shortBayM * 2.0 / 3.0;
    for (int side = 0; side < 4; ++side) {
        const double len = side < 2 ? box.sy : box.sx;
        std::array<double, 2 * kTouchMax + 2> cuts{};
        std::size_t nc = 0;
        cuts[nc++] = 0.0;
        cuts[nc++] = len;
        for (std::size_t t = 0; t < nTouch[side]; ++t) {
            cuts[nc++] = std::clamp(touch[side][t].a0, 0.0, len);
            cuts[nc++] = std::clamp(touch[side][t].a1, 0.0, len);
        }
        std::sort(cuts.begin(), cuts.begin() + static_cast<std::ptrdiff_t>(nc));
        bool open = false;
        DressSpan cur;
        auto flush = [&]() {
            if (open && cur.u1 - cur.u0 >= shortest - kEps) out.push_back(cur);
            open = false;
        };
        for (std::size_t i = 0; i + 1 < nc; ++i) {
            const double p = cuts[i], q = cuts[i + 1];
            if (q - p < kEps) continue;
            const double mid = (p + q) / 2;
            double cover = -1e300;
            for (std::size_t t = 0; t < nTouch[side]; ++t)
                if (touch[side][t].a0 < mid && touch[side][t].a1 > mid) cover = std::max(cover, touch[side][t].top);
            DressSpan seg;
            seg.side = static_cast<DressSide>(side);
            seg.u0 = p;
            seg.u1 = q;
            seg.zTo = box.z1;
            bool keep = true;
            if (cover <= ground + 0.01) {
                seg.zFrom = ground;
                seg.party = false;
            } else {
                // A party band is kept when a window clears the neighbour's roof by 0.1 m with 0.2 m over it under
                // the box's top: then its top storey takes one (cutSpan), on any box whose storeys are in range.
                seg.zFrom = cover;
                seg.party = true;
                keep = box.z1 - cover >= rules.windowHM + 0.3 - kEps;
            }
            if (!keep) {
                flush();
                continue;
            }
            if (open && cur.party == seg.party && std::fabs(cur.zFrom - seg.zFrom) < kEps && std::fabs(cur.u1 - seg.u0) < kEps) {
                cur.u1 = seg.u1;
            } else {
                flush();
                cur = seg;
                open = true;
            }
        }
        flush();
    }
}

// ---- pieces ----

DressStoreys dressStoreys(const MassingBox& box, const DressFacts& facts, const DressRules& rules) {
    DressStoreys st;
    st.groundZ = std::isnan(facts.groundZ) ? box.z0 : facts.groundZ;
    const double h = std::max(0.0, box.z1 - st.groundZ);
    const double least = storeyLeast(rules), most = storeyMost(rules);
    if (facts.floors > 0) {
        st.n = facts.floors;
    } else {
        // The height over storeyM rounded, one fewer when that would make the storeys too low.
        st.n = std::max(1, static_cast<int>(std::lround(h / rules.storeyM)));
        if (st.n > 1 && h / st.n < least - kEps) --st.n;
    }
    if (st.n == 1) {
        st.g = h;
        st.u = 0.0;
    } else if (facts.shop == 1 && (h - rules.shopStoreyM) / (st.n - 1) >= least - kEps) {
        st.g = rules.shopStoreyM;
        st.u = (h - st.g) / (st.n - 1);
    } else {
        st.g = h / st.n;
        st.u = st.g;
    }
    const auto inRange = [&](double x) { return x >= least - kEps && x <= most + kEps; };
    st.fits = inRange(st.g) && (st.n == 1 || inRange(st.u));
    return st;
}

std::uint32_t dressSeed(const MassingBox& box) {
    const std::int64_t x = std::llround(box.cx * 100.0), y = std::llround(box.cy * 100.0);
    std::uint32_t h = detail::mixSeed(static_cast<std::uint32_t>(x) ^ 0x2545f491u);
    h = detail::mixSeed(h ^ static_cast<std::uint32_t>(y));
    return h;
}

std::size_t dressPieceBound(const MassingBox& box, const DressFacts& facts, const std::vector<DressSpan>& spans, const DressRules& rules) {
    const DressStoreys st = dressStoreys(box, facts, rules);
    std::size_t n = 6; // roof
    for (const DressSpan& s : spans) {
        const SpanCut c = cutSpan(s, st, rules, facts);
        const std::size_t storeys = static_cast<std::size_t>(c.storeys()), bays = static_cast<std::size_t>(c.bays);
        n += storeys * bays * 11 + storeys * 3 + 4;
    }
    return n;
}

bool dressBox(const MassingBox& box, const DressFacts& facts, const std::vector<DressSpan>& spans, const DressRules& rules,
              std::uint32_t seed, DressCarry& carry, std::vector<DressPiece>& out) {
    const Dresser d(box, facts, spans, rules, seed);
    if (!d.st.fits) return false;
    auto emit = [&out](const DressPiece& p) { out.push_back(p); };
    d.run(emit, carry);
    return true;
}

DressFaceRect dressFaceRect(const MassingBox& box, DressSide side, const DressPiece& p) {
    DressFaceRect r;
    if (xSide(side)) {
        r.u0 = p.cy - p.hy + box.sy / 2;
        r.u1 = p.cy + p.hy + box.sy / 2;
    } else {
        r.u0 = p.cx - p.hx + box.sx / 2;
        r.u1 = p.cx + p.hx + box.sx / 2;
    }
    r.z0 = p.cz - p.hz;
    r.z1 = p.cz + p.hz;
    return r;
}

bool dressBreaksBlank(DressKind kind) {
    switch (kind) {
    case DressKind::Window:
    case DressKind::ShopFront:
    case DressKind::Shutter:
    case DressKind::Door:
    case DressKind::HighWindow:
    case DressKind::DeepDoor:
    case DressKind::WalkwaySlab:
    case DressKind::Sign:
        return true;
    default:
        return false;
    }
}

namespace {

// The longest gap in [lo, hi] not covered by the intervals.
double longestGap(std::vector<std::pair<double, double>>& iv, double lo, double hi) {
    std::sort(iv.begin(), iv.end());
    double at = lo, best = 0.0;
    for (const auto& [a, b] : iv) {
        if (b <= at) continue;
        if (a > at) best = std::max(best, std::min(a, hi) - at);
        at = std::max(at, b);
        if (at >= hi) break;
    }
    if (at < hi) best = std::max(best, hi - at);
    return best;
}

} // namespace

double dressLongestBlankRunM(const MassingBox& box, const DressSpan& s, std::uint16_t span, const std::vector<DressPiece>& pieces) {
    int lowStorey = 1 << 14, highStorey = -1, lowBay = 1 << 14, highBay = -1;
    for (const DressPiece& p : pieces) {
        if (p.span != span) continue;
        if (p.storey >= 0) {
            lowStorey = std::min<int>(lowStorey, p.storey);
            highStorey = std::max<int>(highStorey, p.storey);
        }
        if (p.bay >= 0) {
            lowBay = std::min<int>(lowBay, p.bay);
            highBay = std::max<int>(highBay, p.bay);
        }
    }
    if (highStorey < 0) return std::max(s.u1 - s.u0, s.zTo - s.zFrom);
    const double e = 1e-4;
    double best = 0.0;
    std::vector<std::pair<double, double>> iv;
    for (int k = lowStorey; k <= highStorey; ++k) {
        double z0 = 1e300, z1 = -1e300;
        for (const DressPiece& p : pieces) {
            if (p.span != span || p.storey != k) continue;
            const DressFaceRect r = dressFaceRect(box, s.side, p);
            z0 = std::min(z0, r.z0);
            z1 = std::max(z1, r.z1);
        }
        if (z1 <= z0) continue;
        iv.clear();
        for (const DressPiece& p : pieces) {
            if (p.span != span || !dressBreaksBlank(p.kind)) continue;
            const DressFaceRect r = dressFaceRect(box, s.side, p);
            if (r.z0 < z1 - e && r.z1 > z0 + e) iv.emplace_back(r.u0, r.u1);
        }
        best = std::max(best, longestGap(iv, s.u0, s.u1));
    }
    for (int b = lowBay; b <= highBay; ++b) {
        double u0 = 1e300, u1 = -1e300;
        for (const DressPiece& p : pieces) {
            if (p.span != span || p.bay != b) continue;
            const DressFaceRect r = dressFaceRect(box, s.side, p);
            u0 = std::min(u0, r.u0);
            u1 = std::max(u1, r.u1);
        }
        if (u1 <= u0) continue;
        iv.clear();
        for (const DressPiece& p : pieces) {
            if (p.span != span || !dressBreaksBlank(p.kind)) continue;
            const DressFaceRect r = dressFaceRect(box, s.side, p);
            if (r.u0 < u1 - e && r.u1 > u0 + e) iv.emplace_back(r.z0, r.z1);
        }
        best = std::max(best, longestGap(iv, s.zFrom, s.zTo));
    }
    return best;
}

} // namespace ftcore
