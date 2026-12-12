#include "ftcore/ArenaRewards.h"

#include "ftcore/Encounter.h"
#include "ftcore/FieldPatrols.h"
#include "ftcore/WorldLayout.h"

namespace ftcore {

namespace {

bool inLicenceWorld(const WorldTable& worlds, std::string_view scene) {
    const WorldScene* s = worlds.findScene(scene);
    return s && s->world < worlds.worlds.size() && worlds.worlds[s->world].id == kLicenceWorld;
}

bool licenceRow(const EncounterEntry& e, const WorldTable& worlds) {
    return e.combat == CombatKind::Arena && !e.fight.empty() && inLicenceWorld(worlds, e.scene);
}

} // namespace

Reward arenaWinReward(const EnemyRoster& roster, const EncounterEntry& row) {
    return encounterReward(roster, row.lineup);
}

Reward patrolWinReward(const EnemyRoster& roster, const FieldPatrolRow& row) {
    Reward r;
    for (const std::string& kind : row.enemies) {
        const int i = roster.find(kind);
        if (i < 0) continue;
        const Reward& each = roster.enemies[static_cast<std::size_t>(i)].reward;
        const int xp = each.xp > 0 ? each.xp : 0;
        const int gold = each.gold > 0 ? each.gold : 0;
        r.xp = r.xp > kMaxXp - xp ? kMaxXp : r.xp + xp;
        r.gold = r.gold > kMaxGold - gold ? kMaxGold : r.gold + gold;
    }
    return r;
}

bool licenceFightFor(const EncounterTable& table, const WorldTable& worlds, std::string_view fight, LicenceFight& out) {
    if (fight.empty()) return false;
    int count = 0, index = -1;
    const EncounterEntry* row = nullptr;
    for (const EncounterEntry& e : table.entries) {
        if (!licenceRow(e, worlds)) continue;
        if (e.fight == fight) {
            index = count;
            row = &e;
        }
        ++count;
    }
    if (!row) return false;
    LicenceFight f;
    f.index = index;
    f.count = count;
    // Rating 1 at the first, kMaxRating at the last, evenly between, to the nearest (half up).
    f.target = count < 2 ? 1 : 1 + ((kMaxRating - 1) * index + (count - 1) / 2) / (count - 1);
    f.kind = !row->boss.empty() ? FightXpKind::Boss
             : row->rule.kind != FightRuleKind::None ? FightXpKind::Elite
                                                       : FightXpKind::Standard;
    out = f;
    return true;
}

LicenceGain awardLicence(LicenceRating& licence, const LicenceFight& fight) {
    LicenceGain g;
    g.ratingBefore = licence.rating();
    g.xp = licence.addXp(fightXp(fight.target, fight.kind, g.ratingBefore));
    g.ratingAfter = licence.rating();
    return g;
}

} // namespace ftcore
