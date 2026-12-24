// t5a-optional-forms: the Optional$/Mandatory$ forms around effect links: a handler's own optional pick
// (`ChangeZone` reads Optional$ You/Targeted), `Mandatory$ True` as the default (no "may" question), a Draw's
// OptionalDecider naming the drawer, and PromptToSkipOptionalAbility moving an Optional$ Dig's question.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportFor(const QString &ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QStringList reasonsFor(const QString &ability)
{
    const FaceSupport support = supportFor(ability);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

bool supported(const QString &ability)
{
    const FaceSupport support = supportFor(ability);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}
} // namespace

TEST(OptionalForms, OptionalYouIsTheHandlersOwnPick)
{
    // ChangeZone's pick is the may (min 0), and its handler reads `Optional$ You` (and Targeted beside
    // Chooser$ Targeted); the generic confirm below only knows True.
    EXPECT_FALSE(reasonsFor(QStringLiteral("ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Land | "
                                           "Optional$ You"))
                     .contains(QStringLiteral("param:ChangeZone.Optional")));
    EXPECT_FALSE(reasonsFor(QStringLiteral("ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                                           "Chooser$ Targeted | Optional$ Targeted"))
                     .contains(QStringLiteral("param:ChangeZone.Optional")));
    // A built-in effect whose resolver confirm reads only True stays manual for another decider value.
    EXPECT_TRUE(reasonsFor(QStringLiteral("DealDamage | ValidTgts$ Any | NumDmg$ 1 | Optional$ You"))
                    .contains(QStringLiteral("param:DealDamage.Optional")));
}

TEST(OptionalForms, MandatoryTrueIsTheDefaultNoMayQuestion)
{
    // The resolver asks only when Optional$ is set, so Mandatory$ True changes nothing.
    EXPECT_TRUE(supported(QStringLiteral("TargetOnly | ValidTgts$ Creature | Mandatory$ True")));
    EXPECT_TRUE(supported(QStringLiteral("Sacrifice | SacValid$ Creature | Mandatory$ True")));
    EXPECT_TRUE(
        supported(QStringLiteral("PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | Mandatory$ True")));
    // False would ask, and Mandatory beside Optional cannot drop the question the resolver still asks.
    EXPECT_TRUE(reasonsFor(QStringLiteral("DealDamage | ValidTgts$ Any | NumDmg$ 1 | Mandatory$ False"))
                    .contains(QStringLiteral("param:DealDamage.Mandatory")));
    EXPECT_TRUE(reasonsFor(QStringLiteral("DealDamage | ValidTgts$ Any | NumDmg$ 1 | Optional$ True | Mandatory$ True"))
                    .contains(QStringLiteral("param:DealDamage.Mandatory")));
}

TEST(OptionalForms, DrawOptionalDeciderMayNameTheDrawer)
{
    // The Draw handler asks each drawer, so a decider equal to Defined$ is read.
    EXPECT_FALSE(reasonsFor(QStringLiteral("Draw | Defined$ Player | NumCards$ 1 | OptionalDecider$ Player"))
                     .contains(QStringLiteral("param:Draw.OptionalDecider")));
    EXPECT_FALSE(reasonsFor(QStringLiteral("Draw | Defined$ TargetedController | ValidTgts$ Player | NumCards$ 1 | "
                                           "OptionalDecider$ TargetedController"))
                     .contains(QStringLiteral("param:Draw.OptionalDecider")));
    // A decider other than the drawer stays manual.
    EXPECT_TRUE(reasonsFor(QStringLiteral("Draw | Defined$ Player | NumCards$ 1 | "
                                          "OptionalDecider$ TriggeredCardController"))
                    .contains(QStringLiteral("param:Draw.OptionalDecider")));
    // Outside Draw the resolver asks the caster alone, so a matching Defined$ does not help.
    EXPECT_TRUE(reasonsFor(QStringLiteral("DealDamage | ValidTgts$ Any | Defined$ TargetedController | NumDmg$ 1 | "
                                          "OptionalDecider$ TargetedController"))
                    .contains(QStringLiteral("param:DealDamage.OptionalDecider")));
}

TEST(OptionalForms, PromptToSkipOptionalAbilityMovesTheDigsQuestion)
{
    EXPECT_TRUE(isIgnoredParam(QStringLiteral("PromptToSkipOptionalAbility")));
    // An Optional$ Dig's "may" is its pick, which can take none.
    EXPECT_TRUE(supported(QStringLiteral("Dig | DigNum$ 1 | ChangeNum$ All | ForceRevealToController$ True | "
                                         "Optional$ True | PromptToSkipOptionalAbility$ True | ChangeValid$ Land | "
                                         "DestinationZone$ Battlefield | Tapped$ True | LibraryPosition2$ 0")));
    // Without the flag the same Dig is supported; the parameter only moves the question.
    EXPECT_TRUE(supported(QStringLiteral("Dig | DigNum$ 1 | ChangeNum$ All | ForceRevealToController$ True | "
                                         "Optional$ True | ChangeValid$ Land | DestinationZone$ Battlefield | "
                                         "Tapped$ True | LibraryPosition2$ 0")));
}
