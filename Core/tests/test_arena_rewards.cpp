// Row 2.9: arena wins pay the party's xp and gold (story fights and field patrols); the Lattice's arena fights pay
// the Lattice lead's licence xp, kept in the save; one Unwritten fight opens a hallucination offer; each world has
// its own shop.
#include "ftcore/ArenaRewards.h"

#include "ftcore/Encounter.h"
#include "ftcore/FieldPatrols.h"
#include "ftcore/Inventory.h"
#include "ftcore/Shop.h"
#include "ftcore/StorySave.h"
#include "ftcore/WorldLayout.h"

#include "AllocCounter.h"
#include "TestAssets.h"

#include <doctest/doctest.h>

#include <ostream>
#include <set>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

struct Shipped {
    EnemyRoster roster;
    EncounterTable encounters;
    WorldTable worlds;
    FieldPatrolTable patrols;
    ItemTable items;
    std::string shops;
};

const Shipped& shipped() {
    static const Shipped s = [] {
        Shipped out;
        std::string text, err;
        REQUIRE(ftcore_test::readProjectData("Battle/enemies.json", text));
        REQUIRE_MESSAGE(importEnemyRoster(text, out.roster, &err), err);
        REQUIRE(ftcore_test::readProjectData("Battle/encounters.json", text));
        REQUIRE_MESSAGE(importEncounterTable(text, out.roster, out.encounters, &err), err);
        REQUIRE(ftcore_test::readProjectData("Field/worlds.json", text));
        REQUIRE_MESSAGE(importWorldTable(text, out.worlds, &err), err);
        REQUIRE(ftcore_test::readProjectData("Field/patrols.json", text));
        REQUIRE_MESSAGE(importFieldPatrols(text, out.patrols, &err), err);
        REQUIRE(ftcore_test::readProjectData("Battle/items.json", text));
        REQUIRE_MESSAGE(importItemTable(text, out.items, &err), err);
        REQUIRE(ftcore_test::readProjectData("Battle/shops.json", out.shops));
        return out;
    }();
    return s;
}

std::string worldOf(const WorldTable& worlds, const std::string& scene) {
    const WorldScene* s = worlds.findScene(scene);
    return s ? worlds.worlds[s->world].id : std::string();
}

} // namespace

TEST_CASE("arena rewards: every story arena fight and every field patrol pays xp and gold") {
    const Shipped& s = shipped();
    int fights = 0;
    for (const EncounterEntry& e : s.encounters.entries) {
        if (e.combat != CombatKind::Arena || e.fight.empty()) continue;
        ++fights;
        const Reward r = arenaWinReward(s.roster, e);
        const Reward turns = encounterReward(s.roster, e.lineup);
        INFO("fight " << e.fight);
        CHECK(r.xp > 0);
        CHECK(r.gold > 0);
        CHECK(r.xp == turns.xp); // as a Turns win pays: the waves add nothing
        CHECK(r.gold == turns.gold);
    }
    CHECK(fights >= 40);
    REQUIRE(s.patrols.rows.size() == 3);
    for (const FieldPatrolRow& p : s.patrols.rows) {
        const Reward r = patrolWinReward(s.roster, p);
        int xp = 0, gold = 0;
        for (const std::string& k : p.enemies) {
            const int i = s.roster.find(k);
            REQUIRE(i >= 0);
            xp += s.roster.enemies[static_cast<std::size_t>(i)].reward.xp;
            gold += s.roster.enemies[static_cast<std::size_t>(i)].reward.gold;
        }
        INFO("patrol " << p.world);
        CHECK(r.xp == xp);
        CHECK(r.gold == gold);
        CHECK(r.xp > 0);
        CHECK(r.gold > 0);
        CHECK(r.items.empty());
    }
    FieldPatrolRow none;
    none.enemies = {"no_such_kind"};
    CHECK(patrolWinReward(s.roster, none).xp == 0);
}

TEST_CASE("arena rewards: the Lattice's arena fights pace the licence from Rating 1 to the cap") {
    const Shipped& s = shipped();
    std::vector<LicenceFight> order;
    std::vector<std::string> ids;
    for (const EncounterEntry& e : s.encounters.entries) {
        LicenceFight f;
        const bool pays = licenceFightFor(s.encounters, s.worlds, e.fight, f);
        const bool lattice = e.combat == CombatKind::Arena && !e.fight.empty() && worldOf(s.worlds, e.scene) == "lattice";
        INFO("fight " << e.fight << " scene " << e.scene);
        CHECK(pays == lattice);
        if (!pays) continue;
        CHECK(f.index == static_cast<int>(order.size()));
        CHECK(f.kind == (!e.boss.empty() ? FightXpKind::Boss
                         : e.rule.kind != FightRuleKind::None ? FightXpKind::Elite
                                                                : FightXpKind::Standard));
        order.push_back(f);
        ids.push_back(e.fight);
    }
    REQUIRE(order.size() >= 10);
    CHECK(order.front().target == 1);
    CHECK(order.back().target == kMaxRating);
    for (std::size_t i = 0; i < order.size(); ++i) {
        CHECK(order[i].count == static_cast<int>(order.size()));
        if (i) CHECK(order[i].target >= order[i - 1].target);
    }
    // Won in order from a fresh licence, the Rating keeps within 4 of each fight's target and ends near the cap.
    LicenceRating licence;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const LicenceGain g = awardLicence(licence, order[i]);
        INFO("fight " << ids[i] << " target " << order[i].target << " rating " << g.ratingAfter);
        CHECK(g.xp > 0);
        CHECK(g.ratingBefore <= g.ratingAfter);
        CHECK(g.ratingAfter >= order[i].target - 4);
        CHECK(g.ratingAfter <= order[i].target + 4);
    }
    CHECK(licence.rating() >= kMaxRating - 4);

    LicenceFight untouched;
    untouched.target = 7;
    CHECK_FALSE(licenceFightFor(s.encounters, s.worlds, "", untouched));
    CHECK_FALSE(licenceFightFor(s.encounters, s.worlds, "no_such_fight", untouched));
    CHECK_FALSE(licenceFightFor(s.encounters, s.worlds, "305_f1", untouched)); // the Unwritten
    CHECK(untouched.target == 7);

    // At the cap a win pays nothing more.
    LicenceRating capped;
    capped.xp = kMaxRatingXp;
    const LicenceGain g = awardLicence(capped, order.back());
    CHECK(g.xp == 0);
    CHECK(g.ratingAfter == kMaxRating);
}

TEST_CASE("arena rewards: the licence survives a save; a save without one or with a bad one still loads") {
    LicenceRating licence;
    licence.addXp(1234);
    licence.spent[0] = 2;
    StorySave s;
    s.scene = "SC-A";
    s.licence = encodeLicence(BriefId::Notary, licence);
    s.hasLicence = true;
    const std::string text = encodeStorySave(s);
    CHECK(text.find("\"licence\":\"") != std::string::npos);
    StorySave back;
    std::string err;
    REQUIRE_MESSAGE(decodeStorySave(text, back, &err), err);
    REQUIRE(back.hasLicence);
    CHECK_FALSE(back.licenceDropped);
    CHECK(back.licence == s.licence);
    BriefId brief = BriefId::Count;
    LicenceRating read;
    REQUIRE(decodeLicence(back.licence, brief, read));
    CHECK(brief == BriefId::Notary);
    CHECK(read.xp == 1234);
    CHECK(read.spent[0] == 2);

    StorySave old;
    old.scene = "SC-A";
    REQUIRE_MESSAGE(decodeStorySave(encodeStorySave(old), back, &err), err);
    CHECK_FALSE(back.hasLicence);
    CHECK_FALSE(back.licenceDropped);

    const std::string good = encodeStorySave(s);
    const std::string hex = good.substr(good.find("\"licence\":\"") + 11, 18);
    const auto with = [&](const std::string& value) {
        std::string t = good;
        t.replace(t.find(hex), hex.size(), value);
        return t;
    };
    for (const std::string& bad : {std::string("0105"), std::string("zz") + hex.substr(2),
                                   std::string("02") + hex.substr(2), std::string("01") + "09" + hex.substr(4)}) {
        StorySave b;
        INFO("licence " << bad);
        REQUIRE_MESSAGE(decodeStorySave(with(bad), b, &err), err); // the rest of the save loads
        CHECK(b.scene == "SC-A");
        CHECK_FALSE(b.hasLicence);
        CHECK(b.licenceDropped);
        CHECK(b.licenceProblem.find("licence") != std::string::npos);
    }
}

TEST_CASE("arena rewards: one Unwritten arena fight opens a hallucination offer; the key is refused elsewhere") {
    const Shipped& s = shipped();
    std::vector<std::string> with;
    for (const EncounterEntry& e : s.encounters.entries)
        if (e.hallucination) {
            with.push_back(e.fight);
            INFO("fight " << e.fight);
            CHECK(e.combat == CombatKind::Arena);
            CHECK(worldOf(s.worlds, e.scene) == "unwritten");
            CHECK(e.boss.empty());
            CHECK(e.rule.kind == FightRuleKind::None);
        }
    CHECK(with.size() == 1);

    const auto refused = [&](const std::string& row, const char* why) {
        EncounterTable t;
        std::string err;
        const bool ok = importEncounterTable(R"({"version": 1, "default": {"enemies": ["brute"]}, "encounters": [)" + row + "]}", s.roster, t, &err);
        INFO("error: " << err);
        return !ok && err.find(why) != std::string::npos;
    };
    CHECK(refused(R"({"scene": "x1", "fight": "x1_f1", "enemies": ["brute"], "hallucination": true})",
                  ".hallucination: only an arena fight"));
    CHECK(refused(R"({"scene": "x1", "fight": "x1_f1", "combat": "arena", "enemies": ["brute"], "hallucination": 1})",
                  ".hallucination: expected true or false"));
    EncounterTable t;
    std::string err;
    REQUIRE_MESSAGE(importEncounterTable(
                        R"({"version": 1, "default": {"enemies": ["brute"]}, "encounters": [{"scene": "x1", "fight": "x1_f1", "enemies": ["brute"],
                            "hallucination": false}]})",
                        s.roster, t, &err),
                    err);
    CHECK_FALSE(t.entries[0].hallucination);
}

TEST_CASE("arena rewards: each world has its own shop; a world with no list sells the default") {
    const Shipped& s = shipped();
    ShopStock fallback;
    std::string err;
    REQUIRE_MESSAGE(importShopStock(s.shops, s.items, fallback, &err), err);
    std::set<std::string> stocks;
    for (const char* world : {"solhaven", "lattice", "unwritten"}) {
        ShopStock stock;
        std::vector<std::string> warnings;
        REQUIRE_MESSAGE(importWorldShopStock(s.shops, s.items, world, stock, &err, &warnings), err);
        CHECK(warnings.empty());
        INFO("world " << world);
        REQUIRE(stock.size() >= 3);
        std::string ids;
        for (std::size_t i = 0; i < stock.size(); ++i) ids += std::string(stock[i].view()) + ",";
        stocks.insert(ids);
        // A party with gold buys the first item and sells it back.
        PartyProgress party;
        party.gold = 1000;
        const std::string first(stock[0].view());
        REQUIRE(buy(party, s.items, stock, first, 1) == ShopResult::Ok);
        CHECK(party.items.count(first) == 1);
        CHECK(party.gold < 1000);
        CHECK(sell(party, s.items, first, 1) == ShopResult::Ok);
        CHECK(party.items.count(first) == 0);
    }
    CHECK(stocks.size() == 3); // three different shops

    ShopStock other;
    REQUIRE_MESSAGE(importWorldShopStock(s.shops, s.items, "no_such_world", other, &err), err);
    CHECK(other.size() == fallback.size());

    const char* badOther = R"({"version": 1, "default": ["bandage_roll"], "worlds": {"lattice": ["no_such_item"]}})";
    CHECK_FALSE(importWorldShopStock(badOther, s.items, "solhaven", other, &err));
    CHECK(err.find("worlds.lattice[0]") != std::string::npos);
    CHECK(other.empty());
    CHECK_FALSE(importWorldShopStock(R"({"version": 1, "default": ["bandage_roll"], "worlds": []})", s.items, "", other, &err));
}

TEST_CASE("arena rewards: paying a win allocates nothing") {
    const Shipped& s = shipped();
    const FieldPatrolRow& patrol = s.patrols.rows.front();
    LicenceRating licence;
    LicenceFight f;
    const auto before = ftcore_test::allocStats().count;
    const Reward r = patrolWinReward(s.roster, patrol);
    const bool pays = licenceFightFor(s.encounters, s.worlds, "102_f1", f);
    const LicenceGain g = awardLicence(licence, f);
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(r.xp > 0);
    CHECK(pays);
    CHECK(g.xp > 0);
}
