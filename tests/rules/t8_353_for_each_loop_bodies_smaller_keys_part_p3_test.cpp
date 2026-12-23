/** @file t8_353_for_each_loop_bodies_smaller_keys_part_p3_test.cpp
 *  @brief T8-353 (part 3): RepeatEach bodies read the smaller keys. A ChangeType selector over the iteration
 *         player's cards is read in a player pass, a ChangeZone's DefinedPlayer/Chooser naming the imprinted card's
 *         controller is read in an imprinted pass, and a ChooseCard's pool and amount may be the iteration player's
 *         cards. Scripts are made-up cards shaped like the real ones.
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

RepeatEachPlan planFor(const QString &repeat, const QMap<QString, QString> &svars)
{
    return RepeatEachPlan::parse(ScriptAbility::parse(QStringLiteral("DB$ ") + repeat), svars);
}

const QString kRepeatPlayers = QStringLiteral("RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA");
const QString kRepeatImprinted = QStringLiteral("RepeatEach | DefinedCards$ DirectRemembered | UseImprinted$ True | "
                                                "RepeatSubAbility$ DBA");

} // namespace

TEST(T8_353ForEachLoopBodiesSmallerKeysPartP3, ChangeTypeReadsTheIterationPlayersCardsInAPlayerPass)
{
    // Warp World: the pass frames its player as the remembered one, so `RememberedPlayerOwn` names the cards that
    // player owns.
    const FaceSupport support =
        check(kRepeatPlayers,
              QStringLiteral("SVar:DBA:DB$ ChangeZoneAll | ChangeType$ Permanent.RememberedPlayerOwn | Imprint$ True | "
                             "Origin$ Battlefield | Destination$ Library | Shuffle$ True\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].reasons.contains(QStringLiteral("repeat:ChangeZoneAll.ChangeType")))
        << reasonsOf(support).toStdString();
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_353ForEachLoopBodiesSmallerKeysPartP3, ChangeTypeReadsTheIterationPlayersOwnedAndControlledCards)
{
    // The Great Aurora (`Card.RememberedPlayerOwn`) and Rootweaver Druid (`Card.IsRemembered+RememberedPlayerCtrl`):
    // each alternative of the selector names the pass player or the chain's own set.
    for (const QString &selector :
         {QStringLiteral("Card.RememberedPlayerOwn"), QStringLiteral("Card.IsRemembered+RememberedPlayerCtrl")}) {
        const FaceSupport support =
            check(kRepeatPlayers, QStringLiteral("SVar:DBA:DB$ ChangeZoneAll | ChangeType$ %1 | Origin$ Library | "
                                                 "Destination$ Battlefield\n")
                                      .arg(selector));
        ASSERT_EQ(support.abilities.size(), 1);
        EXPECT_FALSE(support.abilities[0].reasons.contains(QStringLiteral("repeat:ChangeZoneAll.ChangeType")))
            << selector.toStdString() << " => " << reasonsOf(support).toStdString();
    }
}

TEST(T8_353ForEachLoopBodiesSmallerKeysPartP3, ChangeZoneChooserAndDefinedPlayerReadTheImprintedCardController)
{
    // From the Ashes / Wave of Vitriol: the pass imprints its card, so the card's controller is the player who
    // searches and chooses.
    const FaceSupport support =
        check(kRepeatImprinted, QStringLiteral("SVar:DBA:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                                               "ChangeType$ Land.Basic | DefinedPlayer$ ImprintedController | Chooser$ "
                                               "ImprintedController | NoShuffle$ True | Optional$ True\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].reasons.contains(QStringLiteral("repeat:ChangeZone.Chooser")))
        << reasonsOf(support).toStdString();
    EXPECT_FALSE(support.abilities[0].reasons.contains(QStringLiteral("repeat:ChangeZone.DefinedPlayer")))
        << reasonsOf(support).toStdString();
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_353ForEachLoopBodiesSmallerKeysPartP3, ImprintedControllerWithoutTheImprintedPassStaysManual)
{
    // Without `UseImprinted$` the iteration card is not the imprinted one, so the word names no player of the pass.
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | DefinedCards$ DirectRemembered | RepeatSubAbility$ DBA"),
              QStringLiteral("SVar:DBA:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                             "DefinedPlayer$ ImprintedController | Chooser$ ImprintedController\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("param:ChangeZone.DefinedPlayer")))
        << reasonsOf(support).toStdString();
}

TEST(T8_353ForEachLoopBodiesSmallerKeysPartP3, ChooseCardAmountReadsTheIterationPlayersCards)
{
    // Killing Wave: the amount counts the creatures the iteration player controls, which the pass frames. The
    // count is baked for each pass like every other per-iteration amount.
    const QMap<QString, QString> svars{
        {QStringLiteral("DBA"),
         QStringLiteral("DB$ ChooseCard | Defined$ Remembered | Choices$ Creature.RememberedPlayerCtrl | MinAmount$ "
                        "0 | Amount$ Count$Valid Creature.RememberedPlayerCtrl | RememberChosen$ True")}};
    const RepeatEachPlan plan = planFor(kRepeatPlayers, svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(QLatin1Char(',')).toStdString();
    const QList<ScriptAbility> chain = plan.instantiate(2, [](const QString &) { return 3; });
    ASSERT_EQ(chain.size(), 1);
    EXPECT_EQ(chain.first().param(QStringLiteral("Amount")), QStringLiteral("3"));
}

TEST(T8_353ForEachLoopBodiesSmallerKeysPartP3, ChooseCardChoicesReadTheIterationPlayersOtherCreatures)
{
    // Season's Beatings: the random pick is among a player's creatures other than the one the pass is on
    // (`!IsRemembered` is the real remembered set, which the pass leaves alone).
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA"),
              QStringLiteral("SVar:DBA:DB$ ChooseCard | AtRandom$ True | Choices$ Creature.TargetedPlayerCtrl+!"
                             "IsRemembered | SubAbility$ DBB\n"
                             "SVar:DBB:DB$ DealDamage | DamageSource$ Remembered | NumDmg$ X | Defined$ ChosenCard\n"
                             "SVar:X:Remembered$CardPower\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].reasons.contains(QStringLiteral("repeat:ChooseCard.Choices")))
        << reasonsOf(support).toStdString();
}
