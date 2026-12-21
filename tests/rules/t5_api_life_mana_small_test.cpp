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

TEST(LifeManaSmall, ChainedOrTriggeredApisStayManualToo)
{
    // The API can sit behind an otherwise supported parent, or in a trigger's Execute$ chain: the whole card is
    // manual there too, so the removal from the whitelist must hold for every link of a chain (#2286).
    for (const char *api :
         {"Balance", "BidLife", "ChangeX", "ChooseEvenOdd", "DrainMana", "ExchangeLifeVariant", "ExchangePower"}) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                                            "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBTest\n"
                                            "SVar:DBTest:DB$ %1\n")
                                 .arg(QString::fromLatin1(api));
        const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
        ASSERT_FALSE(s.abilities.isEmpty()) << api;
        EXPECT_FALSE(s.abilities[0].supported) << api;
        EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("api:") + QLatin1String(api)))
            << api << ": " << s.abilities[0].reasons.join(QLatin1String(", ")).toStdString();
    }
    // ChangeX is the X of the spell ability a trigger is about, so its natural home is a trigger's Execute$ line.
    const QString trigger =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\n"
                       "T:Mode$ SpellCast | ValidCard$ Card | Execute$ TrigChangeX\n"
                       "SVar:TrigChangeX:DB$ ChangeX | Defined$ TriggeredSpellAbility | Value$ 5\n");
    const FaceSupport t = checkSupport(CardScript::parse(trigger).faces[0]);
    ASSERT_FALSE(t.abilities.isEmpty());
    EXPECT_FALSE(t.abilities[0].supported);
    EXPECT_TRUE(t.abilities[0].reasons.contains(QStringLiteral("api:ChangeX")))
        << t.abilities[0].reasons.join(QLatin1String(", ")).toStdString();
}
