/** @file repeat_each_player_counts_parse_test.cpp
 *  @brief REPEAT-COUNTS: which counts of the iteration player's cards a RepeatEach over players accepts, how they are
 *         rewritten, and which ones are refused because something earlier may change them.
 *  @ingroup Tests
 */

#include <QDirIterator>
#include <QFile>
#include <QMap>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

const QString kLose = QStringLiteral("DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X");
const QString kRepeat = QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA");

rules::RepeatEachPlan
planFor(const QString &sub, const QString &x, QMap<QString, QString> more = {}, const QString &repeat = kRepeat)
{
    more.insert("DBA", sub);
    more.insert("X", x);
    return rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(repeat), more);
}

/// The rewritten count of a supported plan, or the reasons of a refused one.
QString countOf(const QString &x, const QString &sub = kLose)
{
    const rules::RepeatEachPlan plan = planFor(sub, x);
    return plan.isSupported() && plan.amounts.size() == 1 ? plan.amounts.first().stat : plan.reasons.join(",");
}

} // namespace

TEST(RepeatEachPlayerCounts, TheIterationPlayerBecomesTheTargetedPlayer)
{
    EXPECT_EQ(countOf("Count$Valid Creature.RememberedPlayerCtrl"), "Count$Valid Creature.TargetedPlayerCtrl");
    EXPECT_EQ(countOf("Count$Valid Creature.RememberedPlayerCtrl+tapped/Times.2"),
              "Count$Valid Creature.tapped+TargetedPlayerCtrl/Times.2");
    EXPECT_EQ(countOf("Count$Valid Land.RememberedPlayerCtrl,Creature.nonGod+RememberedPlayerCtrl"),
              "Count$Valid Land.TargetedPlayerCtrl,Creature.nonGod+TargetedPlayerCtrl");
    EXPECT_EQ(countOf("Count$ValidGraveyard Card.RememberedPlayerCtrl/HalfUp"),
              "TargetedPlayer$ValidGraveyard Card.YouOwn/HalfUp");
}

TEST(RepeatEachPlayerCounts, TheValueIsWrittenIntoTheLink)
{
    const auto plan = planFor(kLose, "Count$Valid Swamp.RememberedPlayerCtrl");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    const auto chain = plan.instantiate(2, [](const QString &stat) { return stat.startsWith("Count$") ? 7 : -1; });
    EXPECT_EQ(chain.first().param("LifeAmount"), "7");
    EXPECT_EQ(chain.first().param("Defined"), "RepeatEachPlayer:2");
}

TEST(RepeatEachPlayerCounts, OtherCountsAreRefused)
{
    for (const char *x : {
             "Count$Valid Creature.RememberedPlayerCtrl,Land",             // an alternative about everyone
             "Count$Valid Creature.!RememberedPlayerCtrl",                 // the others' cards
             "Count$Valid Creature.attacking RememberedPlayer",            // combat
             "Count$Valid Card.IsRemembered+RememberedPlayerCtrl",         // remembered cards
             "Count$Valid Creature.RememberedPlayerCtrl+ChosenColor",      // set by another link
             "Count$Valid Creature.LastTurnAttacker+RememberedPlayerCtrl", // not a word the selector knows
             "Count$Valid Creature.RememberedPlayerCtrl$CardPower",        // a sum
             "Count$Valid Creature.RememberedPlayerCtrl/Minus.Y",          // a named operand
             "Count$Valid Creature.RememberedPlayerCtrl/ThirdUp",          // math the server doesn't do
             "Count$ValidGraveyard Card.YouOwn+RememberedPlayerCtrl",      // two owners
             "Count$ValidHand Card.RememberedPlayerCtrl",                  // a hidden zone
             "RememberedLKI$Valid Card.RememberedPlayerCtrl",
         }) {
        EXPECT_EQ(countOf(x), "repeat:LoseLife.LifeAmount.expr") << x;
    }
    EXPECT_EQ(countOf("Count$Valid Creature.RememberedPlayerCtrl",
                      "DB$ LoseLife | Defined$ Remembered | LifeAmount$ 1 | ConditionCheckSVar$ X"),
              "repeat:LoseLife.ConditionCheckSVar.expr")
        << "only amounts are replaced";
    EXPECT_FALSE(planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBB", "Number$1").isSupported());
}

TEST(RepeatEachPlayerCounts, AnEarlierIterationMayNotChangeTheCount)
{
    const QString creatures = "Count$Valid Creature.RememberedPlayerCtrl";
    const QString sacrifice = "DB$ Sacrifice | Defined$ Remembered | Amount$ X | SacValid$ ";
    EXPECT_EQ(countOf(creatures + "/HalfUp", sacrifice + "Creature"), "repeat:Sacrifice.Amount.after-iteration")
        << "the resolver can't plan a second sacrifice after the first";
    EXPECT_EQ(countOf("Count$ValidGraveyard Card.RememberedPlayerCtrl", sacrifice + "Card"),
              "repeat:Sacrifice.Amount.after-iteration")
        << "a sacrificed card may go to the next player's graveyard";
    // The loss comes first in its own iteration, but the next player's count comes after this one's sacrifice.
    EXPECT_FALSE(planFor(kLose + " | SubAbility$ DBB", creatures,
                         {{"DBB", "DB$ Sacrifice | Defined$ Remembered | Amount$ 1 | SacValid$ Creature"}})
                     .isSupported());
    // A sacrifice, then a count in the same iteration.
    EXPECT_FALSE(planFor("DB$ Sacrifice | Defined$ Remembered | Amount$ 1 | SacValid$ Creature | SubAbility$ DBB",
                         creatures, {{"DBB", kLose}})
                     .isSupported());
    // Life may feed a static that grants flying, unless all the damage is dealt at once after the loop.
    const QString burn = "DB$ DealDamage | Defined$ Remembered | NumDmg$ X";
    const QString flyers = "Count$Valid Creature.withFlying+RememberedPlayerCtrl";
    EXPECT_FALSE(planFor(burn, flyers).isSupported());
    EXPECT_TRUE(planFor(burn, flyers, {}, kRepeat + " | DamageMap$ True").isSupported());
}

TEST(RepeatEachPlayerCounts, AnEarlierLinkMayNotChangeTheCount)
{
    const QString creatures = "Count$Valid Creature.RememberedPlayerCtrl";
    const QString tail = " | SubAbility$ DBRepeat";
    EXPECT_TRUE(
        planFor(kLose, creatures, {{"DBRepeat", kRepeat}, {"A", "DB$ GainLife | LifeAmount$ 1" + tail}}).isSupported());
    const auto plan =
        planFor(kLose, creatures, {{"DBRepeat", kRepeat}, {"A", "DB$ DestroyAll | ValidCards$ Creature" + tail}});
    EXPECT_EQ(plan.reasons, QStringList{"repeat:LoseLife.LifeAmount.after-effect"});
    // What the resolver asks, about the links it really planned.
    const auto alone = planFor(kLose, creatures);
    EXPECT_FALSE(alone.countsDisturbedBy({}));
    EXPECT_TRUE(alone.countsDisturbedBy({rules::ScriptAbility::parse("SP$ DestroyAll | ValidCards$ Creature")}));
    EXPECT_FALSE(alone.countsDisturbedBy({rules::ScriptAbility::parse("SP$ Draw | NumCards$ 1")}));
}

TEST(RepeatEachImprinted, UseImprintedOverRepeatCardsReadsTheCardsController)
{
    const QMap<QString, QString> svars{{"DBA", "DB$ LoseLife | Defined$ ImprintedController | LifeAmount$ 2"}};
    const auto plan = rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse(
            "DB$ RepeatEach | RepeatCards$ Creature | UseImprinted$ True | RepeatSubAbility$ DBA"),
        svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.useImprinted);
    EXPECT_EQ(plan.instantiateCard(3).first().param("Defined"), "RepeatEachPlayer:3");
}

TEST(RepeatEachImprinted, ImprintedAsACardAndOverPlayersStayRefused)
{
    const QMap<QString, QString> card{{"DBA", "DB$ Draw | Defined$ Imprinted | NumCards$ 1"}};
    EXPECT_FALSE(rules::RepeatEachPlan::parse(rules::ScriptAbility::parse("DB$ RepeatEach | RepeatCards$ Creature | "
                                                                          "UseImprinted$ True | RepeatSubAbility$ DBA"),
                                              card)
                     .isSupported());
    const QMap<QString, QString> who{{"DBA", "DB$ LoseLife | Defined$ ImprintedController | LifeAmount$ 2"}};
    EXPECT_FALSE(rules::RepeatEachPlan::parse(rules::ScriptAbility::parse("DB$ RepeatEach | RepeatPlayers$ Player | "
                                                                          "UseImprinted$ True | RepeatSubAbility$ DBA"),
                                              who)
                     .isSupported());
}

TEST(RepeatEachImprinted, MissingRepeatPlayersStaysRefusedWithAReason)
{
    const QMap<QString, QString> svars{{"DBA", "DB$ LoseLife | Defined$ You | LifeAmount$ 1"}};
    const auto plan = rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatTypesFrom$ Card | RepeatSubAbility$ DBA"), svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains("param:RepeatEach.RepeatTypesFrom")) << plan.reasons.join(",").toStdString();
}

// Every real script with a RepeatEach that counts the iteration player's cards. Printed; the plain ones are asserted.
TEST(RepeatEachPlayerCounts, RealScripts)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    QMap<QString, bool> clean;
    QDirIterator it(folder, {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QByteArray text = file.readAll();
        if (!text.contains("RepeatEach") || !(text.contains("RememberedPlayer") || text.contains("LifeLostThisTurn"))) {
            continue;
        }
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
        QStringList reasons;
        bool counts = false;
        for (const rules::CardFace &face : script.faces) {
            QStringList bodies = face.svars.values();
            for (const rules::ScriptAbility &line : face.abilities) {
                if (line.api == QLatin1String("RepeatEach")) {
                    for (const auto &a : rules::RepeatEachPlan::parse(line, face.svars).amounts) {
                        counts = counts || a.count;
                    }
                }
            }
            for (const QString &body : bodies) {
                const rules::ScriptAbility link = rules::ScriptAbility::parse(body);
                if (link.api == QLatin1String("RepeatEach")) {
                    for (const auto &a : rules::RepeatEachPlan::parse(link, face.svars).amounts) {
                        counts = counts || a.count;
                    }
                }
            }
            const rules::FaceSupport support = rules::checkSupport(face);
            reasons += support.vetoReasons;
            for (const auto &ability : support.abilities) {
                reasons += ability.reasons;
            }
        }
        const QString name = it.fileInfo().completeBaseName();
        clean.insert(name, counts && reasons.isEmpty());
        if (counts) {
            std::cout << name.toStdString() << ": " << (reasons.isEmpty() ? "ok" : reasons.join(", ").toStdString())
                      << "\n";
        }
    }
    for (const char *name : {"angrath_the_flame_chained", "netherborn_phalanx", "stern_judge", "stronghold_discipline",
                             "acidic_soil", "price_of_progress", "treacherous_terrain", "typhoon", "wing_storm"}) {
        EXPECT_TRUE(clean.value(name)) << name;
    }
    for (const char *name : {"deadly_tempest", "within_range", "omen_of_fire", "vonas_hunger", "zodiark_umbral_god",
                             "mjolnir_storm_hammer"}) {
        EXPECT_FALSE(clean.value(name)) << name;
    }
}
