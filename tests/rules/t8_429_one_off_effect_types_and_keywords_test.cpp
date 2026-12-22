// t8-429 one-off effect types and keywords: AssignGroup. The caster sorts every player into one of the two Choices$
// groups (friend / foe); each choice then runs once per player of its group, that player remembered. Scripts are
// made-up Forge syntax, except the card shapes the coverage dump listed (Pir's Whim, Virtus's Maneuver, Khorvath's
// Fury).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport support(const QString &assign)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ") + assign + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const QString &assign, const QString &extra = QString())
{
    const FaceSupport s = support(assign + QLatin1Char('\n') + extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

// Pir's Whim / Virtus's Maneuver shape: each choice acts on the group's players (DefinedPlayer$ Remembered).
TEST(T8_429OneOffEffectTypesAndKeywords, AssignGroupSortsEveryPlayerIntoAFriendOrFoeGroup)
{
    EXPECT_TRUE(
        supported(QStringLiteral("AssignGroup | Defined$ Player | Choices$ Friend,Foe | AILogic$ FriendOrFoe"),
                  QStringLiteral("SVar:Friend:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                                 "DefinedPlayer$ Remembered | ChangeType$ Land | ChangeNum$ 1 | Tapped$ True\n"
                                 "SVar:Foe:DB$ Sacrifice | Defined$ Remembered | SacValid$ Artifact,Enchantment\n")));
}

TEST(T8_429OneOffEffectTypesAndKeywords, AssignGroupReadsOnlyEveryPlayer)
{
    // Only the players of the game are grouped: the server asks the caster about each of them.
    const FaceSupport s = support(QStringLiteral("AssignGroup | Defined$ Opponent | Choices$ Friend,Foe"));
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.join(' ').contains(QStringLiteral("defined:AssignGroup.Opponent")));
}

TEST(T8_429OneOffEffectTypesAndKeywords, AssignGroupNeedsTwoChoices)
{
    const FaceSupport s = support(QStringLiteral("AssignGroup | Defined$ Player | Choices$ Friend"));
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.join(' ').contains(QStringLiteral("param:AssignGroup.Choices")));
}

TEST(T8_429OneOffEffectTypesAndKeywords, AssignGroupNeedsEachChoiceSVar)
{
    const FaceSupport s = support(QStringLiteral("AssignGroup | Defined$ Player | Choices$ Friend,Foe"));
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.join(' ').contains(QStringLiteral("svar-missing:Foe")));
}

// Khorvath's Fury / Zndrsplt's Judgment: the choice is itself `RepeatEach | RepeatPlayers$ Remembered`, so the
// server unwraps it and runs the inner chain once per player instead of nesting the two loops. The flags those cards
// carry (ClearRememberedBeforeLoop$, DamageMap$, ChangeZoneTable$) are read as no-ops by that pass.
TEST(T8_429OneOffEffectTypesAndKeywords, ANestedRepeatEachChoiceIsUnwrapped)
{
    EXPECT_TRUE(supported(QStringLiteral("AssignGroup | Defined$ Player | Choices$ Friend,Foe"),
                          QStringLiteral("SVar:Friend:DB$ RepeatEach | RepeatPlayers$ Remembered | "
                                         "ClearRememberedBeforeLoop$ True | RepeatSubAbility$ Sub\n"
                                         "SVar:Foe:DB$ RepeatEach | RepeatPlayers$ Remembered | DamageMap$ True | "
                                         "RepeatSubAbility$ Sub\n"
                                         "SVar:Sub:DB$ Draw | NumCards$ 1 | Defined$ Player.IsRemembered\n")));
}

// Any other outer key is not part of the per-player pass: the nested loop keeps its reason.
TEST(T8_429OneOffEffectTypesAndKeywords, ANestedRepeatEachChoiceWithAnotherKeyStaysManual)
{
    const FaceSupport s =
        support(QStringLiteral("AssignGroup | Defined$ Player | Choices$ Friend,Foe\n"
                               "SVar:Friend:DB$ RepeatEach | RepeatPlayers$ Remembered | ChooseOrder$ True | "
                               "RepeatSubAbility$ Sub\n"
                               "SVar:Foe:DB$ Draw | NumCards$ 1 | Defined$ Player.IsRemembered\n"
                               "SVar:Sub:DB$ Draw | NumCards$ 1 | Defined$ Player.IsRemembered\n"));
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.join(' ').contains(QStringLiteral("param:RepeatEach.nested")));
}
