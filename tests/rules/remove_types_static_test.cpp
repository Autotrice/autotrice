/** @file remove_types_static_test.cpp
 *  @brief Continuous statics that take types away: RemoveType$, RemoveCardTypes$, RemoveCreatureTypes$,
 *         RemoveArtifactTypes$ (CR 205.1a, layer 4). Which lines the server reads and which stay manual.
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
    // A gate the server can't measure.
    EXPECT_FALSE(grantOf("Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature | IsPresent$ "
                         "Permanent.YouCtrl+YouDontOwn | PresentCompare$ LT3")
                     .supported());
    // Another zone: nothing on the battlefield changes.
    EXPECT_FALSE(grantOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ All | AddType$ ChosenType | "
                         "RemoveCreatureTypes$ True")
                     .present);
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
         }) {
        const auto result = supportOf(line);
        EXPECT_FALSE(result.vetoed) << line << ": " << why(result);
    }
}

TEST(RemoveTypesStatic, UnsupportedCombinationsKeepACoverageReason)
{
    const QString base = "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddType$ Citizen | "
                         "RemoveCreatureTypes$ True";
    for (const char *rest :
         {" | RemoveAllAbilities$ True", " | SetName$ Humble Merchant", " | Goad$ True", " | RemoveSubTypes$ True"}) {
        const auto result = supportOf(base + rest);
        EXPECT_TRUE(result.vetoed) << rest;
        EXPECT_TRUE(result.vetoReasons.contains("static-param:Continuous.RemoveCreatureTypes"))
            << rest << ": " << why(result);
    }
    EXPECT_TRUE(
        supportOf("S:Mode$ Continuous | Affected$ Creature | RemoveType$ Goblin").vetoReasons.contains("type:Goblin"));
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
    const QString typed = "Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 2 | "
                          "AddToughness$ 2 | AddKeyword$ Intimidate | AddType$ Zombie | RemoveCreatureTypes$ True";
    EXPECT_TRUE(supportOf("S:" + typed).vetoed);
    // All or nothing: no reader runs its part of a line whose type change is refused.
    const ScriptAbility line = ScriptAbility::parse(typed);
    EXPECT_FALSE(TypeGrant::parse(line).supported());
    EXPECT_FALSE(rules::KeywordGrant::parse(line).supported());
    EXPECT_EQ(rules::PtStatic::parse(line).kind, rules::PtStatic::Unsupported);
    // A keyword the server can't grant refuses the type change too.
    EXPECT_FALSE(grantOf("Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Artifact & Vehicle | AddKeyword$ "
                         "Crew:5 | RemoveCardTypes$ True | RemoveArtifactTypes$ True")
                     .supported());
    EXPECT_FALSE(grantOf("Mode$ Continuous | AffectedDefined$ Self | AddType$ Dragon | RemoveCreatureTypes$ True | "
                         "AddAbility$ Pump")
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
    EXPECT_TRUE(reasons("n/nim_deathmantle.txt").contains("static-param:Continuous.RemoveCreatureTypes"));
    EXPECT_TRUE(reasons("h/honest_work.txt").contains("static-param:Continuous.RemoveAllAbilities"));
}
