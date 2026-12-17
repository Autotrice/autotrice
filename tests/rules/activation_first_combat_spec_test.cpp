// P3d2: ActivationFirstCombat tells a second combat from the first (38 cards)
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ActivationFirstCombatSpecTest, FirstCombatWithListedPhasesIsAutomated)
{
    EXPECT_TRUE(supported("GainLife | LifeAmount$ 2 | ActivationPhases$ Upkeep->Declare Blockers | "
                          "ActivationFirstCombat$ True"));
}

TEST(ActivationFirstCombatSpecTest, FirstCombatWithoutPhasesStaysManual)
{
    EXPECT_FALSE(supported("GainLife | LifeAmount$ 2 | ActivationFirstCombat$ True"));
}

TEST(ActivationFirstCombatSpecTest, CombatCountStartsAtZero)
{
    EXPECT_EQ(TurnHistory().combatsBegun, 0);
}
