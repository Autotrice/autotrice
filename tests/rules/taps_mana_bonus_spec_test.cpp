// TapsForMana bonus: `Static$ True` triggers whose Mana effect is `Produced$ Any` / `Combo Any` are read by
// manaBonuses as a picked colour; other produced forms and SubAbility stay unsupported.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>

using namespace rules;

namespace
{
CardScript script(const QString &produced, const QString &extraEffect = QString())
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact\n"
                                            "T:Mode$ TapsForMana | ValidCard$ Land | Activator$ You | Execute$ M | "
                                            "Static$ True\n"
                                            "SVar:M:DB$ Mana | Produced$ ") +
                             produced + extraEffect + QLatin1Char('\n'));
}

ManaBonus bonusOf(const QString &produced, const QString &extra = QString())
{
    const CardScript s = script(produced, extra);
    const QList<ManaBonus> bonuses = manaBonuses(s.faces[0]);
    EXPECT_EQ(bonuses.size(), 1);
    return bonuses.value(0);
}

} // namespace

TEST(TapsManaBonusSpecTest, AnyIsAPickedColour)
{
    for (const char *p : {"Any", "Combo Any"}) {
        const ManaBonus b = bonusOf(QString::fromLatin1(p));
        EXPECT_TRUE(b.anyColor) << p;
        EXPECT_TRUE(b.unsupported.isEmpty()) << p;
        EXPECT_TRUE(b.fixed.isEmpty()) << p;
    }
}

TEST(TapsManaBonusSpecTest, FixedStaysFixed)
{
    const ManaBonus b = bonusOf(QStringLiteral("B"));
    EXPECT_FALSE(b.anyColor);
    EXPECT_EQ(b.fixed, QStringLiteral("B"));
    EXPECT_TRUE(b.unsupported.isEmpty());
}

TEST(TapsManaBonusSpecTest, OtherChoicesAndAmountsStayUnsupported)
{
    // `Chosen` is read: one mana of the colour the permanent chose.
    const ManaBonus chosen = bonusOf(QStringLiteral("Chosen"));
    EXPECT_FALSE(chosen.anyColor);
    EXPECT_TRUE(chosen.chosenColor);
    EXPECT_TRUE(chosen.unsupported.isEmpty());
    for (const char *p : {"Combo W U", "Combo AnyDifferent", "Combo ColorIdentity"}) {
        const ManaBonus b = bonusOf(QString::fromLatin1(p));
        EXPECT_FALSE(b.anyColor) << p;
        EXPECT_FALSE(b.unsupported.isEmpty()) << p;
    }
    // `Any` reads Amount$ as the number of picked colours.
    const ManaBonus two = bonusOf(QStringLiteral("Any"), QStringLiteral(" | Amount$ 2"));
    EXPECT_TRUE(two.anyColor);
    EXPECT_EQ(two.anyColorAmount, 2);
    EXPECT_TRUE(two.unsupported.isEmpty());
}

TEST(TapsManaBonusSpecTest, SubAbilityStaysUnsupported)
{
    const ManaBonus b = bonusOf(QStringLiteral("Any"), QStringLiteral(" | SubAbility$ Other"));
    EXPECT_TRUE(b.unsupported.contains(QStringLiteral("param:Mana.SubAbility")));
}
