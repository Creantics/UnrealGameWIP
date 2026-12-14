// ftcore_ringfit: fits each fight's ring in its room's floor (ftcore/RingFit.h), offline, for the places table's ring
// column. The arena fit sees no room walls at a place fight, so a ring a room can't hold is found here.
//
//   ftcore_ringfit --pieces P.csv --fits F.csv [--out O.csv]
//
// P.csv: place,kind,cx,cy,w,d,yaw   one row per piece (m, degrees); kind floor (its union is the floor) or solid (a wall,
//        pillar, run or lining the ring may not cover). Pieces are matched to fits by place.
// F.csv: place,x,y,ring,body        the fight's point (m), the ring it asks (m) and its biggest body radius (m).
// O.csv: place,asked,least,ring,scale,cx,cy,result   result fits, shrunk, moved or no_fit (ring 0). moved: the ring fits
//        only at a centre off the fight's point (cx, cy); the host centres a placed fight on its row's point, so the row's
//        x, y must move there first (then run again).
// Both inputs have a header line. Exit 0 when every fight has a ring at its own point, 1 when any is moved or has none,
// 2 on an error.

#if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "ftcore/RingFit.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

using namespace ftcore;

namespace {

bool readFile(const std::string& path, std::string& out) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[65536];
    std::size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    std::fclose(f);
    return true;
}

std::string_view trimView(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

void splitLine(std::string_view line, std::vector<std::string_view>& cells) {
    cells.clear();
    std::size_t from = 0;
    while (true) {
        const std::size_t to = line.find(',', from);
        cells.push_back(trimView(line.substr(from, to == std::string_view::npos ? std::string_view::npos : to - from)));
        if (to == std::string_view::npos) break;
        from = to + 1;
    }
}

bool num(std::string_view s, double& out) {
    if (s.empty() || s.size() > 63) return false;
    char buf[64];
    s.copy(buf, s.size());
    buf[s.size()] = '\0';
    char* end = nullptr;
    out = std::strtod(buf, &end);
    return end == buf + s.size();
}

// Calls row(cells, lineNumber) for each line after the header; false (with the line said) when one fails.
template <class Row>
bool eachRow(const std::string& text, const char* what, std::size_t columns, Row row) {
    std::vector<std::string_view> cells;
    std::size_t from = 0;
    int line = 0;
    while (from < text.size()) {
        std::size_t to = text.find('\n', from);
        if (to == std::string::npos) to = text.size();
        const std::string_view l = trimView(std::string_view(text).substr(from, to - from));
        from = to + 1;
        ++line;
        if (line == 1 || l.empty()) continue;
        splitLine(l, cells);
        if (cells.size() != columns) {
            std::fprintf(stderr, "ftcore_ringfit: %s line %d: %zu columns, not %zu\n", what, line, cells.size(), columns);
            return false;
        }
        if (!row(cells, line)) return false;
    }
    return true;
}

struct Piece {
    std::string place;
    bool floor = true;
    FitRect rect;
};

struct Ask {
    std::string place;
    double x = 0.0, y = 0.0, ring = 0.0, body = 0.0;
};

} // namespace

int main(int argc, char** argv) {
    std::string piecesPath, fitsPath, outPath;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string_view a = argv[i];
        if (a == "--pieces") piecesPath = argv[i + 1];
        else if (a == "--fits") fitsPath = argv[i + 1];
        else if (a == "--out") outPath = argv[i + 1];
        else {
            std::fprintf(stderr, "ftcore_ringfit: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    if (piecesPath.empty() || fitsPath.empty()) {
        std::fprintf(stderr, "usage: ftcore_ringfit --pieces P.csv --fits F.csv [--out O.csv]\n");
        return 2;
    }
    std::string piecesText, fitsText;
    if (!readFile(piecesPath, piecesText) || !readFile(fitsPath, fitsText)) {
        std::fprintf(stderr, "ftcore_ringfit: can't read %s or %s\n", piecesPath.c_str(), fitsPath.c_str());
        return 2;
    }
    std::vector<Piece> pieces;
    const bool piecesOk = eachRow(piecesText, "pieces", 7, [&pieces](const std::vector<std::string_view>& c, int line) {
        Piece p;
        p.place = std::string(c[0]);
        if (c[1] == "floor") p.floor = true;
        else if (c[1] == "solid") p.floor = false;
        else {
            std::fprintf(stderr, "ftcore_ringfit: pieces line %d: kind %.*s is not floor or solid\n", line, static_cast<int>(c[1].size()), c[1].data());
            return false;
        }
        double w = 0.0, d = 0.0;
        if (!num(c[2], p.rect.cx) || !num(c[3], p.rect.cy) || !num(c[4], w) || !num(c[5], d) || !num(c[6], p.rect.yaw) || !(w > 0.0) || !(d > 0.0)) {
            std::fprintf(stderr, "ftcore_ringfit: pieces line %d: a number is missing or not positive\n", line);
            return false;
        }
        p.rect.hx = w * 0.5;
        p.rect.hy = d * 0.5;
        pieces.push_back(p);
        return true;
    });
    std::vector<Ask> asks;
    const bool fitsOk = eachRow(fitsText, "fits", 5, [&asks](const std::vector<std::string_view>& c, int line) {
        Ask a;
        a.place = std::string(c[0]);
        if (!num(c[1], a.x) || !num(c[2], a.y) || !num(c[3], a.ring) || !num(c[4], a.body) || !(a.ring > 0.0) || a.body < 0.0) {
            std::fprintf(stderr, "ftcore_ringfit: fits line %d: a number is missing or out of range\n", line);
            return false;
        }
        asks.push_back(a);
        return true;
    });
    if (!piecesOk || !fitsOk) return 2;
    std::FILE* out = outPath.empty() ? stdout : std::fopen(outPath.c_str(), "wb");
    if (!out) {
        std::fprintf(stderr, "ftcore_ringfit: can't write %s\n", outPath.c_str());
        return 2;
    }
    std::fprintf(out, "place,asked,least,ring,scale,cx,cy,result\n");
    int fits = 0, shrunk = 0, moved = 0, none = 0;
    std::vector<FitRect> floors, solids;
    for (const Ask& a : asks) {
        floors.clear();
        solids.clear();
        for (const Piece& p : pieces) {
            if (p.place != a.place) continue;
            (p.floor ? floors : solids).push_back(p.rect);
        }
        const RingFit f = fitRingInFootprint(floors, solids, a.x, a.y, a.ring, a.body);
        const bool off = f.result != RingFitResult::NoFit && (std::fabs(f.cx - a.x) > 0.01 || std::fabs(f.cy - a.y) > 0.01);
        std::fprintf(out, "%s,%.2f,%.2f,%.2f,%.3f,%.2f,%.2f,%s\n", a.place.c_str(), a.ring, f.least, f.ring, f.scale, f.cx + 0.0, f.cy + 0.0,
                     off ? "moved" : ringFitResultName(f.result));
        if (off) ++moved;
        else if (f.result == RingFitResult::Fits) ++fits;
        else if (f.result == RingFitResult::Shrunk) ++shrunk;
        else ++none;
        if (floors.empty()) std::fprintf(stderr, "ftcore_ringfit: %s has no floor pieces\n", a.place.c_str());
    }
    if (out != stdout) std::fclose(out);
    std::printf("ftcore_ringfit: %zu fights: %d fit as asked, %d shrunk, %d only at a moved centre, %d with no ring. %s\n", asks.size(), fits, shrunk,
                moved, none, none == 0 && moved == 0 ? "RINGFIT OK" : "RINGFIT FAIL");
    return none == 0 && moved == 0 ? 0 : 1;
}
