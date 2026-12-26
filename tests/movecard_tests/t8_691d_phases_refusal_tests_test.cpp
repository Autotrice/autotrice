// T8-691d: the Phases forms that stay refused keep their own reasons (the #3722 review): Tapped$ outside the
// remembered toggle, AnyNumber$ without Defined$, and the PhaseInOrOut$ forms that are not the swap or the toggle.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{
QStringList reasons(const char *link)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(link)));
}
} // namespace

TEST(T8_691dPhasesRefusal, TappedOnlyOnTheRememberedToggle)
{
    EXPECT_TRUE(reasons("DB$ Phases | Defined$ Self | Tapped$ True").contains("param:Phases.Tapped"));
    EXPECT_TRUE(reasons("DB$ Phases | ValidTgts$ Creature | Tapped$ True").contains("param:Phases.Tapped"));
    EXPECT_TRUE(
        reasons("DB$ Phases | Defined$ Remembered | PhaseInOrOut$ True | Tapped$ False").contains("param:Phases.Tapped"));
    EXPECT_EQ(reasons("DB$ Phases | Defined$ Remembered | PhaseInOrOut$ True | Tapped$ True"), QStringList{});
}

TEST(T8_691dPhasesRefusal, AnyNumberNeedsDefinedAndNothingElse)
{
    EXPECT_TRUE(reasons("DB$ Phases | AnyNumber$ True").contains("param:Phases.AnyNumber"));
    EXPECT_TRUE(reasons("DB$ Phases | Defined$ Valid Permanent.YouCtrl | AnyNumber$ False")
                    .contains("param:Phases.AnyNumber"));
    EXPECT_TRUE(reasons("DB$ Phases | Defined$ Valid Permanent.YouCtrl | ValidTgts$ Creature | AnyNumber$ True")
                    .contains("param:Phases.AnyNumber"));
    EXPECT_FALSE(reasons("DB$ Phases | Defined$ Valid Permanent.YouCtrl | AnyNumber$ True")
                     .contains("param:Phases.AnyNumber"));
}

TEST(T8_691dPhasesRefusal, WontPhaseInNormalOnlyTrue)
{
    EXPECT_TRUE(reasons("DB$ Phases | Defined$ Self | WontPhaseInNormal$ False")
                    .contains("param:Phases.WontPhaseInNormal"));
    EXPECT_EQ(reasons("DB$ Phases | Defined$ Self | WontPhaseInNormal$ True"), QStringList{});
}

TEST(T8_691dPhasesRefusal, PhaseInOrOutOutsideTheSwapAndToggleIsRefused)
{
    EXPECT_TRUE(reasons("DB$ Phases | ValidTgts$ Creature | PhaseInOrOut$ True").contains("param:Phases.PhaseInOrOut"));
    EXPECT_TRUE(reasons("DB$ Phases | Defined$ Remembered | PhaseInOrOut$ False")
                    .contains("param:Phases.PhaseInOrOut"));
    EXPECT_TRUE(reasons("DB$ Phases | Defined$ Remembered | PhaseInOrOut$ True | AnyNumber$ True")
                    .contains("param:Phases.PhaseInOrOut"));
}
