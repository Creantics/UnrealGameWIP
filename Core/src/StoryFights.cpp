#include "ftcore/FightRoute.h"

#include "ftcore/GameplayPlan.h"
#include "ftcore/StoryDatabase.h"
#include "ftcore/StoryState.h"
#include "ftcore/WorldLayout.h"

namespace ftcore {

bool checkStoryFights(const StoryDatabase& db, const EncounterTable& encounters, const WorldTable& worlds,
                      std::string& report) {
    std::size_t problems = 0;
    const auto problem = [&](std::string_view scene, std::uint32_t beat, std::uint32_t step, std::string_view fight,
                             std::string_view what) {
        ++problems;
        report.append(scene).append(" beat ").append(std::to_string(beat)).append(" step ").append(std::to_string(step));
        if (!fight.empty()) report.append(" fight ").append(fight);
        report.append(": ").append(what).append("\n");
    };
    GameplayPlan plan;
    for (std::uint32_t si = 0; si < db.sceneCount(); ++si) {
        const Scene& sc = db.scene(si);
        const std::string_view scene = db.view(sc.id);
        for (std::uint32_t bi = 0; bi < sc.beatCount; ++bi) {
            const Beat& b = db.beat(sc, bi);
            if (b.type != BeatType::Gameplay) continue;
            plan.lower(db, b);
            const std::string_view fights = db.param(b, "fight");
            std::uint32_t ordinal = 0;
            for (std::uint32_t k = 0; k < plan.size(); ++k) {
                if (plan.step(k).screen != GameplayScreen::Battle) continue;
                const std::string_view id = fightIdAt(fights, ordinal++);
                if (id.empty()) {
                    problem(scene, bi, k, {}, "a battle step with no fight id (the beat's fight param)");
                    continue;
                }
                const EncounterEntry* e = encounters.findFight(id);
                if (!e) {
                    problem(scene, bi, k, id, "no fight row for this id");
                    continue;
                }
                if (e->combat != CombatKind::Arena && e->combat != CombatKind::Beat) {
                    problem(scene, bi, k, id, "its row's combat is not arena or beat");
                    continue;
                }
                if (e->combat == CombatKind::Arena && e->stage.empty() && !worlds.findScene(scene))
                    problem(scene, bi, k, id, "an in-world arena fight in a scene no world places");
            }
            if (!fightIdAt(fights, ordinal).empty())
                problem(scene, bi, plan.size(), fightIdAt(fights, ordinal), "more fight ids than battle steps");
        }
    }
    return problems == 0;
}

bool checkStoryRegistry(const StoryDatabase& db, const FactRegistry& registry, std::string& report) {
    std::size_t problems = 0;
    if (registry.sceneCount == 0) {
        ++problems;
        report.append("the registry lists no scenes (no story_facts.csv and story_tuning.json in the story folder?)\n");
    }
    for (std::uint32_t si = 0; si < db.sceneCount(); ++si) {
        const std::string_view scene = db.view(db.scene(si).id);
        if (storySceneOrdinal(registry, scene) == kNoScene) {
            ++problems;
            report.append(scene).append(": not in the registry's scene list; the story state cannot open it\n");
        }
    }
    return problems == 0;
}

} // namespace ftcore
