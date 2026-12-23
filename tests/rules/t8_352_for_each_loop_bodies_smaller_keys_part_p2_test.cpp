/** @file t8_352_for_each_loop_bodies_smaller_keys_part_p2_test.cpp
 *  @brief T8-352 (part 2): RepeatEach bodies read the smaller keys. A condition gate on the iteration card is left
 *         to the link's own check, `DefinedCards$ Imprinted` is the imprinted pass's card, and a player-stat amount
 *         on a later link is read when no earlier link of the pass writes that stat. Scripts are made-up cards
 *         shaped like the real ones.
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

} // namespace

TEST(T8_352ForEachLoopBodiesSmallerKeysPartP2, ConditionGateOnTheIterationCardIsReadInACardPass)
{
    // Corrosion: the gate counts the rust counters of the card the pass is on, which the pass frames as
    // `Remembered`; the Destroy link's own check reads the expression.
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | RepeatCards$ Artifact | RepeatSubAbility$ DBA"),
              QStringLiteral("SVar:DBA:DB$ Destroy | Defined$ Remembered | ConditionCheckSVar$ RememberedCMC | "
                             "ConditionSVarCompare$ GEX | NoRegen$ True\n"
                             "SVar:RememberedCMC:Remembered$CardCounters.RUST\n"
                             "SVar:X:Remembered$CardManaCost\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].reasons.contains(QStringLiteral("repeat:Destroy.ConditionCheckSVar")))
        << reasonsOf(support).toStdString();
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_352ForEachLoopBodiesSmallerKeysPartP2, DefinedCardsImprintedIsTheIterationCardInAnImprintedPass)
{
    // Sirocco: the pass imprints its card, so `DefinedCards$ Imprinted` names it and the Discard handler reads it.
    const QString repeat = QStringLiteral("RepeatEach | UseImprinted$ True | RepeatCards$ %1 | Zone$ Hand | "
                                          "RepeatSubAbility$ DBA");
    const QString body = QStringLiteral("SVar:DBA:DB$ Discard | DefinedCards$ Imprinted | Mode$ Defined\n");
    const FaceSupport support = check(repeat.arg(QStringLiteral("Card.Instant+Blue")), body);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
    // Sirocco's own pool is the revealed cards. The resolver picks the pool before the reveal has remembered them and
    // refuses (#2586), so the loop stays manual, for that reason alone.
    const FaceSupport onMemory = check(repeat.arg(QStringLiteral("Card.IsRemembered+Instant+Blue")), body);
    ASSERT_EQ(onMemory.abilities.size(), 1);
    EXPECT_FALSE(onMemory.abilities[0].supported);
    EXPECT_EQ(onMemory.abilities[0].reasons, QStringList{QStringLiteral("param:RepeatEach.RepeatCards:memory")});
}

TEST(T8_352ForEachLoopBodiesSmallerKeysPartP2, PlayerStatAfterALinkThatDoesNotWriteItIsRead)
{
    // Pox: the discard's hand-size amount comes after the life loss, which writes only life. Both numbers are
    // worked out when the pass is planned, so neither is stale.
    const QMap<QString, QString> svars{
        {QStringLiteral("DBA"),
         QStringLiteral("DB$ LoseLife | LifeAmount$ A | Defined$ Player.IsRemembered | SubAbility$ DBB")},
        {QStringLiteral("DBB"), QStringLiteral("DB$ Discard | NumCards$ C | Defined$ Player.IsRemembered")},
        {QStringLiteral("A"), QStringLiteral("PlayerCountRemembered$LifeTotal/HalfUp")},
        {QStringLiteral("C"), QStringLiteral("PlayerCountRemembered$CardsInHand/HalfDown")}};
    const RepeatEachPlan plan = planFor(kRepeatPlayers, svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(QLatin1Char(',')).toStdString();
    const QList<ScriptAbility> chain = plan.instantiate(2, [](const QString &stat) {
        return stat == QLatin1String("LifeTotal") ? 20 : stat == QLatin1String("CardsInHand") ? 7 : 0;
    });
    ASSERT_EQ(chain.size(), 2);
    // HalfUp is half rounded up (10 of 20), HalfDown half rounded down (3 of 7).
    EXPECT_EQ(chain.at(0).param(QStringLiteral("LifeAmount")), QStringLiteral("10"));
    EXPECT_EQ(chain.at(1).param(QStringLiteral("NumCards")), QStringLiteral("3"));
}

TEST(T8_352ForEachLoopBodiesSmallerKeysPartP2, PlayerStatAfterALinkThatWritesItStaysManual)
{
    // A discard before the hand-size read changes the hand the pass already counted: the amount would be stale.
    const QMap<QString, QString> svars{
        {QStringLiteral("DBA"), QStringLiteral("DB$ Discard | NumCards$ 1 | Defined$ Player.IsRemembered | "
                                               "SubAbility$ DBB")},
        {QStringLiteral("DBB"), QStringLiteral("DB$ Discard | NumCards$ C | Defined$ Player.IsRemembered")},
        {QStringLiteral("C"), QStringLiteral("PlayerCountRemembered$CardsInHand/HalfDown")}};
    const RepeatEachPlan plan = planFor(kRepeatPlayers, svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:Discard.NumCards.after-effect")))
        << plan.reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8_352ForEachLoopBodiesSmallerKeysPartP2, UnlessPayerTargetedReadsTheChainsParentTarget)
{
    // Sirocco: the discard's payer is the player the earlier link targeted, kept as the parent target of the pass.
    const QMap<QString, QString> svars{
        {QStringLiteral("DBA"), QStringLiteral("DB$ Discard | DefinedCards$ Imprinted | Mode$ Defined | "
                                               "UnlessCost$ PayLife<4> | UnlessPayer$ Targeted")}};
    // Over a pool the loop can read: the body's links are only checked once the loop itself is supported, and Sirocco's
    // own pool (the revealed cards) is not (#2586).
    const ScriptAbility repeat =
        ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Card.Instant+Blue | "
                                            "Zone$ Hand | RepeatSubAbility$ DBA"));
    EXPECT_TRUE(checkAbilityLink(repeat, false, &svars, {}, false)
                    .join(QLatin1Char(','))
                    .contains(QStringLiteral("unless:payer:Targeted")));
    EXPECT_FALSE(checkAbilityLink(repeat, false, &svars, {}, true)
                     .join(QLatin1Char(','))
                     .contains(QStringLiteral("unless:payer:Targeted")));
}

TEST(T8_352ForEachLoopBodiesSmallerKeysPartP2, FlipCoinFlipperStillNamesNoReadablePlayer)
{
    // Mana Clash / Whimsy: the flipper is the pass player, but the server flips for the link's controller and
    // records the result there, so the form stays manual until it records the pass player as the flipper.
    const FaceSupport support =
        check(kRepeatPlayers, QStringLiteral("SVar:DBA:DB$ FlipCoin | Flipper$ Remembered | NoCall$ True | "
                                             "TailsSubAbility$ DBT\n"
                                             "SVar:DBT:DB$ GainLife | LifeAmount$ 1\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("repeat:FlipCoin.Flipper")))
        << reasonsOf(support).toStdString();
}
