#include "ftcore/FightRoute.h"

namespace ftcore {

FightWant fightWant(const EncounterTable& table, std::string_view fight, std::string_view scene, std::uint32_t beat,
                    std::uint32_t step) {
    FightWant w;
    if (const EncounterEntry* e = table.findFor(fight, scene, beat, step)) {
        w.combat = e->combat;
        w.known = true;
        w.entry = e;
    } else if (table.fallbackTagged) {
        w.combat = table.fallbackCombat;
        w.known = true;
    }
    return w;
}

FightRoute routeFight(const FightWant& wanted, bool hasStage, FightPlaced placed, bool arenaMapBuilt, bool beatMapBuilt,
                      bool lineupOk) {
    FightRoute r;
    r.combat = wanted.combat;
    const auto refuse = [&r](FightWhy why) {
        r.where = FightWhere::Refuse;
        r.why = why;
        return r;
    };
    if (!wanted.known) return refuse(FightWhy::NoRow);
    switch (wanted.combat) {
    case CombatKind::Rhythm:
        r.where = FightWhere::BattleDemo;
        r.why = FightWhy::RowSaysRhythm;
        return r;
    case CombatKind::Beat:
        if (!beatMapBuilt) return refuse(FightWhy::NoBeatMap);
        r.where = FightWhere::BeatMap;
        return r;
    case CombatKind::Arena:
        break;
    }
    if (!lineupOk) return refuse(FightWhy::LineupRefused);
    if (!hasStage && placed == FightPlaced::Placed) {
        r.where = FightWhere::InWorld;
        return r;
    }
    if (!arenaMapBuilt) return refuse(FightWhy::NoArenaMap);
    r.where = FightWhere::Stage;
    r.why = hasStage ? FightWhy::None : (placed == FightPlaced::NoWorld ? FightWhy::NoWorldStage : FightWhy::NotBuiltStage);
    return r;
}

std::string_view fightWhereName(FightWhere where) {
    switch (where) {
    case FightWhere::Stage: return "stage";
    case FightWhere::InWorld: return "in world";
    case FightWhere::BeatMap: return "beat map";
    case FightWhere::BattleDemo: return "battle demo";
    case FightWhere::Refuse: return "refuse";
    }
    return "refuse";
}

std::string_view fightWhyText(FightWhy why) {
    switch (why) {
    case FightWhy::None: return "";
    case FightWhy::RowSaysRhythm: return "its data says rhythm";
    case FightWhy::NoRow: return "it has no fight row and the table has no default combat";
    case FightWhy::LineupRefused: return "its line-up does not resolve to arena kinds";
    case FightWhy::NoArenaMap: return "the arena map isn't built";
    case FightWhy::NoBeatMap: return "the Beat map isn't built";
    case FightWhy::NoWorldStage: return "its scene has no world, so it plays on the default stage";
    case FightWhy::NotBuiltStage: return "its scene's world map isn't built, so it plays on the default stage";
    }
    return "";
}

} // namespace ftcore
