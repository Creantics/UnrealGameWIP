#include "ftcore/ArenaLineup.h"

#include <algorithm>

namespace ftcore {

namespace {

int lineupKind(const std::vector<std::string>& tableIds, std::string_view id) {
    for (std::size_t i = 0; i < tableIds.size(); ++i)
        if (tableIds[i] == id) return static_cast<int>(i);
    return -1;
}

std::string_view lineupTrim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

} // namespace

ArenaLineupPick pickArenaLineup(std::string_view stepKinds, const std::vector<std::string>& zoneBosses,
                                std::span<const char* const> hostWave, const std::vector<std::string>& tableIds,
                                std::size_t maxEnemies) {
    ArenaLineupPick pick;
    const std::size_t cap = std::min(maxEnemies, kMaxArenaEnemies);
    if (!stepKinds.empty()) {
        pick.from = LineupFrom::Step;
        std::size_t start = 0, n = 0;
        while (true) {
            const std::size_t comma = stepKinds.find(',', start);
            const std::string_view item =
                lineupTrim(stepKinds.substr(start, (comma == std::string_view::npos ? stepKinds.size() : comma) - start));
            const int k = item.empty() ? -1 : lineupKind(tableIds, item);
            if (k < 0 || k > 255) {
                pick = ArenaLineupPick{};
                pick.from = LineupFrom::Step;
                pick.refusal = LineupRefusal::MissingKind;
                pick.missing = item;
                return pick;
            }
            if (n >= cap) {
                pick = ArenaLineupPick{};
                pick.from = LineupFrom::Step;
                pick.refusal = LineupRefusal::TooMany;
                return pick;
            }
            pick.kind[n++] = static_cast<std::uint8_t>(k);
            if (comma == std::string_view::npos) break;
            start = comma + 1;
        }
        pick.count = static_cast<std::uint8_t>(n);
        return pick;
    }
    const auto add = [&](std::string_view id) {
        const int k = lineupKind(tableIds, id);
        if (k < 0 || k > 255 || pick.count >= cap) {
            if (k < 0 && pick.missing.empty()) pick.missing = id;
            ++pick.skipped;
            return;
        }
        pick.kind[pick.count++] = static_cast<std::uint8_t>(k);
    };
    if (!zoneBosses.empty()) {
        pick.from = LineupFrom::ZoneBosses;
        for (const std::string& id : zoneBosses) add(id);
    } else {
        pick.from = LineupFrom::HostWave;
        for (const char* id : hostWave) add(id ? std::string_view(id) : std::string_view());
    }
    if (pick.count == 0) pick.refusal = LineupRefusal::Empty;
    return pick;
}

std::string_view lineupRefusalName(LineupRefusal refusal) {
    switch (refusal) {
    case LineupRefusal::None: return "none";
    case LineupRefusal::MissingKind: return "missing kind";
    case LineupRefusal::TooMany: return "too many";
    case LineupRefusal::Empty: return "empty";
    }
    return "none";
}

namespace {
std::string_view waveTrim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}
} // namespace

std::size_t lineupWaveCount(std::string_view waves) {
    if (waveTrim(waves).empty()) return 0;
    std::size_t n = 1;
    for (const char c : waves) n += c == ';' ? 1u : 0u;
    return n;
}

std::string_view lineupWave(std::string_view waves, std::size_t k) {
    if (k >= lineupWaveCount(waves)) return {};
    for (std::size_t i = 0; i < k; ++i) waves.remove_prefix(waves.find(';') + 1);
    const std::size_t end = waves.find(';');
    return waveTrim(end == std::string_view::npos ? waves : waves.substr(0, end));
}

} // namespace ftcore
