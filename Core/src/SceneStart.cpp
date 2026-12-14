#include "ftcore/SceneStart.h"

#include "ftcore/MassingPlan.h"

#include <charconv>
#include <cmath>

namespace ftcore {

EngineStart planStartToEngine(const PlanStart& start, double side) {
    const MassingVec m = massingEnginePoint(side, start.x, start.y, start.z);
    double yaw = std::fmod(massingEngineYaw(start.yaw), 360.0);
    if (yaw <= -180.0) yaw += 360.0;
    if (yaw > 180.0) yaw -= 360.0;
    return EngineStart{m.x * 100.0, m.y * 100.0, m.z * 100.0, yaw};
}

bool parsePlanStart(std::string_view text, PlanStart& out) {
    double v[4] = {};
    std::size_t at = 0;
    for (int i = 0; i < 4; ++i) {
        const std::size_t comma = text.find(',', at);
        if ((i < 3) == (comma == std::string_view::npos)) return false; // three commas, no more
        std::string_view item = text.substr(at, (comma == std::string_view::npos ? text.size() : comma) - at);
        while (!item.empty() && item.front() == ' ') item.remove_prefix(1);
        while (!item.empty() && item.back() == ' ') item.remove_suffix(1);
        if (item.empty()) return false;
        const char* end = item.data() + item.size();
        const std::from_chars_result r = std::from_chars(item.data(), end, v[i]);
        if (r.ec != std::errc() || r.ptr != end || !std::isfinite(v[i])) return false;
        at = comma == std::string_view::npos ? text.size() : comma + 1;
    }
    if (std::fabs(v[3]) > 360.0) return false;
    out = PlanStart{v[0], v[1], v[2], v[3]};
    return true;
}

namespace {

bool launchSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

bool launchNameIs(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const char x = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
        const char y = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
        if (x != y) return false;
    }
    return true;
}

} // namespace

bool parseLaunchStory(std::string_view commandLine, LaunchStory& out, std::string* why) {
    out = LaunchStory{};
    std::size_t i = 0;
    while (i < commandLine.size()) {
        while (i < commandLine.size() && launchSpace(commandLine[i])) ++i;
        if (i >= commandLine.size()) break;
        // One token: quotes group spaces and are dropped.
        std::string token;
        bool quoted = false;
        while (i < commandLine.size() && (quoted || !launchSpace(commandLine[i]))) {
            if (commandLine[i] == '"') quoted = !quoted;
            else token += commandLine[i];
            ++i;
        }
        if (token.empty() || token[0] != '-') continue;
        const std::string_view body = std::string_view(token).substr(1);
        const std::size_t eq = body.find('=');
        const std::string_view name = body.substr(0, eq);
        const std::string_view value = eq == std::string_view::npos ? std::string_view() : body.substr(eq + 1);
        if (launchNameIs(name, "StoryDir")) {
            if (value.empty()) {
                if (why) *why = "-StoryDir= needs a folder";
                return false;
            }
            out.hasStoryDir = true;
            out.storyDir = std::string(value);
        } else if (launchNameIs(name, "GreyMaps") && eq == std::string_view::npos) {
            out.greyMaps = true;
        } else if (launchNameIs(name, "GreyMap")) {
            if (value.empty()) {
                if (why) *why = "-GreyMap= needs <world id>=<map>";
                return false;
            }
            out.greyMapEntries.emplace_back(value);
        }
    }
    return true;
}

bool storyDirectorNeeded(bool stepCarried, bool stepDone, std::string_view stepWorld, int directorsOnMap) {
    return stepCarried && !stepDone && !stepWorld.empty() && directorsOnMap == 0;
}

bool bareMapDirectorNeeded(bool stepLive, int mapWorld, bool worldSwitch, int directorsOnMap) {
    return !stepLive && mapWorld >= 0 && worldSwitch && directorsOnMap == 0;
}

int bareMapDirectorWorld(bool stepLive, int mapWorld, int linkWorld, bool worldSwitch, bool optionalFights,
                         int directorsOnMap) {
    if (stepLive || directorsOnMap != 0) return -1;
    if (bareMapDirectorNeeded(stepLive, mapWorld, worldSwitch, directorsOnMap)) return mapWorld;
    if (!optionalFights) return -1;
    if (mapWorld >= 0) return mapWorld;
    return linkWorld >= 0 ? linkWorld : -1;
}

} // namespace ftcore
