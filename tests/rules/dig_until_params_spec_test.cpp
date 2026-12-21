// DigUntil ImprintFound$, ImprintRevealed$, NoMoveRevealed$, ForgetOtherRemembered$ and OptionalFoundMove$.
// Scripts are made-up lines.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList check(const QString &kind, const QString &rest)
{
    return checkAbilityLink(ScriptAbility::parse(kind + QStringLiteral("$ DigUntil | Valid$ Creature | ") + rest));
}

QStringList checkDb(const QString &rest)
{
    return check(QStringLiteral("DB"), rest);
}

bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n") +
                         QString::fromLatin1(extra) + QLatin1Char('\n') + QStringLiteral("A:") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return !s.abilities.isEmpty() && s.abilities[0].supported;
}
} // namespace

TEST(DigUntilParamsSpecTest, ImprintFoundAndRevealedAcceptedFromAPermanent)
{
    EXPECT_EQ(checkDb("FoundDestination$ Exile | ImprintFound$ True"), QStringList{});
    EXPECT_EQ(checkDb("FoundDestination$ Battlefield | ImprintFound$ True | Shuffle$ True"), QStringList{});
    EXPECT_EQ(checkDb("FoundDestination$ Exile | RevealedDestination$ Exile | ImprintRevealed$ True"), QStringList{});
    EXPECT_EQ(check(QStringLiteral("AB"), QStringLiteral("FoundDestination$ Exile | ImprintFound$ True")),
              QStringList{});
}

TEST(DigUntilParamsSpecTest, ImprintFromASpellStaysManual)
{
    EXPECT_TRUE(check("SP", "FoundDestination$ Exile | ImprintFound$ True")
                    .contains(QStringLiteral("param:DigUntil.ImprintFound")));
    EXPECT_TRUE(check("SP", "FoundDestination$ Exile | ImprintRevealed$ True")
                    .contains(QStringLiteral("param:DigUntil.ImprintRevealed")));
}

TEST(DigUntilParamsSpecTest, NoMoveOptionalAndForgetAccepted)
{
    EXPECT_EQ(check("SP", "NoMoveRevealed$ True"), QStringList{});
    EXPECT_EQ(check("SP", "FoundDestination$ Hand | NoMoveRevealed$ True | RememberRevealed$ True"), QStringList{});
    EXPECT_EQ(check("SP", "FoundDestination$ Battlefield | OptionalFoundMove$ True"), QStringList{});
    EXPECT_EQ(checkDb("NoMoveRevealed$ True | ForgetOtherRemembered$ True | RememberFound$ True | ImprintFound$ True"),
              QStringList{});
}

TEST(DigUntilParamsSpecTest, OtherValuesAreRefused)
{
    for (const char *key :
         {"ImprintFound", "ImprintRevealed", "NoMoveRevealed", "ForgetOtherRemembered", "OptionalFoundMove"}) {
        const QString reason = QStringLiteral("param:DigUntil.") + QString::fromLatin1(key);
        EXPECT_TRUE(checkDb(QString::fromLatin1(key) + QStringLiteral("$ False")).contains(reason)) << key;
        EXPECT_TRUE(checkDb(QString::fromLatin1(key) + QStringLiteral("$ Targeted")).contains(reason)) << key;
    }
}

TEST(DigUntilParamsSpecTest, OutOfScopeFormsStayRefused)
{
    EXPECT_TRUE(checkDb("AttachedTo$ TriggeredCardLKICopy | NoMoveRevealed$ True")
                    .contains(QStringLiteral("param:DigUntil.AttachedTo")));
    EXPECT_TRUE(checkDb("FoundLibraryPosition$ 2").contains(QStringLiteral("param:DigUntil.FoundLibraryPosition")));
}

TEST(DigUntilParamsSpecTest, WholeCardWithATriggeredImprintIsSupported)
{
    EXPECT_TRUE(supported(
        "AB$ DigUntil | Cost$ T | Valid$ Creature | FoundDestination$ Exile | RevealedDestination$ Graveyard | "
        "ImprintFound$ True"));
    EXPECT_FALSE(supported("SP$ DigUntil | Valid$ Creature | FoundDestination$ Exile | RevealedDestination$ Graveyard "
                           "| ImprintFound$ True"));
}
