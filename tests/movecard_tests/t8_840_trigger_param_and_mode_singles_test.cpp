/** @file t8_840_trigger_param_and_mode_singles_test.cpp
 *  @brief Trigger params and modes that had no reader: support checks on made-up copies of the scripts.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
rules::FaceSupport supportOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    return rules::checkSupport(script.faces.first());
}

QString reasonsOf(const char *text)
{
    QStringList all;
    const rules::FaceSupport support = supportOf(text);
    for (const auto &ab : support.abilities) {
        all += ab.reasons;
    }
    return all.join(QLatin1Char(','));
}
} // namespace

// Ramses: the server keeps no record of which creatures attacked a player, so the filter stays refused.
TEST(T8840Singles, LosesGameWasAttackedByFilterStaysRefused)
{
    EXPECT_EQ(reasonsOf("Name:A\nTypes:Creature Human Assassin\nPT:4/4\n"
                        "T:Mode$ LosesGame | ValidPlayer$ Player.Other+wasAttackedThisTurnBy Assassin.YouCtrl | "
                        "TriggerZones$ Battlefield | Execute$ TrigWin\n"
                        "SVar:TrigWin:DB$ WinsGame | Defined$ You\n")
                  .toStdString(),
              "trigger-param:LosesGame.ValidPlayer");
}

TEST(T8840Singles, DelayedSpellCastTriggerMayCarryTheLinksOwnConditionCheckSVar)
{
    EXPECT_EQ(reasonsOf("Name:A\nManaCost:2 R\nTypes:Sorcery\n"
                        "A:SP$ DelayedTrigger | Execute$ EffCopy | ThisTurn$ True | Mode$ SpellCast | "
                        "ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | SubAbility$ DBEffect\n"
                        "SVar:DBEffect:DB$ DelayedTrigger | Execute$ EffCopy | ThisTurn$ True | Mode$ SpellCast | "
                        "ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | ConditionCheckSVar$ RaidTest\n"
                        "SVar:RaidTest:Count$AttackersDeclared\n"
                        "SVar:EffCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True\n")
                  .toStdString(),
              "");
}

// The runtime path (trigger offers, effect resolver) builds the stored trigger through effectTriggerLine(): it must
// drop the link's own ConditionCheckSVar gate too, or the stored Raid trigger is refused and never fires.
TEST(T8840Singles, StoredDelayedTriggerLineDropsTheLinksConditionGate)
{
    const rules::ScriptAbility line = rules::effectTriggerLine(
        QStringLiteral("DB$ DelayedTrigger | Execute$ EffCopy | ThisTurn$ True | Mode$ SpellCast | "
                       "ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | ConditionCheckSVar$ RaidTest | "
                       "ConditionSVarCompare$ GE1"));
    EXPECT_FALSE(line.has(QStringLiteral("ConditionCheckSVar")));
    EXPECT_FALSE(line.has(QStringLiteral("ConditionSVarCompare")));
    EXPECT_EQ(line.api, QStringLiteral("SpellCast"));
}
