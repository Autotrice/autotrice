/** @file dig_multiple_rules_test.cpp
 *  @brief Support checks for DigMultiple and a computed DigUntil Amount$ (W22-13), over the real script forms.
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList check(const char *line, const QMap<QString, QString> &svars = {})
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, &svars);
}
} // namespace

TEST(DigMultipleRules, PlainFormsAreSupported)
{
    EXPECT_EQ(check("SP$ DigMultiple | DigNum$ 4 | Reveal$ True | ChangeValid$ Creature,Land | "
                    "DestinationZone2$ Graveyard"),
              QStringList{});
    EXPECT_EQ(check("DB$ DigMultiple | DigNum$ 4 | ChangeValid$ Card.Cleric,Card.Rogue | SourceZone$ Library | "
                    "DestinationZone$ Hand | DestinationZone2$ Library | LibraryPosition$ -1 | RestRandomOrder$ True"),
              QStringList{});
    EXPECT_EQ(check("SP$ DigMultiple | DigNum$ X | ChangeValid$ Creature,Land | DestinationZone2$ Graveyard",
                    {{"X", "Count$xPaid"}}),
              QStringList{});
}

TEST(DigMultipleRules, FormsTheServerCannotRunStayManualWithAReason)
{
    // Optional$ is the pick's minimum 0 now, not a refusal.
    EXPECT_EQ(check("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | Optional$ True"), QStringList{});
    // ChangeLater$ is read only when the picks are remembered for a later link (#3754).
    EXPECT_EQ(check("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | ChangeLater$ True | "
                    "RememberChanged$ True"),
              QStringList{});
    EXPECT_TRUE(check("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | ChangeLater$ True")
                    .contains(QStringLiteral("param:DigMultiple.ChangeLater")));
    EXPECT_TRUE(check("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | ChooseAmount$ 1")
                    .contains(QStringLiteral("param:DigMultiple.ChooseAmount")));
    EXPECT_TRUE(check("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | SourceZone$ Graveyard")
                    .contains(QStringLiteral("param:DigMultiple.SourceZone")));
    EXPECT_TRUE(check("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | LibraryPosition$ 99")
                    .contains(QStringLiteral("dig:library-position")));
    EXPECT_TRUE(check("SP$ DigMultiple | DigNum$ 25 | ChangeValid$ Creature,Land")
                    .contains(QStringLiteral("cap:DigMultiple.DigNum")));
}

TEST(DigMultipleRules, DigUntilAmountMayBeComputed)
{
    const QMap<QString, QString> svars{{"X", "Count$xPaid"}, {"Y", "Count$ValidHand Card.YouCtrl"}};
    EXPECT_EQ(check("DB$ DigUntil | Amount$ X", svars), QStringList{});
    EXPECT_EQ(check("DB$ DigUntil | Amount$ Y", svars), QStringList{});
    EXPECT_TRUE(check("DB$ DigUntil | Amount$ X").contains(QStringLiteral("dig:amount"))); // no SVars to read
    EXPECT_TRUE(check("DB$ DigUntil | Amount$ 0").contains(QStringLiteral("dig:amount")));
    const QMap<QString, QString> unknown{{"Z", "Count$Intensity"}};
    EXPECT_TRUE(check("DB$ DigUntil | Amount$ Z", unknown).contains(QStringLiteral("dig:amount")));
}
