// t8-126 Amount and count reader: Amount.
// Every `Amount$` value goes through the shared CountExpr reader. A literal `Amount$` beside an effect's own count
// key is read only when it names the same number that effect will use; an `Amount$` an effect does not read stays
// manual. Scripts are made-up cards shaped like the ones the coverage dump lists.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport supportOf(const QString &body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + body + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QStringList reasonsOf(const QString &body)
{
    const FaceSupport support = supportOf(body);
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

bool supported(const QString &body)
{
    const FaceSupport support = supportOf(body);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(","));
}

} // namespace

// A count the shared reader understands stays readable through a die's Amount$, and through a coin's.
TEST(AmountReaderTest, DiceAndCoinAmountsReadComputedCounts)
{
    const QString dice = QStringLiteral("A:AB$ RollDice | Cost$ 1 T | Amount$ X | Sides$ 6\n"
                                        "SVar:X:Count$Valid Creature.YouCtrl\n");
    EXPECT_FALSE(reasonsOf(dice).contains(QStringLiteral("param:RollDice.Amount")))
        << joined(reasonsOf(dice)).toStdString();

    const QString coin = QStringLiteral("A:SP$ ChooseNumber | Defined$ You | Min$ 1 | Max$ 5 | SubAbility$ DBFlip\n"
                                        "SVar:DBFlip:DB$ FlipCoin | Amount$ X | WinSubAbility$ DBWin | LoseSubAbility$ DBLose\n"
                                        "SVar:X:Count$ChosenNumber\n"
                                        "SVar:DBWin:DB$ Draw | NumCards$ 1\n"
                                        "SVar:DBLose:DB$ LoseLife | LifeAmount$ 1\n");
    EXPECT_FALSE(reasonsOf(coin).contains(QStringLiteral("param:FlipCoin.Amount")))
        << joined(reasonsOf(coin)).toStdString();
}

// Luck Bobblehead: X is the Bobbleheads you control. Still manual: the shared subtype list has no Bobblehead word.
TEST(AmountReaderTest, BobbleheadSubtypeCountStaysManual)
{
    const QString body =
        QStringLiteral("A:AB$ RollDice | Cost$ 1 T | Amount$ X | Sides$ 6 | MaxRollsResults$ True | EvenOddResults$ True\n"
                       "SVar:X:Count$Valid Card.Bobblehead+YouCtrl\n");
    EXPECT_TRUE(reasonsOf(body).contains(QStringLiteral("param:RollDice.Amount")))
        << joined(reasonsOf(body)).toStdString();
}

// The Tenth Doctor: "Time travel three times." A positive literal Amount$ is the number of passes.
TEST(AmountReaderTest, TimeTravelLiteralAmountIsRead)
{
    const QString body = QStringLiteral("A:AB$ TimeTravel | Cost$ 7 | Amount$ 3 | SorcerySpeed$ True\n");
    EXPECT_TRUE(supported(body)) << joined(reasonsOf(body)).toStdString();
}

TEST(AmountReaderTest, TimeTravelAmountMustBeAPositiveLiteral)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("A:SP$ TimeTravel | Amount$ 0"))
                    .contains(QStringLiteral("param:TimeTravel.Amount")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("A:SP$ TimeTravel | Amount$ X\nSVar:X:Count$Valid Creature.YouCtrl"))
                    .contains(QStringLiteral("param:TimeTravel.Amount")));
}

// Broodcaller Scourge / Candela / Emergency Powers: `Amount$ 1` beside `ChangeNum$ 1`.
TEST(AmountReaderTest, ChangeZoneAmountMatchingChangeNumIsRead)
{
    const QString withChangeNum = QStringLiteral("A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | "
                                                 "Amount$ 1 | ChangeType$ Creature | ChangeNum$ 1");
    EXPECT_FALSE(reasonsOf(withChangeNum).contains(QStringLiteral("param:ChangeZone.Amount")))
        << joined(reasonsOf(withChangeNum)).toStdString();
    const QString defaultChangeNum =
        QStringLiteral("A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | Amount$ 1 | ChangeType$ Creature");
    EXPECT_FALSE(reasonsOf(defaultChangeNum).contains(QStringLiteral("param:ChangeZone.Amount")))
        << joined(reasonsOf(defaultChangeNum)).toStdString();
}

// Candela: the ChangeZone is granted by a continuous ability (AddAbility$), read by the same check.
TEST(AmountReaderTest, GrantedChangeZoneAmountMatchingChangeNumIsRead)
{
    const QString body = QStringLiteral(
        "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ ABZone\n"
        "SVar:ABZone:AB$ ChangeZone | Cost$ 1 | Origin$ Hand | Destination$ Battlefield | Amount$ 1 | "
        "ChangeType$ Creature | ChangeNum$ 1\n");
    EXPECT_FALSE(reasonsOf(body).contains(QStringLiteral("granted:param:ChangeZone.Amount")))
        << joined(reasonsOf(body)).toStdString();
}

TEST(AmountReaderTest, ChangeZoneAmountDifferingFromChangeNumStaysManual)
{
    const QString body = QStringLiteral("A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | "
                                        "Amount$ 3 | ChangeType$ Creature | ChangeNum$ 1");
    EXPECT_TRUE(reasonsOf(body).contains(QStringLiteral("param:ChangeZone.Amount")))
        << joined(reasonsOf(body)).toStdString();
    const QString noChangeNum =
        QStringLiteral("A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | Amount$ 2 | ChangeType$ Creature");
    EXPECT_TRUE(reasonsOf(noChangeNum).contains(QStringLiteral("param:ChangeZone.Amount")))
        << joined(reasonsOf(noChangeNum)).toStdString();
}

// Spire Phantasm: `Draw | Amount$ 1` is the default one card; a different Amount is not what Draw does.
TEST(AmountReaderTest, DrawAmountOneIsTheDefaultNumCards)
{
    EXPECT_TRUE(supported(QStringLiteral("A:SP$ Draw | Amount$ 1")));
}

TEST(AmountReaderTest, DrawAmountDifferingFromNumCardsStaysManual)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("A:SP$ Draw | Amount$ 3")).contains(QStringLiteral("param:Draw.Amount")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("A:SP$ Draw | Amount$ 1 | NumCards$ 2"))
                    .contains(QStringLiteral("param:Draw.Amount")));
}

// Martyrdom's Effect (the redirect amount) and Tovolar's SetState (the Choices pick) read Amount their own way:
// both stay manual.
TEST(AmountReaderTest, EffectAmountStaysManual)
{
    const QString body = QStringLiteral(
        "A:AB$ Effect | Cost$ 0 | ValidTgts$ Creature,Planeswalker,Player | Amount$ 1 | "
        "ReplacementEffects$ DamageEvent | Duration$ UntilHostLeavesPlayOrEOT | RememberObjects$ Targeted | "
        "ImprintCards$ Self | ExileOnMoved$ Battlefield\n"
        "SVar:DamageEvent:Event$ DamageDone | IsPresent$ Card.IsImprinted+Creature | "
        "ValidTarget$ Player.IsRemembered,Card.IsRemembered | ReplaceWith$ DamageEventDmg | DamageTarget$ Imprinted\n"
        "SVar:DamageEventDmg:DB$ ReplaceSplitDamage | DamageTarget$ Imprinted\n");
    EXPECT_TRUE(reasonsOf(body).contains(QStringLiteral("param:Effect.Amount")))
        << joined(reasonsOf(body)).toStdString();
}

TEST(AmountReaderTest, SetStateAmountStaysManual)
{
    const QString body = QStringLiteral(
        "A:SP$ SetState | MinAmount$ 0 | Amount$ X | Choices$ Human.Werewolf+YouCtrl+CanTransform | "
        "ChoiceTitle$ Choose any number of Human Werewolves you control | Mode$ Transform\n"
        "SVar:X:Count$Valid Human.Werewolf+YouCtrl+CanTransform\n");
    EXPECT_TRUE(reasonsOf(body).contains(QStringLiteral("param:SetState.Amount")))
        << joined(reasonsOf(body)).toStdString();
}
