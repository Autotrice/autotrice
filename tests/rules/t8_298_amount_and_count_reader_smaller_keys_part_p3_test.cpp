// t8-298 (part 3 of 4): Amount and count reader, smaller keys. LoseLife with a stray NumCards$ (Baba Lysaga),
// DealDamage RememberAmount$ (Creeping Bloodsucker), Sacrifice StrictAmount$ (Giant Opportunity). Made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

#define EXPECT_CLEAN(expr, ignored)                                                                                    \
    do {                                                                                                               \
        const QStringList got = (expr);                                                                                \
        EXPECT_TRUE(got.isEmpty()) << got.join(QLatin1Char(',')).toStdString();                                        \
        if (!got.isEmpty())                                                                                            \
            std::fprintf(stderr, "error: T298 %s\n", got.join(QLatin1Char(',')).toUtf8().constData());                 \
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


TEST(T8_298_AmountReader, LoseLifeWithStrayNumCards)
{
    EXPECT_CLEAN(reasonsOf(QStringLiteral("A:AB$ LoseLife | Cost$ T | Defined$ Player.Opponent | LifeAmount$ 3 | "
                                          "NumCards$ 3 | SubAbility$ DBGain\n"
                                          "SVar:DBGain:DB$ GainLife | LifeAmount$ 3\n")),
                 0);
}

TEST(T8_298_AmountReader, DealDamageRememberAmountFeedsLaterLink)
{
    EXPECT_CLEAN(reasonsOf(QStringLiteral(
                     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigDamage | TriggerZones$ "
                     "Battlefield | TriggerDescription$ x\n"
                     "SVar:TrigDamage:DB$ DealDamage | Defined$ Opponent | NumDmg$ 1 | RememberAmount$ True | "
                     "SubAbility$ DBGainLife\n"
                     "SVar:DBGainLife:DB$ GainLife | LifeAmount$ X | SubAbility$ DBCleanup\n"
                     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                     "SVar:X:Count$RememberedNumber\n")),
                 0);
}

TEST(T8_298_AmountReader, DealDamageRememberAmountOtherValueStaysManual)
{
    EXPECT_FALSE(reasonsOf(QStringLiteral("A:AB$ DealDamage | Cost$ T | Defined$ Opponent | NumDmg$ 1 | "
                                          "RememberAmount$ Yes\n"))
                     .isEmpty());
}

TEST(T8_298_AmountReader, SacrificeStrictAmount)
{
    EXPECT_CLEAN(reasonsOf(QStringLiteral(
                               "A:SP$ Sacrifice | SacValid$ Food | Defined$ You | Amount$ 2 | Optional$ True | "
                               "StrictAmount$ True | RememberSacrificed$ True | SubAbility$ DBCleanup\n"
                               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"),
                           QStringLiteral("Sorcery")),
                 0);
}

TEST(T8_298_AmountReader, SacrificeStrictAmountOtherValueStaysManual)
{
    EXPECT_FALSE(reasonsOf(QStringLiteral("A:SP$ Sacrifice | SacValid$ Food | Defined$ You | Amount$ 2 | "
                                          "StrictAmount$ False\n"),
                           QStringLiteral("Sorcery"))
                     .isEmpty());
}
