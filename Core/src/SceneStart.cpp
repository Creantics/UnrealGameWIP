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

bool storyDirectorNeeded(bool stepCarried, bool stepDone, std::string_view stepWorld, int directorsOnMap) {
    return stepCarried && !stepDone && !stepWorld.empty() && directorsOnMap == 0;
}

} // namespace ftcore
