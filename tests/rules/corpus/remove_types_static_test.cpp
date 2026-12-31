/** @file remove_types_static_test.cpp
 *  @brief Continuous statics that change types: RemoveType$, RemoveCardTypes$, RemoveCreatureTypes$,
 *         RemoveArtifactTypes$ (CR 205.1a, layer 4) and the AddAllCreatureTypes$ grant (changeling).
 *         Which lines the server reads and which stay manual.
 *  @ingroup Tests
 */

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>

using rules::ScriptAbility;
using rules::TypeGrant;

namespace
{
const QMap<QString, QString> kSvars = {{"X", "Count$Devotion.Black"}};

TypeGrant grantOf(const char *line)
{
    return TypeGrant::parse(ScriptAbility::parse(line), kSvars);
}

rules::FaceSupport supportOf(const QString &statics, const QString &types = "Enchantment Aura")
{
    const QString text = "Name:X\nManaCost:3 B\nTypes:" + types + "\n" + statics + "\nSVar:X:Count$Devotion.Black\n";
    return rules::checkSupport(rules::CardScript::parse(text).faces[0]);
}

std::string why(const rules::FaceSupport &result)
{
    return QStringList(result.vetoReasons).join(", ").toStdString();
}
} // namespace

TEST(RemoveTypesStatic, ReadsEachRemoveKey)
{
    EXPECT_TRUE(grantOf("Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature | CheckSVar$ X | "
                        "SVarCompare$ LT5")
                    .supported());
    EXPECT_TRUE(grantOf("Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Enchantment | RemoveCardTypes$ True")
                    .supported());
    EXPECT_TRUE(grantOf("Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddType$ Zombie | "
                        "RemoveCreatureTypes$ True")
                    .supported());
    EXPECT_TRUE(grantOf("Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Artifact & Vehicle | "
                        "RemoveCardTypes$ True | RemoveArtifactTypes$ True")
                    .supported());
    EXPECT_TRUE(grantOf("Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Permanent | RemoveType$ "
                        "Planeswalker | AddType$ Creature")
                    .supported());
}

// #3955: only a line about its own permanent, gated by devotion alone, is settled by counting the devotion.
TEST(RemoveTypesStatic, TellsADevotionGateFromOthers)
{
    const auto decided = [](const char *line) {
        const ScriptAbility ability = ScriptAbility::parse(line);
        const QMap<QString, QString> svars = {{"X", "Count$Devotion.Black"},
                                              {"D", "Count$DevotionDual.Green.White"},
                                              {"C", "Count$Devotion.Chosen"},
                                              {"N", "Count$Valid Creature.YouCtrl"}};
        return TypeGrant::parse(ability, svars).decidedByDevotion(ability, svars);
    };
    const char *self = "Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature";
    const auto gated = [&](const char *gate) { return decided((std::string(self) + " | " + gate).c_str()); };
    EXPECT_TRUE(gated("CheckSVar$ X | SVarCompare$ LT5"));
    EXPECT_TRUE(gated("CheckSVar$ D | SVarCompare$ LT7"));
    EXPECT_TRUE(decided("Mode$ Continuous | Affected$ Card.Self | RemoveType$ Creature | CheckSVar$ X | "
                        "SVarCompare$ LT5"));
    EXPECT_FALSE(decided(self));
    EXPECT_FALSE(gated("CheckSVar$ C | SVarCompare$ LT5"));
    EXPECT_FALSE(gated("CheckSVar$ N | SVarCompare$ LT5"));
    EXPECT_FALSE(gated("CheckSVar$ X | SVarCompare$ LTN"));
    EXPECT_FALSE(gated("CheckSVar$ X | SVarCompare$ LT5 | IsPresent$ Creature.YouCtrl"));
    EXPECT_FALSE(gated("IsPresent$ Permanent.YouCtrl | PresentCompare$ LT3"));
    EXPECT_FALSE(decided("Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Legendary | CheckSVar$ X | "
                         "SVarCompare$ LT5"));
    EXPECT_FALSE(decided("Mode$ Continuous | Affected$ Creature.YouCtrl | RemoveType$ Creature | CheckSVar$ X | "
                         "SVarCompare$ LT5"));
}

// CONT-GRANTS-4: `AddAllCreatureTypes$ True` is the Changeling grant: every creature type, on creatures alone.
TEST(RemoveTypesStatic, ReadsAddAllCreatureTypes)
{
    const TypeGrant grant = grantOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddAllCreatureTypes$ True");
    EXPECT_TRUE(grant.supported());
    EXPECT_TRUE(grant.allCreatureTypes);
    EXPECT_TRUE(grant.types.isEmpty());
    // It is a type change on its own: no AddType$ or Remove key is needed.
    EXPECT_TRUE(grantOf("Mode$ Continuous | AffectedDefined$ Self | AddAllCreatureTypes$ True").supported());
    // It shares a line with a removal; both are read, so the removal can end the grant where it is later.
    const TypeGrant both =
        grantOf("Mode$ Continuous | Affected$ Creature | AddAllCreatureTypes$ True | RemoveCreatureTypes$ True");
    EXPECT_TRUE(both.supported());
    EXPECT_TRUE(both.allCreatureTypes);
    EXPECT_TRUE(both.removal.creatureTypes);
    // Only True is a grant the server can run.
    EXPECT_FALSE(grantOf("Mode$ Continuous | Affected$ Creature | AddAllCreatureTypes$ Maybe").supported());
}

TEST(RemoveTypesStatic, WhatItCannotReadStaysManual)
{
    EXPECT_FALSE(grantOf("Mode$ Continuous | Affected$ Creature | RemoveCreatureTypes$ Maybe").supported());
    EXPECT_FALSE(grantOf("Mode$ Continuous | Affected$ Creature | RemoveType$ Goblin").supported());
    EXPECT_FALSE(grantOf("Mode$ Continuous | Affected$ Creature | RemoveType$ ChosenType").supported());
    EXPECT_FALSE(grantOf("Mode$ Continuous | Affected$ Creature | RemoveSubTypes$ True").supported());
    EXPECT_FALSE(
        grantOf("Mode$ Continuous | Affected$ Creature | RemoveType$ Creature | CheckSVar$ Y | SVarCompare$ LT5")
            .supported());
    EXPECT_FALSE(grantOf("Mode$ Continuous | Affected$ Land | AddType$ Swamp | RemoveLandTypes$ True | "
                         "RemoveCardTypes$ True")
                     .supported());
    // Owner properties are measurable on the battlefield too: the server records who owns each permanent.
    EXPECT_TRUE(grantOf("Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature | IsPresent$ "
                        "Permanent.YouCtrl+YouDontOwn | PresentCompare$ LT3")
                    .supported());
    EXPECT_TRUE(grantOf("Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature | IsPresent$ "
                        "Creature.OppOwn | PresentZone$ Graveyard,Battlefield")
                    .supported());
    // Off the battlefield a card is listed under its owner, so the same property is read there.
    EXPECT_TRUE(grantOf("Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature | IsPresent$ "
                        "Creature.YouOwn | PresentZone$ Graveyard | PresentCompare$ GE1")
                    .supported());
    // Another zone: All includes the battlefield and the other zones, so the grant is read (the server matches the
    // card's own zone).
    const TypeGrant crossZone =
        grantOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ All | AddType$ ChosenType | "
                "RemoveCreatureTypes$ True");
    EXPECT_TRUE(crossZone.supported());
    EXPECT_TRUE(crossZone.zones.all);
}

TEST(RemoveTypesStatic, SupportCheckAcceptsTheReadableLines)
{
    for (const char *line : {
             "S:Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature | CheckSVar$ X | SVarCompare$ LT7",
             "S:Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature | IsPresent$ Permanent.YouCtrl | "
             "PresentCompare$ LT3",
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Enchantment | RemoveCardTypes$ True",
             "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddType$ Zombie | "
             "RemoveCreatureTypes$ True",
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddType$ Spirit | "
             "RemoveCreatureTypes$ True | Secondary$ True",
             "S:Mode$ Continuous | Affected$ Land | RemoveType$ Snow",
             "S:Mode$ Continuous | Affected$ Card.token+Self | RemoveType$ Legendary",
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAllCreatureTypes$ True",
             // Each reader runs its part of a line that also grants P/T or a keyword.
             "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 1 | AddToughness$ 1 | "
             "AddAllCreatureTypes$ True",
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 2 | AddToughness$ 2 | "
             "AddKeyword$ Reach | AddAllCreatureTypes$ True",
         }) {
        const auto result = supportOf(line);
        EXPECT_FALSE(result.vetoed) << line << ": " << why(result);
    }
}

TEST(RemoveTypesStatic, UnsupportedCombinationsKeepACoverageReason)
{
    const QString base = "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddType$ Citizen | "
                         "RemoveCreatureTypes$ True";
    // A written name is read since #3766 and the source's chosen name since #4075; no other choice is.
    const auto named = supportOf(base + " | SetName$ ChosenName");
    EXPECT_FALSE(named.vetoed) << why(named);
    for (const char *rest : {" | SetName$ ChosenCard", " | RemoveSubTypes$ True"}) {
        const auto result = supportOf(base + rest);
        EXPECT_TRUE(result.vetoed) << rest;
        EXPECT_TRUE(result.vetoReasons.contains("static-param:Continuous.RemoveCreatureTypes"))
            << rest << ": " << why(result);
    }
    // Goad$ beside the type change is read by its own reader (#2669).
    const auto goaded = supportOf(base + " | Goad$ True");
    EXPECT_FALSE(goaded.vetoed) << why(goaded);
    EXPECT_TRUE(
        supportOf("S:Mode$ Continuous | Affected$ Creature | RemoveType$ Goblin").vetoReasons.contains("type:Goblin"));
    EXPECT_TRUE(supportOf("S:Mode$ Continuous | Affected$ Creature | AddAllCreatureTypes$ Maybe")
                    .vetoReasons.contains("static-param:Continuous.AddAllCreatureTypes"));
    // Another zone: All is read (the server applies it in every zone it names), so nothing vetoes the line.
    const auto offBoard =
        supportOf("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ All | AddAllCreatureTypes$ True");
    EXPECT_FALSE(offBoard.vetoed) << why(offBoard);
}

// CR 613.6: an effect keeps the set of objects it started with through every layer. The server matches each layer
// on its own, so a line that also sets P/T or grants a keyword is read only when its selector tests no type.
TEST(RemoveTypesStatic, WithPowerOrKeywordsOnlyWhenTheSelectorTestsNoType)
{
    const QString self = "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.tapped | SetPower$ 1 | "
                         "SetToughness$ 1 | AddType$ Human & Citizen | RemoveCreatureTypes$ True";
    auto result = supportOf(self, "Creature Human Ninja\nPT:3/4");
    EXPECT_FALSE(result.vetoed) << why(result);
    result = supportOf("S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Permanent.counters_GE1_LOYALTY | "
                       "Condition$ PlayerTurn | AddType$ Creature & Ninja | RemoveCardTypes$ True | SetPower$ 3 | "
                       "SetToughness$ 4 | AddKeyword$ Hexproof",
                       "Legendary Planeswalker Kaito\nLoyalty:4");
    EXPECT_FALSE(result.vetoed) << why(result);
    const QString typed = "Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature.Human | AddPower$ 2 | "
                          "AddToughness$ 2 | AddKeyword$ Intimidate | AddType$ Zombie | RemoveCreatureTypes$ True";
    EXPECT_TRUE(supportOf("S:" + typed).vetoed);
    // All or nothing: no reader runs its part of a line whose type change is refused.
    const ScriptAbility line = ScriptAbility::parse(typed);
    EXPECT_FALSE(TypeGrant::parse(line).supported());
    EXPECT_FALSE(rules::KeywordGrant::parse(line).supported());
    EXPECT_EQ(rules::PtStatic::parse(line).kind, rules::PtStatic::Unsupported);
    // Cost-bearing keywords (`Crew:5`) are read on battlefield type-removal statics (#2699) as by the keyword walk.
    EXPECT_TRUE(grantOf("Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Artifact & Vehicle | AddKeyword$ "
                        "Crew:5 | RemoveCardTypes$ True | RemoveArtifactTypes$ True")
                    .supported());
    // A keyword the server still can't grant (Cumulative upkeep, #2459) refuses the type change too.
    EXPECT_FALSE(grantOf("Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Artifact | AddKeyword$ "
                         "Cumulative upkeep:1 | RemoveCardTypes$ True | RemoveArtifactTypes$ True")
                     .supported());
    // An ability grant is another layer read by its own server path, so it no longer blocks the type change
    // (automated by #1791); a granted static, which may itself change types, still does.
    EXPECT_TRUE(grantOf("Mode$ Continuous | AffectedDefined$ Self | AddType$ Dragon | RemoveCreatureTypes$ True | "
                        "AddAbility$ Pump")
                    .supported());
    EXPECT_FALSE(grantOf("Mode$ Continuous | AffectedDefined$ Self | AddType$ Dragon | RemoveCreatureTypes$ True | "
                         "AddStaticAbility$ Pump")
                     .supported());
}

TEST(RemoveTypesStatic, RealCards)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    const auto reasons = [&folder](const char *file) {
        QFile f(folder + "/" + file);
        EXPECT_TRUE(f.open(QIODevice::ReadOnly)) << file;
        return rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(f.readAll())).faces[0]).vetoReasons;
    };
    for (const char *file :
         {"e/erebos_god_of_the_dead.txt", "h/heliod_god_of_the_sun.txt", "e/enchantmentize.txt",
          "f/fog_on_the_barrow_downs.txt", "f/futurist_operative.txt", "a/arixmethes_slumbering_isle.txt"}) {
        for (const QString &reason : reasons(file)) {
            EXPECT_FALSE(reason.contains("Remove") || reason.contains("AddType") || reason.contains("AffectedDefined"))
                << file << ": " << reason.toStdString();
        }
    }
    // Nim Deathmantle is read in full now (SetColor$ and the creature-type removal share the line), so no reason.
    EXPECT_TRUE(reasons("n/nim_deathmantle.txt").isEmpty())
        << reasons("n/nim_deathmantle.txt").join(", ").toStdString();
    // Honest Work too since #3766: its written SetName$ shares the line with the ability loss and the type change.
    EXPECT_TRUE(reasons("h/honest_work.txt").isEmpty()) << reasons("h/honest_work.txt").join(", ").toStdString();
    // CONT-GRANTS-4: AddAllCreatureTypes$ is read, alone or beside P/T and a keyword.
    for (const char *file :
         {"a/amorphous_axe.txt", "a/arachnoform.txt", "r/runed_stalactite.txt", "s/stalactite_dagger.txt"}) {
        for (const QString &reason : reasons(file)) {
            EXPECT_FALSE(reason.contains("AddAllCreatureTypes")) << file << ": " << reason.toStdString();
        }
    }
}
