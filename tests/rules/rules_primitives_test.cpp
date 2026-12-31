// The shared colour and zone tables (#4656). Each lookup replaced an inline copy, so these pin the exact words,
// order and case that every copy used.
#include <gtest/gtest.h>
#include <libcockatrice/rules/rules_primitives.h>

using namespace rules;

TEST(RulesPrimitivesTest, WubrgNamesInColorOrder)
{
    // CR 105.1: white, blue, black, red and green.
    EXPECT_EQ(wubrgNames(), (QStringList{"White", "Blue", "Black", "Red", "Green"}));
    // CR 105.2c: a colorless object has no color; Forge scripts spell it `Colorless`.
    EXPECT_EQ(wubrgAndColorlessNames(), (QStringList{"White", "Blue", "Black", "Red", "Green", "Colorless"}));
}

TEST(RulesPrimitivesTest, ColorWordsAreExactAndCaseSensitive)
{
    EXPECT_TRUE(isWubrgName("Green"));
    EXPECT_FALSE(isWubrgName("green"));
    EXPECT_FALSE(isWubrgName(" Green"));
    EXPECT_FALSE(isWubrgName("Colorless"));
    EXPECT_FALSE(isWubrgName(""));
    EXPECT_TRUE(isWubrgOrColorlessName("Colorless"));
    EXPECT_TRUE(isWubrgOrColorlessName("White"));
    EXPECT_FALSE(isWubrgOrColorlessName("colorless"));
    EXPECT_FALSE(isWubrgOrColorlessName("Any"));
}

TEST(RulesPrimitivesTest, ColorIndexAndLetters)
{
    const QStringList names = wubrgNames();
    const QString letters = QStringLiteral("WUBRG");
    for (int i = 0; i < names.size(); ++i) {
        EXPECT_EQ(wubrgIndex(names[i]), i);
        EXPECT_EQ(wubrgLetter(names[i]), letters.at(i));
        EXPECT_EQ(wubrgLetterText(names[i]), QString(letters.at(i)));
        EXPECT_EQ(wubrgNameForLetter(letters.at(i)), names[i]);
    }
    EXPECT_EQ(wubrgIndex("Colorless"), -1);
    EXPECT_TRUE(wubrgLetter("Colorless").isNull());
    // Empty, not a one-character string holding a null QChar.
    EXPECT_TRUE(wubrgLetterText("Purple").isEmpty());
    EXPECT_TRUE(wubrgNameForLetter(QLatin1Char('C')).isEmpty());
    EXPECT_TRUE(wubrgNameForLetter(QLatin1Char('w')).isEmpty());
    EXPECT_TRUE(wubrgNameForLetter(QChar()).isEmpty());
}

TEST(RulesPrimitivesTest, ForgeZonesToServerZones)
{
    EXPECT_EQ(forgeZoneToServerZone("Battlefield"), "table");
    EXPECT_EQ(forgeZoneToServerZone("Graveyard"), "grave");
    EXPECT_EQ(forgeZoneToServerZone("Hand"), "hand");
    EXPECT_EQ(forgeZoneToServerZone("Library"), "deck");
    EXPECT_EQ(forgeZoneToServerZone("Exile"), "rfg");
    EXPECT_EQ(forgeZoneToServerZone("Stack"), "stack");
    EXPECT_EQ(forgeZoneToServerZone("Command"), "command");
    // Only the seven play zones, spelled exactly: the sideboard and ante are ZoneMoveSpec::serverZoneName's.
    EXPECT_TRUE(forgeZoneToServerZone("Sideboard").isEmpty());
    EXPECT_TRUE(forgeZoneToServerZone("Ante").isEmpty());
    EXPECT_TRUE(forgeZoneToServerZone("Any").isEmpty());
    EXPECT_TRUE(forgeZoneToServerZone("battlefield").isEmpty());
    EXPECT_TRUE(forgeZoneToServerZone(" Hand").isEmpty());
}

TEST(RulesPrimitivesTest, ColorTablesForEachSpelling)
{
    EXPECT_EQ(wubrgLowerNames(), (QStringList{"white", "blue", "black", "red", "green"}));
    EXPECT_EQ(wubrgColorlessNames(), wubrgAndColorlessNames());
    // `Adamant$ Any`: any one colour.
    EXPECT_EQ(wubrgAnyNames(), (QStringList{"White", "Blue", "Black", "Red", "Green", "Any"}));
    EXPECT_EQ(wubrgLetters(), QStringLiteral("WUBRG"));
}

TEST(RulesPrimitivesTest, ColorIndexIgnoringCase)
{
    for (const char *word : {"Red", "red", "RED", "R", "r"}) {
        EXPECT_EQ(wubrgIndexCi(QString::fromLatin1(word)), 3) << word;
    }
    for (const char *word : {"", "C", "Colorless", "Any", " Red", "Re"}) {
        EXPECT_EQ(wubrgIndexCi(QString::fromLatin1(word)), -1) << word;
    }
}

TEST(RulesPrimitivesTest, SplitTrimmed)
{
    EXPECT_EQ(splitTrimmed("Blue & Black", QLatin1Char('&')), (QStringList{"Blue", "Black"}));
    EXPECT_TRUE(splitTrimmed("", QLatin1Char(',')).isEmpty());
    EXPECT_EQ(splitTrimmed("a,,b", QLatin1Char(',')), (QStringList{"a", "b"}));
    EXPECT_EQ(splitTrimmed("a,,b,", QLatin1Char(','), Qt::KeepEmptyParts), (QStringList{"a", "", "b", ""}));
    // Parts are dropped before they are trimmed, so a part of only spaces stays.
    EXPECT_EQ(splitTrimmed("a, ,b", QLatin1Char(',')), (QStringList{"a", "", "b"}));
    EXPECT_EQ(splitTrimmed("Flying & Haste", QStringLiteral(" & ")), (QStringList{"Flying", "Haste"}));
}

TEST(RulesPrimitivesTest, ForgeZoneSubsets)
{
    EXPECT_EQ(forgeZoneToServerZoneIn("Exile", {"Hand", "Exile"}), "rfg");
    EXPECT_TRUE(forgeZoneToServerZoneIn("Stack", {"Hand", "Exile"}).isEmpty());
    EXPECT_TRUE(forgeZoneToServerZoneIn("exile", {"Exile"}).isEmpty());
    // A listed word that is no play zone still has no server zone.
    EXPECT_TRUE(forgeZoneToServerZoneIn("Sideboard", {"Sideboard"}).isEmpty());
}
