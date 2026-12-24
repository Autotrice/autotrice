/** @file train_t8_370_acting_player_reader_smaller_keys_p1_test.cpp
 *  @brief Optional$ on Scry (each player / opponent may scry), GainControl and RepeatEach, and the
 *         `Activator$ Player.EnchantedController` form: the support check no longer raises their reasons.
 *         Scripts are the Forge lines of the cards named in each test.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList faceReasons(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

QStringList linkReasons(const QString &line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(line));
}

} // namespace

// Eager Construct / Myr Custodian: "each player / each opponent may scry 1" asks each of them, not the caster.
TEST(ActingPlayerReaderSmallerKeysP1, ScryOptionalForOtherPlayersIsRead)
{
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
                  "DBScry | TriggerDescription$ x\n"
                  "SVar:DBScry:DB$ Scry | ScryNum$ 1 | Defined$ Player | Optional$ True\n")),
              QStringList{});
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
                  "TrigScry | TriggerDescription$ x\n"
                  "SVar:TrigScry:DB$ Scry | ScryNum$ 2 | SubAbility$ DBScry\n"
                  "SVar:DBScry:DB$ Scry | ScryNum$ 1 | Defined$ Opponent | Optional$ True\n")),
              QStringList{});
    // Kaya, Intangible Slayer's second ability: no ScryNum$ (scry 1).
    EXPECT_FALSE(linkReasons(QStringLiteral("DB$ Scry | Defined$ Opponent | Optional$ True"))
                     .contains(QStringLiteral("param:Scry.Optional")));
}

// A named player the server can't ask one by one (a targeted one, a card's controller) still stays manual.
TEST(ActingPlayerReaderSmallerKeysP1, ScryOptionalForOtherFormsStaysManual)
{
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Scry | Defined$ TriggeredPlayer | Optional$ True"))
                    .contains(QStringLiteral("param:Scry.Optional")));
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Scry | ValidTgts$ Player | Defined$ Opponent | Optional$ True"))
                    .contains(QStringLiteral("param:Scry.Optional")));
    EXPECT_TRUE(rules::scryAsksEachPlayer(
        rules::ScriptAbility::parse(QStringLiteral("DB$ Surveil | Defined$ Player.Opponent | Optional$ True"))));
    EXPECT_FALSE(rules::scryAsksEachPlayer(rules::ScriptAbility::parse(QStringLiteral("DB$ Scry | Optional$ True"))));
    EXPECT_FALSE(
        rules::scryAsksEachPlayer(rules::ScriptAbility::parse(QStringLiteral("DB$ Scry | Defined$ Opponent"))));
}

// Slicer, Hired Muscle: a GainControl that the controller may decline.
TEST(ActingPlayerReaderSmallerKeysP1, GainControlOptionalIsRead)
{
    EXPECT_FALSE(
        faceReasons(QStringLiteral("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Opponent | Execute$ TrigGainControl | "
                                   "TriggerZones$ Battlefield | TriggerDescription$ x\n"
                                   "SVar:TrigGainControl:DB$ GainControl | Optional$ True | NewController$ "
                                   "TriggeredPlayer | LoseControl$ EOT | Untap$ True\n"))
            .contains(QStringLiteral("param:GainControl.Optional")));
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ GainControl | Defined$ Self | Optional$ Targeted"))
                    .contains(QStringLiteral("param:GainControl.Optional")));
}

// Deceiver of Form: the caster's one "may" before the RepeatEach passes.
TEST(ActingPlayerReaderSmallerKeysP1, RepeatEachOptionalIsRead)
{
    EXPECT_FALSE(
        faceReasons(
            QStringLiteral("T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | "
                           "Execute$ CloneArmy | TriggerDescription$ x\n"
                           "SVar:CloneArmy:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Creature.YouCtrl+Other | "
                           "RepeatSubAbility$ DBCopy | Optional$ True | OptionPrompt$ Clone?\n"
                           "SVar:DBCopy:DB$ Clone | Defined$ Remembered | CloneTarget$ Imprinted | Duration$ "
                           "UntilEndOfTurn\n"))
            .contains(QStringLiteral("param:RepeatEach.Optional")));
    EXPECT_TRUE(
        faceReasons(QStringLiteral(
                        "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | Execute$ R | TriggerDescription$ x\n"
                        "SVar:R:DB$ RepeatEach | RepeatCards$ Creature.YouCtrl | RepeatSubAbility$ DBCopy | "
                        "Optional$ Targeted\n"
                        "SVar:DBCopy:DB$ Untap | Defined$ Remembered\n"))
            .contains(QStringLiteral("param:RepeatEach.Optional")));
}

// Merseine: only the controller of the enchanted creature may activate it.
TEST(ActingPlayerReaderSmallerKeysP1, EnchantedControllerActivatorIsRead)
{
    const QString line = QStringLiteral(
        "A:AB$ RemoveCounter | Activator$ Player.EnchantedController | Cost$ 1 | CounterType$ NET | CounterNum$ 1\n");
    EXPECT_FALSE(faceReasons(line).contains(QStringLiteral("param:RemoveCounter.Activator")));
    const rules::ActivationRestriction restriction = rules::ActivationRestriction::parse(
        rules::ScriptAbility::parse(QStringLiteral("AB$ RemoveCounter | Activator$ Player.EnchantedController")));
    EXPECT_EQ(restriction.activator, rules::ActivationRestriction::Activator::EnchantedController);
    EXPECT_TRUE(restriction.activatorAllows(false, false, true));
    EXPECT_FALSE(restriction.activatorAllows(true, true, false)); // the aura's own controller does not count
    EXPECT_FALSE(restriction.activatorAllows(false, false, false));
}
