// T6-EXPR-BUILTIN-AMOUNTS: amounts on the built-in APIs (Draw, GainLife, LoseLife, Pump, PutCounter, Token) are read
// through the shared amount reader, so a shape the server computes must not be refused by the support check.
// Scripts are made-up cards in Forge's syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList faceReasons(const QString &text)
{
    QStringList out;
    for (const CardFace &face : CardScript::parse(text).faces) {
        for (const AbilitySupport &ability : checkSupport(face).abilities) {
            out.append(ability.reasons);
        }
    }
    return out;
}

QString card(const QString &lines)
{
    return QStringLiteral("Name:Test Card\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n") + lines;
}
} // namespace

// SPAWNER-REF: a reflex link's Execute chain runs on the spawner's record, so `Spawner>`-prefixed trigger values
// read what the spawning trigger supplied (the prefix is a namespace, not another count).
TEST(T6ExprBuiltinAmounts, SpawnerPrefixedTriggerAmountIsRead)
{
    const QString text =
        card(QStringLiteral("T:Mode$ LifeGained | ValidPlayer$ You | Execute$ TrigPay\n"
                            "SVar:TrigPay:AB$ ImmediateTrigger | Cost$ G | Execute$ TrigPump\n"
                            "SVar:TrigPump:DB$ Pump | ValidTgts$ Creature | NumAtt$ +Spawner>TriggerCount$LifeAmount | "
                            "NumDef$ +Spawner>TriggerCount$LifeAmount\n"));
    const QStringList reasons = faceReasons(text);
    EXPECT_FALSE(reasons.contains(QStringLiteral("expr:Pump.NumAtt"))) << reasons.join(' ').toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("expr:Pump.NumDef"))) << reasons.join(' ').toStdString();
}

TEST(T6ExprBuiltinAmounts, SpawnerPrefixDoesNotInventATriggerValue)
{
    // The spawning trigger is a life gain: it fills no damage amount, so the prefixed name stays refused.
    const QString text = card(
        QStringLiteral("T:Mode$ LifeGained | ValidPlayer$ You | Execute$ TrigPay\n"
                       "SVar:TrigPay:AB$ ImmediateTrigger | Cost$ G | Execute$ TrigPump\n"
                       "SVar:TrigPump:DB$ Pump | ValidTgts$ Creature | NumAtt$ +Spawner>TriggerCount$DamageAmount\n"));
    EXPECT_TRUE(faceReasons(text).contains(QStringLiteral("expr:Pump.NumAtt")));
    // And a count the server cannot read is still named, not hidden by the prefix.
    const QString missing =
        card(QStringLiteral("T:Mode$ LifeGained | ValidPlayer$ You | Execute$ TrigPay\n"
                            "SVar:TrigPay:AB$ ImmediateTrigger | Cost$ G | Execute$ TrigPump\n"
                            "SVar:TrigPump:DB$ Pump | ValidTgts$ Creature | NumAtt$ +Spawner>Count$NoSuchThing\n"));
    EXPECT_TRUE(faceReasons(missing).contains(QStringLiteral("count:NoSuchThing")));
}

// THIS-TARGETED-PLAYER: `ThisTargetedPlayer$` names the player this link targets, which the `TargetedPlayer$` counts
// read, so its hand, life and permanents are computable when the link has an arrow to that player.
TEST(T6ExprBuiltinAmounts, ThisTargetedPlayerCountsAreRead)
{
    const QStringList discard = faceReasons(card(QStringLiteral(
        "A:SP$ Discard | ValidTgts$ Opponent | NumCards$ ThisTargetedPlayer$CardsInHand/HalfUp | Mode$ TgtChoose\n")));
    EXPECT_FALSE(discard.contains(QStringLiteral("expr:Discard.NumCards"))) << discard.join(' ').toStdString();

    const QStringList life = faceReasons(card(
        QStringLiteral("A:SP$ LoseLife | ValidTgts$ Opponent | LifeAmount$ ThisTargetedPlayer$LifeTotal/HalfUp\n")));
    EXPECT_FALSE(life.contains(QStringLiteral("expr:LoseLife.LifeAmount"))) << life.join(' ').toStdString();

    const QStringList sacrifice = faceReasons(card(QStringLiteral(
        "A:SP$ Sacrifice | ValidTgts$ Opponent | Amount$ ThisTargetedPlayer$Valid Creature.YouCtrl/HalfUp | "
        "SacValid$ Creature | Mode$ TgtChoose\n")));
    EXPECT_FALSE(sacrifice.contains(QStringLiteral("expr:Sacrifice.Amount"))) << sacrifice.join(' ').toStdString();
}

TEST(T6ExprBuiltinAmounts, ThisTargetedPlayerKeepsUnknownPropertiesManual)
{
    const QStringList reasons = faceReasons(card(QStringLiteral(
        "A:SP$ Discard | ValidTgts$ Opponent | NumCards$ ThisTargetedPlayer$NoSuchProperty | Mode$ TgtChoose\n")));
    EXPECT_FALSE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

// UNTAP-ALL-AMOUNT: an UntapAll offer is a batch, and the number of matching untapped permanents is exactly the
// TriggerCount$Amount the effect reads.
TEST(T6ExprBuiltinAmounts, UntapAllBatchCountIsRead)
{
    const QStringList reasons = faceReasons(card(QStringLiteral(
        "T:Mode$ UntapAll | TriggerZones$ Battlefield | ValidCards$ Permanent | ValidPlayer$ You | Phase$ Untap | "
        "PlayerTurn$ True | Execute$ TrigPutCounter\n"
        "SVar:TrigPutCounter:DB$ PutCounter | CounterType$ TIME | CounterNum$ X\n"
        "SVar:X:TriggerCount$Amount\n")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("expr:PutCounter.CounterNum"))) << reasons.join(' ').toStdString();
}

TEST(T6ExprBuiltinAmounts, SingleUntapTriggerHasNoBatchAmount)
{
    // One permanent becoming untapped carries no amount: the count stays manual there.
    const QStringList reasons =
        faceReasons(card(QStringLiteral("T:Mode$ Untaps | ValidCard$ Permanent.YouCtrl | Execute$ TrigPutCounter\n"
                                        "SVar:TrigPutCounter:DB$ PutCounter | CounterType$ TIME | CounterNum$ X\n"
                                        "SVar:X:TriggerCount$Amount\n")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("expr:PutCounter.CounterNum")));
}

// The shapes that need a value the server does not keep yet stay manual (a later slice, not a silent lie).
TEST(T6ExprBuiltinAmounts, CostAndFlipCoinResultsStayManual)
{
    // CostCountersRemoved is filled by the cost payment, not by the script's SVars.
    const QStringList counters = faceReasons(
        card(QStringLiteral("A:AB$ GainLife | Cost$ T SubCounter<All/ELIXIR> | Defined$ You | LifeAmount$ X\n"
                            "SVar:X:SVar$CostCountersRemoved/Twice\n")));
    EXPECT_TRUE(counters.contains(QStringLiteral("expr:GainLife.LifeAmount"))) << counters.join(' ').toStdString();
    // A flip's win count is not stored under `Wins`.
    const QStringList wins = faceReasons(card(QStringLiteral(
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigFlip\n"
        "SVar:TrigFlip:DB$ FlipCoin | FlipUntilYouLose$ True | WinSubAbility$ DBPutCounter\n"
        "SVar:DBPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ Wins\n")));
    EXPECT_TRUE(wins.contains(QStringLiteral("expr:PutCounter.CounterNum"))) << wins.join(' ').toStdString();
}
