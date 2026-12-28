// t8-774: `Each$` on a Mana line. `Produced$ Combo G W | Each$ X` is "X {G} or X {W}": one colour picked, X of it.
// Made-up cards with real line shapes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardScript scriptWith(const QString &line)
{
    return CardScript::parse(QStringLiteral("Name:N\nTypes:Creature Test\nPT:1/1\nA:") + line +
                             QStringLiteral("\nSVar:X:Count$Valid Creature.Other+YouCtrl\n"));
}
} // namespace

TEST(T8774ManaEach, ComboWithEachIsACountedColourChoice)
{
    const auto script = scriptWith(QStringLiteral("AB$ Mana | Cost$ T | Produced$ Combo G W | Each$ X"));
    ASSERT_FALSE(script.faces.isEmpty());
    const ManaAbility mana = manaAbilities(script.faces[0]).value(0);
    EXPECT_TRUE(mana.unsupported.isEmpty()) << mana.unsupported.join(' ').toStdString();
    EXPECT_TRUE(mana.counted);
    EXPECT_TRUE(mana.choose);
    EXPECT_TRUE(mana.singleColor);
    EXPECT_EQ(mana.options, QStringLiteral("GW"));
    EXPECT_TRUE(manaAbilityReasons(script.faces[0], 0).isEmpty());
}

TEST(T8774ManaEach, EachBesideAnAmountOrOtherShapeStaysManual)
{
    for (const char *line : {"AB$ Mana | Cost$ T | Produced$ Combo G W | Amount$ 2 | Each$ 2",
                             "AB$ Mana | Cost$ T | Produced$ G | Each$ X",
                             "AB$ Mana | Cost$ T | Produced$ Combo AnyDifferent | Each$ 2"}) {
        const auto script = scriptWith(QString::fromLatin1(line));
        const ManaAbility mana = manaAbilities(script.faces[0]).value(0);
        EXPECT_TRUE(mana.unsupported.contains(QStringLiteral("param:Mana.Each"))) << line;
    }
}

TEST(T8774ManaEach, StackManaWithEachStaysRefused)
{
    const QStringList reasons = checkAbilityLink(
        ScriptAbility::parse(QStringLiteral("DB$ Mana | Amount$ 2 | Each$ 2 | Produced$ Combo AnyDifferent")), false);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Mana.Each"))) << reasons.join(' ').toStdString();
}
