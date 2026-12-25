// COMPANION (CR 702.139): `K:Companion:<condition>[:<text>]` is a deck-building keyword. The "pay {3}: put
// your companion into your hand as a sorcery, once per game" special action needs a sideboard companion
// designation at game start and a server command, and the server has neither, so the keyword is recognised
// but stays manual, naming the missing part.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport support(const char *keyword, const char *rest = "A:SP$ Draw | NumCards$ 1")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Instant\n") + QString::fromLatin1(keyword) +
                         QLatin1Char('\n') + QString::fromLatin1(rest) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

const KeywordSupport *companionLine(const FaceSupport &s)
{
    for (const KeywordSupport &k : s.keywordLines) {
        if (k.family == QLatin1String("Companion")) {
            return &k;
        }
    }
    return nullptr;
}
} // namespace

TEST(T8_548CompanionPutIntoHandFor3, AConditionStaysManualNamingTheSpecialAction)
{
    const FaceSupport s = support("K:Companion:YourStartingDeckContainsOnlyPermanentCardsWithManaValueThreeOrLess");
    const KeywordSupport *line = companionLine(s);
    ASSERT_NE(line, nullptr);
    EXPECT_TRUE(line->recognised);
    EXPECT_FALSE(line->parsed);
    EXPECT_EQ(line->reasons, QStringList{QStringLiteral("keyword:Companion.specialaction")});
}

TEST(T8_548CompanionPutIntoHandFor3, AReminderTextAfterTheConditionIsStillTheSameLine)
{
    const FaceSupport s =
        support("K:Companion:YourStartingDeckContainsOnlyCreaturesWithOddManaValue:Companion (You may cast this once "
                "from outside the game.)");
    const KeywordSupport *line = companionLine(s);
    ASSERT_NE(line, nullptr);
    EXPECT_TRUE(line->recognised);
    EXPECT_FALSE(line->parsed);
    EXPECT_EQ(line->reasons, QStringList{QStringLiteral("keyword:Companion.specialaction")});
}

TEST(T8_548CompanionPutIntoHandFor3, AConditionlessLineAlsoNamesItsShape)
{
    const FaceSupport s = support("K:Companion");
    const KeywordSupport *line = companionLine(s);
    ASSERT_NE(line, nullptr);
    EXPECT_TRUE(line->recognised);
    EXPECT_FALSE(line->parsed);
    EXPECT_EQ(line->reasons, (QStringList{QStringLiteral("keyword:Companion.shape"),
                                          QStringLiteral("keyword:Companion.specialaction")}));
}

TEST(T8_548CompanionPutIntoHandFor3, TheCompanionLineDoesNotStopTheRestOfTheCard)
{
    const FaceSupport s = support("K:Companion:YourStartingDeckContainsOnlyPermanentCardsWithManaValueThreeOrLess");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}
