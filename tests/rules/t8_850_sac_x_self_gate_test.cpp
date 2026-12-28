// `Sac<1/CARDNAME> Sac<X/Valid>` with `SVar:X:Count$xPaid` records the sacrificed set for Defined$ SacrificedCards.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &cost, const QString &xSvar)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:6\nTypes:Artifact\n"
                                        "A:AB$ DealDamage | Cost$ ") +
                         cost +
                         QStringLiteral(" | NumDmg$ Y | ValidTgts$ Any | SubAbility$ DBExile\n"
                                        "SVar:DBExile:DB$ ChangeZone | Defined$ SacrificedCards | Origin$ Graveyard | "
                                        "Destination$ Exile\nSVar:X:") +
                         xSvar + QStringLiteral("\nSVar:Y:Sacrificed$CardPower\n");
    QStringList all;
    for (const AbilitySupport &a : checkSupport(CardScript::parse(text).faces.value(0)).abilities) {
        all << a.reasons;
    }
    return all;
}
} // namespace

TEST(T8850SacXSelfGateTest, SelfPlusAnyNumberOfCreaturesIsRecorded)
{
    const QStringList reasons =
        reasonsOf(QStringLiteral("T Sac<1/CARDNAME> Sac<X/Creature.Other/creature>"), QStringLiteral("Count$xPaid"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:ChangeZone.SacrificedCards-without-producer")))
        << reasons.join(",").toStdString();
}

TEST(T8850SacXSelfGateTest, XThatIsNotThePaidCountStaysManual)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("T Sac<1/CARDNAME> Sac<X/Creature.Other/creature>"),
                          QStringLiteral("Count$Valid Creature"))
                    .contains(QStringLiteral("defined:ChangeZone.SacrificedCards-without-producer")));
}

TEST(T8850SacXSelfGateTest, AnyNumberWithoutTheSelfPartIsRecordedToo)
{
    EXPECT_FALSE(reasonsOf(QStringLiteral("T Sac<X/Creature.Other/creature>"), QStringLiteral("Count$xPaid"))
                     .contains(QStringLiteral("defined:ChangeZone.SacrificedCards-without-producer")));
}

TEST(T8850SacXSelfGateTest, ExtraPickPartStaysManual)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("Sac<1/CARDNAME> Sac<X/Creature.Other/creature> Discard<1/Card>"),
                          QStringLiteral("Count$xPaid"))
                    .contains(QStringLiteral("defined:ChangeZone.SacrificedCards-without-producer")));
}
