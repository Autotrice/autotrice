// Commander ninjutsu: `K:Ninjutsu:<cost>:Commander` adds a command-zone ability next to the hand one.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const char *keyword)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:2 U B\nTypes:Legendary Creature Ninja\nPT:2/1\nK:") +
                             QString::fromLatin1(keyword) + QLatin1Char('\n'))
        .faces[0];
}
} // namespace

TEST(CommanderNinjutsuSpecTest, CommanderFormHasAHandAbilityAndACommandZoneAbility)
{
    const CardFace f = face("Ninjutsu:U B:Commander");
    ASSERT_EQ(f.abilities.size(), 2);
    EXPECT_EQ(f.abilities[0].param("Origin"), QString("Hand"));
    EXPECT_EQ(f.abilities[0].param("ActivationZone"), QString("Hand"));
    EXPECT_EQ(f.abilities[1].param("Origin"), QString("Command"));
    EXPECT_EQ(f.abilities[1].param("ActivationZone"), QString("Command"));
    EXPECT_EQ(f.abilities[1].param("Attacking"), QString("True"));
    EXPECT_TRUE(f.abilities[1].param("Cost").startsWith("U B Return<"));
}

TEST(CommanderNinjutsuSpecTest, TheCommanderFormIsSupported)
{
    const FaceSupport s = checkSupport(face("Ninjutsu:U B:Commander"));
    ASSERT_EQ(s.abilities.size(), 2);
    EXPECT_TRUE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[1].supported);
    for (const KeywordSupport &k : s.keywordLines) {
        EXPECT_TRUE(k.recognised);
        EXPECT_TRUE(k.reasons.isEmpty());
    }
}

TEST(CommanderNinjutsuSpecTest, PlainNinjutsuStaysHandOnly)
{
    const CardFace f = face("Ninjutsu:1 U");
    ASSERT_EQ(f.abilities.size(), 1);
    EXPECT_EQ(f.abilities[0].param("Origin"), QString("Hand"));
}

TEST(CommanderNinjutsuSpecTest, UnknownTrailersStayManual)
{
    EXPECT_EQ(face("Ninjutsu:1 U:Something").abilities.size(), 0);
}
