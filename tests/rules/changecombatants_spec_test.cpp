// ChangeCombatants: change what an attacker attacks
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line))).isEmpty();
}
} // namespace

TEST(ChangecombatantsSpecTest, SelfReselectsAnOpponent)
{
    EXPECT_TRUE(supported("DB$ ChangeCombatants | Defined$ Self | Attacking$ Player.OpponentOf CardController"));
}

TEST(ChangecombatantsSpecTest, TargetedAttackerPicksNewDefender)
{
    EXPECT_TRUE(supported("DB$ ChangeCombatants | ValidTgts$ Creature.attacking | Attacking$ True"));
    EXPECT_TRUE(supported("DB$ ChangeCombatants | ValidTgts$ Creature.attacking | TgtPrompt$ Select target attacking "
                          "creature | Attacking$ True"));
}

TEST(ChangecombatantsSpecTest, UnsupportedFormsStayManual)
{
    // A card made earlier in the chain (Kari Zev's conjured Ragavan): the handler reads only the source or the
    // link's target (#2283).
    EXPECT_FALSE(supported("DB$ ChangeCombatants | Defined$ Remembered | Attacking$ True"));
    // No attacker named at all.
    EXPECT_FALSE(supported("DB$ ChangeCombatants | Attacking$ True"));
    // Blocker reassignment and other Attacking values.
    EXPECT_FALSE(supported("DB$ ChangeCombatants | Defined$ Self | Attacking$ False"));
    EXPECT_FALSE(supported("DB$ ChangeCombatants | Defined$ Self | Blockers$ True"));
    // Players are not attackers.
    EXPECT_FALSE(supported("DB$ ChangeCombatants | ValidTgts$ Player | Attacking$ True"));
}
