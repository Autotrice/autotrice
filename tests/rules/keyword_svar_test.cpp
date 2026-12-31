// #4656: SVars synthesized from a keyword are prefixed `__kw_`, so they never clobber a card script's own SVar.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/rules_primitives.h>

using namespace rules;

TEST(KeywordSVar, keywordSVarPrefixes)
{
    EXPECT_EQ(keywordSVar(u"X"), QStringLiteral("__kw_X"));
    EXPECT_TRUE(isKeywordSVar(keywordSVar(u"X")));
    EXPECT_FALSE(isKeywordSVar(u"X"));
}

TEST(KeywordSVar, scavengeDoesNotClobberCardSvar)
{
    const CardFace face = CardScript::parse(QStringLiteral("Name:Test Scrapper\nManaCost:3 R\nTypes:Creature Cleric\n"
                                                           "PT:4/3\nK:Scavenge:4 R\nSVar:ScavengeX:Count$CardPower\n"))
                              .faces[0];
    EXPECT_EQ(face.svars.value(QStringLiteral("ScavengeX")), QStringLiteral("Count$CardPower"));
    EXPECT_TRUE(face.svars.contains(keywordSVar(u"ScavengeX")));
}
