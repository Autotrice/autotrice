/** @file t8_354_for_each_loop_bodies_smaller_keys_part_p4_test.cpp
 *  @brief T8-354 (part 4): RepeatEach bodies read the smaller keys. A `ChoosePlayer | Choices$` player list that
 *         names the iteration player (`Player.OpponentOf Remembered`) or the chain's own remembered set
 *         (`Opponent.!IsRemembered`), a `ChooseCard | ConditionDefined$ Remembered` gate in a player pass, a
 *         `ChooseCard | ControlledByPlayer$ Chooser` asking the iteration player, and a remembered pool read from
 *         a library are read instead of refused. The `Cleanup` that forgets the imprinted iteration card stays
 *         manual (the handler reads only ClearRemembered$/ClearImprinted$). Scripts are made-up cards shaped like
 *         the real ones.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport check(const QString &ability, const QString &svars = QString())
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n') + svars;
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString reasonsOf(const FaceSupport &support)
{
    if (support.abilities.isEmpty()) {
        return QStringLiteral("<no ability>");
    }
    return support.abilities[0].reasons.join(QLatin1Char(','));
}

bool has(const FaceSupport &support, const QString &reason)
{
    return !support.abilities.isEmpty() && support.abilities[0].reasons.contains(reason);
}

bool supported(const FaceSupport &support)
{
    return !support.abilities.isEmpty() && support.abilities[0].supported;
}

const QString kRepeatPlayers = QStringLiteral("RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA");
const QString kRepeatOpponents = QStringLiteral("RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBA");

} // namespace

// Bend or Break: each player separates their lands, and an opponent of theirs picks a pile.
TEST(T8_354ForEachLoopBodiesSmallerKeysPartP4, ChoosePlayerChoicesNamesOpponentsOfTheIterationPlayer)
{
    const FaceSupport support =
        check(kRepeatPlayers, QStringLiteral("SVar:DBA:DB$ ChoosePlayer | Defined$ Remembered | Choices$ "
                                             "Player.OpponentOf Remembered | AILogic$ Curse\n"));
    EXPECT_FALSE(has(support, QStringLiteral("repeat:ChoosePlayer.Choices"))) << reasonsOf(support).toStdString();
}

// Dack Fayden, Helping Hand: for each imprinted permanent, choose an opponent not chosen before and give it to
// them. The pass frames a card, so `!IsRemembered` is the chain's own set of chosen opponents; remembering the
// chosen player does not disturb the framed card read of the next link.
TEST(T8_354ForEachLoopBodiesSmallerKeysPartP4, ChoosePlayerChoicesReadsTheRealRememberedSetOverACardPass)
{
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA"),
              QStringLiteral("SVar:DBA:DB$ ChoosePlayer | Defined$ You | Choices$ Opponent.!IsRemembered | "
                             "RememberChosen$ True | SubAbility$ DBGive\n"
                             "SVar:DBGive:DB$ GainControl | Defined$ Remembered | NewController$ ChosenPlayer\n"));
    EXPECT_FALSE(has(support, QStringLiteral("repeat:ChoosePlayer.Choices"))) << reasonsOf(support).toStdString();
    EXPECT_FALSE(has(support, QStringLiteral("repeat:GainControl.Defined"))) << reasonsOf(support).toStdString();
}

// A Remembered form the pass does not supply stays refused (the pass frames nothing named RememberedLKI).
TEST(T8_354ForEachLoopBodiesSmallerKeysPartP4, ChoosePlayerChoicesWithAnotherRememberedFormStaysManual)
{
    const FaceSupport support =
        check(kRepeatPlayers, QStringLiteral("SVar:DBA:DB$ ChoosePlayer | Defined$ You | Choices$ "
                                             "Player.OpponentOf RememberedLKI\n"));
    EXPECT_TRUE(has(support, QStringLiteral("repeat:ChoosePlayer.Choices"))) << reasonsOf(support).toStdString();
}

// Rootweaver Druid: the ChooseCard is gated on the cards the search remembered. A player pass frames a player,
// not that card set, so the gate reads the chain's own memory; the pool is those remembered cards, in the
// opponent's library, so the hidden-zone restriction does not apply.
TEST(T8_354ForEachLoopBodiesSmallerKeysPartP4, ChooseCardConditionDefinedCountsTheChainsRememberedCards)
{
    const FaceSupport support = check(
        kRepeatOpponents,
        QStringLiteral("SVar:DBA:DB$ ChooseCard | Defined$ Player.IsRemembered | Choices$ "
                       "Card.IsRemembered+RememberedPlayerCtrl | ChoiceZone$ Library | Amount$ 1 | Mandatory$ True | "
                       "ConditionDefined$ Remembered | ConditionPresent$ Card | ConditionCompare$ GE1\n"));
    EXPECT_TRUE(supported(support)) << reasonsOf(support).toStdString();
}

// Gilded Ambusher: each opponent picks a permanent they control; the chooser is the iteration player.
TEST(T8_354ForEachLoopBodiesSmallerKeysPartP4, ChooseCardControlledByChooserIsTheIterationPlayer)
{
    const FaceSupport support =
        check(kRepeatOpponents,
              QStringLiteral("SVar:DBA:DB$ ChooseCard | Defined$ Remembered | Choices$ Permanent.nonLand+!token | "
                             "ControlledByPlayer$ Chooser | ChoiceZone$ Battlefield | ImprintChosen$ True | "
                             "Mandatory$ True\n"));
    EXPECT_TRUE(supported(support)) << reasonsOf(support).toStdString();
}

// A neighbour of the chooser is still not a player the iteration tracks.
TEST(T8_354ForEachLoopBodiesSmallerKeysPartP4, ChooseCardControlledByLeftStaysManual)
{
    const FaceSupport support = check(
        kRepeatOpponents, QStringLiteral("SVar:DBA:DB$ ChooseCard | Defined$ You | Choices$ Permanent | "
                                         "ControlledByPlayer$ Left | ChoiceZone$ Battlefield | Mandatory$ True\n"));
    EXPECT_TRUE(has(support, QStringLiteral("repeat:ChooseCard.ControlledByPlayer")))
        << reasonsOf(support).toStdString();
}

// Hint of Insanity: forget the imprinted iteration card unless the hand holds another card with its name. Still
// manual: the Cleanup handler reads only ClearRemembered$/ClearImprinted$, so `ForgetDefined$ Imprinted` would leave
// every revealed nonland card in the remembered set the Discard reads (they would all be discarded). The condition
// itself is read: the pass imprints the iteration card, so `sharesNameWith Imprinted` / `!IsImprinted` name it.
TEST(T8_354ForEachLoopBodiesSmallerKeysPartP4, CleanupForgettingTheImprintedIterationCardStaysManual)
{
    const FaceSupport support = check(
        QStringLiteral("RepeatEach | RepeatCards$ Card | Zone$ Hand | RepeatSubAbility$ DBA | UseImprinted$ True"),
        QStringLiteral("SVar:DBA:DB$ Cleanup | ForgetDefined$ Imprinted | ConditionZone$ Hand | ConditionPresent$ "
                       "Card.sharesNameWith Imprinted+!IsImprinted+RememberedPlayerCtrl | ConditionCompare$ EQ0\n"));
    EXPECT_TRUE(has(support, QStringLiteral("repeat:Cleanup.ForgetDefined"))) << reasonsOf(support).toStdString();
    EXPECT_FALSE(has(support, QStringLiteral("repeat:Cleanup.ConditionPresent"))) << reasonsOf(support).toStdString();
}

// Forgetting the real remembered set is a write to the chain's memory, not the pass's own card: still refused.
TEST(T8_354ForEachLoopBodiesSmallerKeysPartP4, CleanupForgettingTheRememberedSetStaysManual)
{
    const FaceSupport support = check(QStringLiteral("RepeatEach | RepeatCards$ Card | RepeatSubAbility$ DBA"),
                                      QStringLiteral("SVar:DBA:DB$ Cleanup | ForgetDefined$ Remembered\n"));
    EXPECT_TRUE(has(support, QStringLiteral("repeat:Cleanup.ForgetDefined"))) << reasonsOf(support).toStdString();
}
