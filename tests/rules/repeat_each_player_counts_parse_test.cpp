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
    // #2200 rewrites the words in place instead of moving the player word last.
    EXPECT_EQ(countOf("Count$Valid Creature.RememberedPlayerCtrl+tapped/Times.2"),
              "Count$Valid Creature.TargetedPlayerCtrl+tapped/Times.2");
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

TEST(RepeatEachPlayerCounts, CountsTheResolverReadsPerPassAreLeftAsWritten)
{
    // #2545 (T8-439): a count the plan can't bake, but the shared amount reader can, is left in the link and read
    // while each pass is planned, with the pass player framed as the remembered one. Nothing in the chain changes
    // what these count, so each pass reads its own player's value.
    for (const char *x : {
             "Count$Valid Creature.RememberedPlayerCtrl,Land",        // an alternative about everyone
             "Count$Valid Card.IsRemembered+RememberedPlayerCtrl",    // remembered cards
             "Count$Valid Creature.RememberedPlayerCtrl+ChosenColor", // set by another link (Searing Rays)
             "Count$Valid Creature.RememberedPlayerCtrl$CardPower",   // a sum
             "Count$ValidGraveyard Card.YouOwn+RememberedPlayerCtrl", // two owners
             "RememberedLKI$Valid Card.RememberedPlayerCtrl",
         }) {
        const auto plan = planFor(kLose, x);
        ASSERT_TRUE(plan.isSupported()) << x << ": " << plan.reasons.join(",").toStdString();
        EXPECT_TRUE(plan.amounts.isEmpty()) << x << ": nothing is baked";
        const auto chain = plan.instantiate(2, [](const QString &) { return 7; });
        EXPECT_EQ(chain.first().param("LifeAmount"), "X") << x;
        EXPECT_EQ(chain.first().param("Defined"), "RepeatEachPlayer:2") << x;
    }
}

TEST(RepeatEachPlayerCounts, ACountLeftToTheResolverStillWaitsForTheIteration)
{
    // The resolver reads a count it was left while it plans each pass, before any pass runs, and plans no Sacrifice
    // after another link changed the board: a count the passes' own Sacrifice changes stays manual, as a baked one.
    const auto plan = planFor("DB$ Sacrifice | Defined$ Player.IsRemembered | SacValid$ Creature | Amount$ X",
                              "Count$Valid Creature.RememberedPlayerCtrl+ChosenColor");
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:Sacrifice.Amount.after-iteration")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachPlayerCounts, OtherCountsAreRefused)
{
    for (const char *x : {
             "Count$Valid Creature.LastTurnAttacker+RememberedPlayerCtrl", // not a word the selector knows
             "Count$Valid Creature.RememberedPlayerCtrl/Minus.Y",          // a named operand
             "Count$ValidHand Creature.RememberedPlayerCtrl",              // a hidden zone: only its size is public
         }) {
        EXPECT_EQ(countOf(x), "repeat:LoseLife.LifeAmount.expr") << x;
    }
    // Rounding a third is known math.
    EXPECT_EQ(countOf("Count$Valid Creature.RememberedPlayerCtrl/ThirdUp"),
              "Count$Valid Creature.TargetedPlayerCtrl/ThirdUp");
    // #2200: the CountExpr judges the words left over, so the others' cards are a plain count, and a hand's size is
    // public.
    EXPECT_EQ(countOf("Count$Valid Creature.!RememberedPlayerCtrl"), "Count$Valid Creature.!TargetedPlayerCtrl");
    EXPECT_EQ(countOf("Count$ValidHand Card.RememberedPlayerCtrl"), "Count$ValidHand Card.TargetedPlayerOwn");
    // #2452: creatures attacking the iteration player (Within Range) are counted with that player as the targeted
    // one; the count's board carries the targeted player's id, so the resolver can judge the attack.
    EXPECT_EQ(countOf("Count$Valid Creature.attacking RememberedPlayer"),
              "Count$Valid Creature.attacking TargetedPlayer");
    // #2200 measures a ConditionCheckSVar$ count per iteration too; a key outside the amount table is still refused.
    EXPECT_EQ(countOf("Count$Valid Creature.RememberedPlayerCtrl",
                      "DB$ LoseLife | Defined$ Remembered | LifeAmount$ 1 | ConditionCheckSVar$ X"),
              "Count$Valid Creature.TargetedPlayerCtrl");
    EXPECT_EQ(countOf("Count$Valid Creature.RememberedPlayerCtrl", "DB$ Pump | Defined$ Self | NumAtt$ X"),
              "repeat:Pump.NumAtt.expr")
        << "only amounts are replaced";
    EXPECT_FALSE(planFor("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBB", "Number$1").isSupported());
}

TEST(RepeatEachPlayerCounts, AnEarlierIterationMayNotChangeTheCount)
{
    const QString creatures = "Count$Valid Creature.RememberedPlayerCtrl";
    const QString sacrifice = "DB$ Sacrifice | Defined$ Remembered | Amount$ X | SacValid$ ";
    // #2801: each pass sacrifices only its own player's creatures, so the next player's count still holds.
    EXPECT_EQ(countOf(creatures + "/HalfUp", sacrifice + "Creature"), "Count$Valid Creature.TargetedPlayerCtrl/HalfUp");
    EXPECT_EQ(countOf(creatures, "DB$ Sacrifice | Defined$ You | Amount$ X | SacValid$ Creature"),
              "repeat:Sacrifice.Amount.after-iteration")
        << "the caster's creatures may be counted by a later pass";
    EXPECT_EQ(countOf("Count$ValidGraveyard Card.RememberedPlayerCtrl", sacrifice + "Card"),
              "repeat:Sacrifice.Amount.after-iteration")
        << "a sacrificed card may go to the next player's graveyard";
    // The loss comes first in its own iteration, and the sacrifice after it takes only that player's creatures.
    EXPECT_TRUE(planFor(kLose + " | SubAbility$ DBB", creatures,
                        {{"DBB", "DB$ Sacrifice | Defined$ Remembered | Amount$ 1 | SacValid$ Creature"}})
                    .isSupported());
    // A sacrifice, then a count in the same iteration.
    EXPECT_FALSE(planFor("DB$ Sacrifice | Defined$ Remembered | Amount$ 1 | SacValid$ Creature | SubAbility$ DBB",
                         creatures, {{"DBB", kLose}})
                     .isSupported());
    // Life may feed a static that grants flying, unless all the damage is dealt at once after the loop. (#2239 lets a
    // pass write its own player's board, so the damage goes to a player the iteration doesn't name.)
    const QString burn = "DB$ DealDamage | Defined$ You | NumDmg$ X";
    const QString flyers = "Count$Valid Creature.withFlying+RememberedPlayerCtrl";
    EXPECT_FALSE(planFor(burn, flyers).isSupported());
    EXPECT_TRUE(planFor(burn, flyers, {}, kRepeat + " | DamageMap$ True").isSupported());
}

// #2916: the amount's own link is checked too, since every pass is counted before the first one runs.
TEST(RepeatEachPlayerCounts, TheCountsOwnLinkMayNotChangeALaterPassesCount)
{
    const QString creatures = "Count$Valid Creature.RememberedPlayerCtrl";
    const QString graves = "Count$ValidGraveyard Card.RememberedPlayerCtrl";
    const QString token = "DB$ Token | TokenAmount$ X | TokenScript$ c_1_1_g_cat | TokenOwner$ ";
    EXPECT_EQ(countOf(creatures, token + "You"), "repeat:Token.TokenAmount.after-iteration")
        << "the caster's own pass may come later";
    EXPECT_EQ(countOf(creatures, token + "Remembered"), "Count$Valid Creature.TargetedPlayerCtrl");
    EXPECT_EQ(countOf(graves, "DB$ Discard | Defined$ You | NumCards$ X | Mode$ TgtChoose"),
              "repeat:Discard.NumCards.after-iteration");
    // Over cards, several iteration cards may have the same controller.
    const auto cards = planFor("DB$ Sacrifice | Defined$ RememberedController | SacValid$ Creature | Amount$ X",
                               creatures, {}, "DB$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA");
    EXPECT_TRUE(cards.reasons.contains(QStringLiteral("repeat:Sacrifice.Amount.after-iteration")))
        << cards.reasons.join(",").toStdString();
}

TEST(RepeatEachPlayerCounts, AChosenNumbersBoundIsNotChangedByTheChoice)
{
    const QString choose = "DB$ ChooseNumber | Defined$ Player.IsRemembered | Min$ 0 | Max$ X";
    const QString graves = "Count$ValidGraveyard Card.RememberedPlayerCtrl";
    EXPECT_EQ(countOf(graves, choose), "TargetedPlayer$ValidGraveyard Card.YouOwn");
    EXPECT_EQ(countOf("Count$Valid Creature.RememberedPlayerCtrl", choose), "Count$Valid Creature.TargetedPlayerCtrl");
    // Another link of the pass may still fill the next player's graveyard.
    const auto plan = planFor(choose + " | SubAbility$ DBB", graves,
                              {{"DBB", "DB$ Sacrifice | Defined$ Remembered | Amount$ 1 | SacValid$ Creature"}});
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:ChooseNumber.Max.after-iteration")))
        << plan.reasons.join(",").toStdString();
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

TEST(RepeatEachImprinted, ImprintedSelectorOverCardsAndImprintedOverPlayersStayRefused)
{
    // #2415 reads `Defined$ Imprinted` as the iteration card (the Draw link's own check still refuses a card there,
    // defined:Draw.Imprinted). A selector is not read that way (#2656): the handlers match IsImprinted against the
    // cards stored on the source, not the iteration card. Over players there is no iteration card to name.
    const QMap<QString, QString> card{{"DBA", "DB$ DestroyAll | ValidCards$ Creature.IsImprinted"}};
    const auto selector = rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse(
            "DB$ RepeatEach | RepeatCards$ Creature | UseImprinted$ True | RepeatSubAbility$ DBA"),
        card);
    EXPECT_TRUE(selector.reasons.contains("repeat:DestroyAll.ValidCards")) << selector.reasons.join(",").toStdString();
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
    // #2514 reads RepeatTypesFrom$ as a loop source; a pool it cannot read names itself.
    EXPECT_TRUE(plan.reasons.contains("param:RepeatEach.RepeatTypesFrom:Card")) << plan.reasons.join(",").toStdString();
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
                             "acidic_soil", "price_of_progress", "treacherous_terrain", "typhoon", "wing_storm",
                             "within_range", "vonas_hunger", "zodiark_umbral_god"}) {
        EXPECT_TRUE(clean.value(name)) << name;
    }
    for (const char *name : {"deadly_tempest", "omen_of_fire", "mjolnir_storm_hammer"}) {
        EXPECT_FALSE(clean.value(name)) << name;
    }
}
