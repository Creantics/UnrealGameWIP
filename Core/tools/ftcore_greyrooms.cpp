// ftcore_greyrooms: reads a boxes table and a rooms table (GreyRoom.h) and prints, per room, what the grey build would
// make of it: carved into its host, drawn as a shell, refused (with the rule) or skipped. An offline check of a rooms
// table against the layout, not the game.
//
//   ftcore_greyrooms --boxes <boxes csv> --rooms <rooms csv> [--height <json>] [--pieces-out <csv>]
//
// --height gives the ground for 'street+' floors, as the grey build has it: the height field's json (samples_x,
// samples_y, spacing_m, origin_of_sample_0_0_m [x, y], file: the raw grid beside the json, 16-bit little-endian, south-west
// sample first, rows running north), sampled by massingGroundAt. With no --height a 'street+' floor is refused.
//
// Output, one record per line:
//   height SX x SY spacing S origin X,Y   when --height is given
//   room ...              greyRoomLine for each row, in the table's order
//   burial ROOM KIND      for each room that stands: open, part or buried, from the ground range (the boxes table's
//                         terr_min and terr_max columns) of its anchor's row, else its host's, against its clear volume
//   pieces N lights N hosts N
//   SUMMARY carved N shells N refused N skipped N
// --pieces-out writes the pieces (id,kind,cx,cy,sx,sy,rot,z0,z1,sloped,slope_from,slope_to,slope_thick,piece,room,host;
// piece is solid, lining or run; the slope columns are '-' on a flat piece and slope_thick '-' when none is given).
// Exit code 0 with no room refused, 3 with any refused, 2 for bad arguments or a table that does not read.

#if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "ftcore/GreyRoom.h"
#include "ftcore/Json.h"
#include "ftcore/MassingPlan.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace {

bool readFile(const std::string& path, std::string& out) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buf[65536];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) out.append(buf, n);
    std::fclose(f);
    return true;
}

int usage(const char* why) {
    std::fprintf(stderr, "ftcore_greyrooms: %s\nusage: ftcore_greyrooms --boxes <csv> --rooms <csv> [--height <json>] [--pieces-out <csv>]\n",
                 why);
    return 2;
}

// The height field as the grey build reads it (FTBuildMassingWorldCommandlet LoadHeightField): the json's samples_x,
// samples_y, spacing_m, origin_of_sample_0_0_m and file, the file beside the json.
constexpr std::int64_t kMaxSamples = 65536; // a side; caps the grid's size so a bad json cannot overflow it

struct HeightField {
    std::size_t samplesX = 0, samplesY = 0;
    double spacing = 0.0, originX = 0.0, originY = 0.0;
    std::vector<std::uint16_t> grid;
};

bool fail(std::string& why, const std::string& text) {
    why = text;
    return false;
}

bool loadHeight(const std::string& jsonPath, HeightField& out, std::string& why) {
    std::string text;
    if (!readFile(jsonPath, text)) return fail(why, "can't read the height json");
    ftcore::JsonDocument doc;
    std::string error;
    if (!doc.parse(text, &error)) return fail(why, "the height json: " + error);
    const ftcore::JsonValue root = doc.root();
    const std::int64_t sx = root["samples_x"].integer(0), sy = root["samples_y"].integer(0);
    out.spacing = root["spacing_m"].number(0.0);
    out.originX = root["origin_of_sample_0_0_m"][0u].number(0.0);
    out.originY = root["origin_of_sample_0_0_m"][1u].number(0.0);
    const std::string name(root["file"].string());
    if (sx < 2 || sy < 2 || !(out.spacing > 0.0) || name.empty())
        return fail(why, "the height json needs samples_x, samples_y, spacing_m and file");
    if (sx > kMaxSamples || sy > kMaxSamples) return fail(why, "the height json's samples_x or samples_y is over 65536");
    out.samplesX = static_cast<std::size_t>(sx);
    out.samplesY = static_cast<std::size_t>(sy);
    const std::size_t slash = jsonPath.find_last_of("/\\");
    const std::string rawPath = (slash == std::string::npos ? std::string() : jsonPath.substr(0, slash + 1)) + name;
    std::string raw;
    if (!readFile(rawPath, raw)) return fail(why, "can't read the height grid " + rawPath);
    const std::size_t count = out.samplesX * out.samplesY;
    if (raw.size() != count * 2)
        return fail(why, "the height grid holds " + std::to_string(raw.size()) + " bytes, not " + std::to_string(count * 2));
    out.grid.resize(count);
    for (std::size_t i = 0; i < count; ++i)
        out.grid[i] = static_cast<std::uint16_t>(static_cast<unsigned char>(raw[2 * i]) |
                                                 (static_cast<unsigned>(static_cast<unsigned char>(raw[2 * i + 1])) << 8)); // little-endian
    return true;
}

double groundAt(const void* ctx, double x, double y) {
    const HeightField& f = *static_cast<const HeightField*>(ctx);
    return ftcore::massingGroundAt(f.grid.data(), f.samplesX, f.samplesY, f.spacing, f.originX, f.originY, x, y);
}

// One CSV line's fields (RFC 4180 quotes: "" inside a quoted field is one quote).
void csvFields(std::string_view line, std::vector<std::string>& out) {
    out.clear();
    std::string cur;
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quoted) {
            if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') cur += '"', ++i;
            else if (c == '"') quoted = false;
            else cur += c;
        } else if (c == '"') quoted = true;
        else if (c == ',') out.push_back(cur), cur.clear();
        else if (c != '\r') cur += c;
    }
    out.push_back(cur);
}

struct GroundRange {
    std::string id;
    double low = 0.0, high = 0.0;
    bool has = false;
};

// The terr_min and terr_max columns by the header's names, row by row (a box with either blank has none). A comment
// row, as importMassingBoxes reads one, has a first field (quoted or not) starting with '#'.
void groundRanges(std::string_view csv, std::vector<GroundRange>& out) {
    out.clear();
    std::vector<std::string> f;
    int idCol = -1, lowCol = -1, highCol = -1;
    std::size_t at = 0;
    while (at <= csv.size()) {
        std::size_t end = csv.find('\n', at);
        if (end == std::string_view::npos) end = csv.size();
        std::string_view line = csv.substr(at, end - at);
        at = end + 1;
        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF) line.remove_prefix(3);
        if (line.empty() || line == "\r") continue;
        csvFields(line, f);
        if (!f[0].empty() && f[0][0] == '#') continue; // a comment row: its first field, quoted or not
        if (idCol < 0) {
            for (int c = 0; c < static_cast<int>(f.size()); ++c) {
                if (f[static_cast<std::size_t>(c)] == "id") idCol = c;
                else if (f[static_cast<std::size_t>(c)] == "terr_min") lowCol = c;
                else if (f[static_cast<std::size_t>(c)] == "terr_max") highCol = c;
            }
            if (idCol < 0) return;
            continue;
        }
        GroundRange g;
        if (static_cast<std::size_t>(idCol) < f.size()) g.id = f[static_cast<std::size_t>(idCol)];
        double lo = 0.0, hi = 0.0;
        if (lowCol >= 0 && highCol >= 0 && static_cast<std::size_t>(lowCol) < f.size() &&
            static_cast<std::size_t>(highCol) < f.size() && ftcore::greyroom_detail::number(f[static_cast<std::size_t>(lowCol)], lo) &&
            ftcore::greyroom_detail::number(f[static_cast<std::size_t>(highCol)], hi)) {
            g.low = lo, g.high = hi, g.has = true;
        }
        out.push_back(g);
    }
}

const GroundRange* findRange(const std::vector<GroundRange>& ranges, const std::string& id) {
    for (const GroundRange& g : ranges)
        if (g.id == id) return &g;
    return nullptr;
}

const char* pieceKindText(ftcore::GreyPieceKind k) {
    switch (k) {
    case ftcore::GreyPieceKind::Solid: return "solid";
    case ftcore::GreyPieceKind::Lining: return "lining";
    case ftcore::GreyPieceKind::Run: return "run";
    }
    return "?";
}

} // namespace

int main(int argc, char** argv) {
    std::string boxesPath, roomsPath, piecesPath, heightPath;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (i + 1 >= argc) return usage("each flag takes a value");
        if (a == "--boxes") boxesPath = argv[++i];
        else if (a == "--rooms") roomsPath = argv[++i];
        else if (a == "--height") heightPath = argv[++i];
        else if (a == "--pieces-out") piecesPath = argv[++i];
        else return usage("unknown flag");
    }
    if (boxesPath.empty() || roomsPath.empty()) return usage("--boxes and --rooms are needed");

    std::string boxesText, roomsText, error;
    if (!readFile(boxesPath, boxesText)) return usage("can't read the boxes table");
    if (!readFile(roomsPath, roomsText)) return usage("can't read the rooms table");
    std::vector<ftcore::MassingBox> boxes;
    if (!ftcore::importMassingBoxes(boxesText, boxes, &error)) {
        std::fprintf(stderr, "ftcore_greyrooms: boxes: %s\n", error.c_str());
        return 2;
    }
    std::vector<ftcore::GreyRoomRow> rows;
    if (!ftcore::greyRoomsParse(roomsText, rows, &error)) {
        std::fprintf(stderr, "ftcore_greyrooms: rooms: %s\n", error.c_str());
        return 2;
    }
    std::vector<GroundRange> ranges;
    groundRanges(boxesText, ranges);

    HeightField field;
    ftcore::GreyGround ground;
    if (!heightPath.empty()) {
        std::string why;
        if (!loadHeight(heightPath, field, why)) {
            std::fprintf(stderr, "ftcore_greyrooms: %s\n", why.c_str());
            return 2;
        }
        ground = ftcore::GreyGround{&groundAt, &field};
        std::printf("height %zu x %zu spacing %.4f origin %.4f,%.4f\n", field.samplesX, field.samplesY, field.spacing, field.originX,
                    field.originY);
    }

    ftcore::GreyRooms out;
    ftcore::greyRoomsBuild(rows, boxes, heightPath.empty() ? nullptr : &ground, out);

    for (std::size_t i = 0; i < rows.size(); ++i) std::printf("%s\n", ftcore::greyRoomLine(rows[i], out.plans[i], boxes).c_str());
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const ftcore::GreyRoomPlan& p = out.plans[i];
        if (p.fate != ftcore::GreyRoomFate::Carved && p.fate != ftcore::GreyRoomFate::Shell) continue;
        const GroundRange* g = nullptr;
        const char* from = "";
        if (!rows[i].anchor.empty()) g = findRange(ranges, rows[i].anchor), from = "anchor";
        if ((!g || !g->has) && !rows[i].host.empty()) g = findRange(ranges, rows[i].host), from = "host";
        if (!g || !g->has) {
            std::printf("burial %s unknown: no ground range on its anchor or host\n", rows[i].room.c_str());
            continue;
        }
        const ftcore::GreyBurial b = ftcore::greyBurial(g->low, g->high, p.floor, p.top);
        std::printf("burial %s %s: ground %.2f-%.2f (%s %s), room %.2f-%.2f\n", rows[i].room.c_str(), ftcore::greyBurialText(b),
                    g->low, g->high, from, g->id.c_str(), p.floor, p.top);
    }
    std::printf("pieces %zu lights %zu hosts %zu\n", out.pieces.size(), out.lights.size(), out.hosts.size());
    std::printf("SUMMARY carved %d shells %d refused %d skipped %d\n", out.carved, out.shells, out.refused, out.skipped);

    if (!piecesPath.empty()) {
        std::FILE* f = std::fopen(piecesPath.c_str(), "wb");
        if (!f) return usage("can't write the pieces");
        std::fprintf(f, "id,kind,cx,cy,sx,sy,rot,z0,z1,sloped,slope_from,slope_to,slope_thick,piece,room,host\n");
        for (const ftcore::GreyPiece& pc : out.pieces) {
            const std::string room = pc.room < rows.size() ? rows[pc.room].room : std::string("-");
            const std::string host = pc.host < boxes.size() ? boxes[pc.host].id : std::string("-");
            char slope[96] = "-,-,-";
            if (pc.box.sloped && pc.box.slopeThick > 0.0)
                std::snprintf(slope, sizeof slope, "%.4f,%.4f,%.4f", pc.box.slopeFrom, pc.box.slopeTo, pc.box.slopeThick);
            else if (pc.box.sloped)
                std::snprintf(slope, sizeof slope, "%.4f,%.4f,-", pc.box.slopeFrom, pc.box.slopeTo);
            std::fprintf(f, "%s,%s,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%s,%s,%s,%s\n", pc.box.id.c_str(), pc.box.kind.c_str(),
                         pc.box.cx, pc.box.cy, pc.box.sx, pc.box.sy, pc.box.rot, pc.box.z0, pc.box.z1, pc.box.sloped ? 1 : 0, slope,
                         pieceKindText(pc.kind), room.c_str(), host.c_str());
        }
        std::fclose(f);
    }
    return out.refused > 0 ? 3 : 0;
}
