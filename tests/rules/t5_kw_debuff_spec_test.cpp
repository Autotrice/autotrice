// t5b-kw-debuff: Debuff of keywords outside the combat-keyword set and Duration Permanent. The server applies a
// keyword loss through the effective keyword list (combatKeywordsOf / keywordsSoFar), so every keyword with a reader
// there is removable, including the parameterised families the readers parse.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const QString &ability, const QString &extra = QString())
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n') + extra;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

bool canLose(const QString &keyword)
{
    return supported(QStringLiteral("Debuff | ValidTgts$ Creature | Keywords$ %1").arg(keyword));
}
} // namespace

TEST(T5KwDebuffSpecTest, KeywordsReadOutsideCombatAreSupported)
{
    for (const char *keyword :
         {"Indestructible", "Hexproof", "Banding", "Bands with other", "Flanking", "Landwalk:Forest", "Landwalk:Swamp",
          "Protection from black", "Prevent all damage that would be dealt to CARDNAME."}) {
        EXPECT_TRUE(canLose(QString::fromLatin1(keyword))) << keyword;
    }
}

TEST(T5KwDebuffSpecTest, ParameterisedFamiliesKeepTheirParameter)
{
    for (const char *keyword :
         {"Hexproof:Black", "Bands with other:Dinosaur", "Landwalk:Legendary land", "Protection from everything",
          "Protection from each color", "Prevent all combat damage that would be dealt to and dealt by CARDNAME."}) {
        EXPECT_TRUE(canLose(QString::fromLatin1(keyword))) << keyword;
    }
}

TEST(T5KwDebuffSpecTest, PermanentDurationIsSupported)
{
    EXPECT_TRUE(supported(QStringLiteral("Debuff | ValidTgts$ Creature | Keywords$ Defender | Duration$ Permanent")));
    // The other durations keep working.
    EXPECT_TRUE(supported(QStringLiteral("Debuff | ValidTgts$ Creature | Keywords$ Flying")));
    EXPECT_TRUE(
        supported(QStringLiteral("Debuff | ValidTgts$ Creature | Keywords$ Flying | Duration$ UntilEndOfTurn")));
    EXPECT_TRUE(
        supported(QStringLiteral("Debuff | ValidTgts$ Creature | Keywords$ Flying | Duration$ UntilYourNextTurn")));
}

TEST(T5KwDebuffSpecTest, KeywordsNoReaderCanApplyStayManual)
{
    EXPECT_FALSE(canLose(QStringLiteral("Bogus")));
    EXPECT_FALSE(canLose(QStringLiteral("Landwalk:")));
    EXPECT_FALSE(canLose(QStringLiteral("Protection from black and from red")));
}

TEST(T5KwDebuffSpecTest, SeveralKeywordsAreJudgedOneByOne)
{
    EXPECT_TRUE(canLose(QStringLiteral("Flying & Indestructible")));
    EXPECT_FALSE(canLose(QStringLiteral("Flying & Bogus")));
}

TEST(T5KwDebuffSpecTest, OtherDurationsStayManual)
{
    EXPECT_FALSE(
        supported(QStringLiteral("Debuff | ValidTgts$ Creature | Keywords$ Flying | Duration$ UntilEndOfCombat")));
    EXPECT_FALSE(supported(QStringLiteral("Debuff | ValidTgts$ Creature | Keywords$ Flying | Duration$ Perpetual")));
}
