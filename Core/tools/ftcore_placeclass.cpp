// ftcore_placeclass: the places verdict (ftcore/PlaceClass.h) over a places table: each row classed opens (a step opens
// at it), goal_only (no step opens at it, but it is a field step's where-next goal), dead (the steps it covers never open
// at it) or no_step (it covers no step and is no goal), with the count of each step it covers by what the step does with it.
//
//   ftcore_placeclass --places P.csv --steps S.csv [--maps M.csv ...] [--out O.csv]
//
// P.csv: scene,beat,step,map,...   the places table (only its first four columns are read; beat or step empty or -1:
//        the scene's or the beat's row).
// S.csv: scene,beat,step,token,mode,world[,start]   the steps list in play order; token PLAY, CMB, CG, MINI (or field,
//        fight, fight_staged, cg, cg_hop, mini, choice, qte, banter); world the world the step names (empty: none); start
//        1 when the step has a start of its own.
// M.csv: map,world,...   each map's world (a row's world; a map in none of them has none, and a step naming a world
//        never takes its row). --maps may be given more than once (the links' maps table, and the big worlds' maps).
// O.csv: scene,beat,step,map,class,covered,opens,own_start,other_world,ignored,unknown,goals,goals_unsure
// Each input has a header line; '#' lines are comments.
// Exit 0 when every row is opens or goal_only, 1 when any is dead or no_step, 2 on an error.

#if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "ftcore/PlaceClass.h"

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
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '"')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '"')) s.remove_suffix(1);
    return s;
}

// Splits a CSV line; a quoted cell may hold commas.
void splitLine(std::string_view line, std::vector<std::string_view>& cells) {
    cells.clear();
    std::size_t from = 0;
    bool quoted = false;
    for (std::size_t i = 0; i <= line.size(); ++i) {
        if (i < line.size() && line[i] == '"') quoted = !quoted;
        if (i == line.size() || (line[i] == ',' && !quoted)) {
            cells.push_back(trimView(line.substr(from, i - from)));
            from = i + 1;
        }
    }
}

// -1 for an empty cell or -1; false for anything else that is not a whole number.
bool index(std::string_view s, int& out) {
    if (s.empty() || s == "-1") {
        out = -1;
        return true;
    }
    int v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9' || v > 100000) return false;
        v = v * 10 + (c - '0');
    }
    out = v;
    return true;
}

template <class Row>
bool eachRow(const std::string& text, const char* what, std::size_t least, Row row) {
    std::vector<std::string_view> cells;
    std::size_t from = 0;
    int line = 0;
    bool header = false;
    while (from < text.size()) {
        std::size_t to = text.find('\n', from);
        if (to == std::string::npos) to = text.size();
        const std::string_view l = std::string_view(text).substr(from, to - from);
        from = to + 1;
        ++line;
        // A '#' line is a comment; the first other line is the header.
        if (trimView(l).empty() || trimView(l).front() == '#') continue;
        if (!header) {
            header = true;
            continue;
        }
        splitLine(l, cells);
        if (cells.size() < least) {
            std::fprintf(stderr, "ftcore_placeclass: %s line %d: %zu columns, fewer than %zu\n", what, line, cells.size(), least);
            return false;
        }
        if (!row(cells, line)) return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::string placesPath, stepsPath, outPath;
    std::vector<std::string> mapsPaths;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string_view a = argv[i];
        if (a == "--places") placesPath = argv[i + 1];
        else if (a == "--steps") stepsPath = argv[i + 1];
        else if (a == "--maps") mapsPaths.emplace_back(argv[i + 1]);
        else if (a == "--out") outPath = argv[i + 1];
        else {
            std::fprintf(stderr, "ftcore_placeclass: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    if (placesPath.empty() || stepsPath.empty()) {
        std::fprintf(stderr, "usage: ftcore_placeclass --places P.csv --steps S.csv [--maps M.csv] [--out O.csv]\n");
        return 2;
    }
    std::string placesText, stepsText;
    if (!readFile(placesPath, placesText) || !readFile(stepsPath, stepsText)) {
        std::fprintf(stderr, "ftcore_placeclass: can't read %s or %s\n", placesPath.c_str(), stepsPath.c_str());
        return 2;
    }
    std::vector<std::string> mapNames, mapWorlds;
    for (const std::string& path : mapsPaths) {
        std::string mapsText;
        if (!readFile(path, mapsText)) {
            std::fprintf(stderr, "ftcore_placeclass: can't read %s\n", path.c_str());
            return 2;
        }
        if (!eachRow(mapsText, "maps", 2, [&](const std::vector<std::string_view>& c, int) {
                mapNames.emplace_back(c[0]);
                mapWorlds.emplace_back(c[1]);
                return true;
            }))
            return 2;
    }
    std::vector<PlaceRowKey> rows;
    std::vector<std::string> rowMaps;
    if (!eachRow(placesText, "places", 4, [&](const std::vector<std::string_view>& c, int line) {
            PlaceRowKey k;
            k.scene = std::string(c[0]);
            if (k.scene.empty() || !index(c[1], k.beat) || !index(c[2], k.step) || (k.beat < 0 && k.step >= 0)) {
                std::fprintf(stderr, "ftcore_placeclass: places line %d: a bad scene, beat or step\n", line);
                return false;
            }
            k.map = std::string(c[3]);
            rows.push_back(k);
            rowMaps.emplace_back(c[3]);
            return true;
        }))
        return 2;
    std::vector<PlaceStep> steps;
    int unknownKinds = 0;
    if (!eachRow(stepsText, "steps", 6, [&](const std::vector<std::string_view>& c, int line) {
            PlaceStep s;
            s.scene = std::string(c[0]);
            if (!index(c[1], s.beat) || !index(c[2], s.step) || s.beat < 0 || s.step < 0) {
                std::fprintf(stderr, "ftcore_placeclass: steps line %d: a bad beat or step\n", line);
                return false;
            }
            s.kind = placeStepKind(c[3]);
            unknownKinds += s.kind == PlaceStepKind::Unknown ? 1 : 0;
            s.ownWorld = std::string(c[5]);
            s.ownStart = c.size() > 6 && c[6] == "1";
            steps.push_back(s);
            return true;
        }))
        return 2;
    std::FILE* out = outPath.empty() ? stdout : std::fopen(outPath.c_str(), "wb");
    if (!out) {
        std::fprintf(stderr, "ftcore_placeclass: can't write %s\n", outPath.c_str());
        return 2;
    }
    std::fprintf(out, "scene,beat,step,map,class,covered,opens,own_start,other_world,ignored,unknown,goals,goals_unsure\n");
    int count[4] = {0, 0, 0, 0};
    for (std::size_t r = 0; r < rows.size(); ++r) {
        std::string_view world;
        for (std::size_t m = 0; m < mapNames.size(); ++m) {
            if (mapNames[m] == rowMaps[r]) world = mapWorlds[m];
        }
        const PlaceRowVerdict v = placeRowVerdict(rows, r, world, steps);
        ++count[static_cast<int>(v.cls)];
        std::fprintf(out, "%s,%d,%d,%s,%s,%d,%d,%d,%d,%d,%d,%d,%d\n", rows[r].scene.c_str(), rows[r].beat, rows[r].step, rowMaps[r].c_str(),
                     placeRowClassName(v.cls), v.covered, v.opens, v.ownStart, v.otherWorld, v.ignored, v.unknown, v.goals, v.goalsUnsure);
    }
    if (out != stdout) std::fclose(out);
    const bool ok = count[static_cast<int>(PlaceRowClass::Dead)] == 0 && count[static_cast<int>(PlaceRowClass::NoStep)] == 0;
    std::printf("ftcore_placeclass: %zu rows: %d open a step, %d a field step's goal only, %d dead, %d cover no step; %d steps of an unknown kind. %s\n",
                rows.size(), count[0], count[1], count[2], count[3], unknownKinds, ok ? "PLACES OK" : "PLACES FAIL");
    return ok ? 0 : 1;
}
