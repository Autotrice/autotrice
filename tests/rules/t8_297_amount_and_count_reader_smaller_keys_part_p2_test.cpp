// t8-297 (part 2 of 4): Amount and count reader, smaller keys. Untap Amount$ X from an SVar (Shriekwood Devourer),
// Untap TargetMin/TargetMax X paid as loyalty (Dyfed), ChangeZone NumCards$ 1 on a search (Koth, Liliana), Token
// TokenAmount from a coin-flip result. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

#define EXPECT_CLEAN(expr, ignored)                                                                                    \
    do {                                                                                                               \
        const QStringList got = (expr);                                                                                \
        EXPECT_TRUE(got.isEmpty()) << got.join(QLatin1Char(',')).toStdString();                                        \
        if (!got.isEmpty())                                                                                            \
            std::fprintf(stderr, "error: T297 %s\n", got.join(QLatin1Char(',')).toUtf8().constData());                 \
    } while (false)

namespace
{
QStringList reasonsOf(const QString &body, const QString &types = QStringLiteral("Creature Warrior"))
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:Test\nManaCost:2\nTypes:") + types +
                                                QStringLiteral("\nPT:1/1\n") + body);
    const FaceSupport support = checkSupport(script.faces.value(0));
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}
} // namespace

TEST(T8_297_AmountReader, UntapUpToXFromAttackersPower)
{
    EXPECT_CLEAN(reasonsOf(QStringLiteral(
                     "T:Mode$ AttackersDeclared | ValidAttackers$ Creature.YouCtrl | TriggerZones$ Battlefield | "
                     "Execute$ TrigUntap | TriggerDescription$ x\n"
                     "SVar:TrigUntap:DB$ Untap | UntapUpTo$ True | UntapType$ Land | Amount$ X\n"
                     "SVar:X:TriggerObjectsAttackers$GreatestCardPower\n")),
                 0);
}

TEST(T8_297_AmountReader, UntapAmountFromUnknownExpressionStaysManual)
{
    EXPECT_FALSE(reasonsOf(QStringLiteral("A:AB$ Untap | Cost$ T | UntapUpTo$ True | UntapType$ Land | Amount$ X\n"
                                          "SVar:X:Count$SomethingUnheardOf\n"))
                     .isEmpty());
}

TEST(T8_297_AmountReader, UntapXTargetsWithLoyaltyX)
{
    EXPECT_CLEAN(reasonsOf(QStringLiteral("A:AB$ Untap | Cost$ SubCounter<X/LOYALTY> | Planeswalker$ True | ValidTgts$ "
                                          "Artifact | TargetMin$ X | TargetMax$ X\n"),
                           QStringLiteral("Legendary Planeswalker Test")),
                 0);
}

TEST(T8_297_AmountReader, SearchWithNumCardsOne)
{
    EXPECT_CLEAN(
        reasonsOf(QStringLiteral("A:AB$ ChangeZone | Cost$ AddCounter<2/LOYALTY> | Origin$ Library | "
                                 "Destination$ Hand | Planeswalker$ True | NumCards$ 1 | ChangeType$ Mountain.Basic\n"),
                  QStringLiteral("Legendary Planeswalker Test")),
        0);
}

TEST(T8_297_AmountReader, SearchWithNumCardsTwoStaysManual)
{
    EXPECT_FALSE(reasonsOf(QStringLiteral("A:AB$ ChangeZone | Cost$ T | Origin$ Library | Destination$ Hand | "
                                          "NumCards$ 2 | ChangeType$ Swamp\n"))
                     .isEmpty());
}
