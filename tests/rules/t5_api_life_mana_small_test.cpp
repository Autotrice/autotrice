// LIFE-MANA-SMALL: the long-tail Forge APIs Balance, BidLife, ChangeX, ChooseEvenOdd, DrainMana,
// ExchangeLifeVariant and ExchangePower. No server handler resolves them yet, so every card using one stays manual
// (#2286), even in the shapes their parameter readers accept. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AbilitySupport abilitySupport(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];
}
} // namespace

TEST(LifeManaSmall, ApisWithoutAHandlerStayManual)
{
    const struct
    {
        const char *api;
        const char *ability;
        const char *extra;
    } cases[] = {
        {"Balance", "Balance | Valid$ Land", ""},
        {"Balance", "Balance | Zone$ Hand", ""},
        {"BidLife", "BidLife | StartBidding$ 0 | BidSubAbility$ DBLose", "SVar:DBLose:DB$ LoseLife | LifeAmount$ 1\n"},
        {"ChangeX", "ChangeX | Value$ 1", ""},
        {"ChooseEvenOdd", "ChooseEvenOdd | Defined$ You", ""},
        {"DrainMana", "DrainMana | Defined$ You", ""},
        {"ExchangeLifeVariant", "ExchangeLifeVariant | Defined$ You | Mode$ Power", ""},
        {"ExchangePower", "ExchangePower | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2", ""},
    };
    for (const auto &c : cases) {
        const AbilitySupport support = abilitySupport(c.ability, c.extra);
        EXPECT_FALSE(support.supported) << c.ability;
        EXPECT_TRUE(support.reasons.contains(QStringLiteral("api:") + QLatin1String(c.api)))
            << c.ability << ": " << support.reasons.join(QLatin1String(", ")).toStdString();
    }
}
