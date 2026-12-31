// E5: Soulbond pairing: `K:Soulbond` is written as its two pairing triggers and the `DB$ Soulbond` link is checked.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const QString &keywords)
{
    return CardScript::parse(QStringLiteral("Name:Test Bonder\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n") +
                             keywords)
        .faces[0];
}

bool linkSupported(const QString &link)
{
    CardFace f = face(QString());
    f.svars.insert(QStringLiteral("Run"), link);
    f.triggers.append(ScriptAbility::parse(QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ "
                                                          "Battlefield | ValidCard$ Card.Self | Execute$ Run")));
    const FaceSupport s = checkSupport(f);
    for (const AbilitySupport &a : s.abilities) {
        if (a.source.contains(QLatin1String("Run")) || a.source.startsWith(QLatin1String("T:"))) {
            if (!a.supported) {
                return false;
            }
        }
    }
    return true;
}
} // namespace

TEST(SoulbondSpecTest, KeywordBecomesTwoTriggers)
{
    const CardFace f = face(QStringLiteral("K:Soulbond\n"));
    ASSERT_EQ(f.triggers.size(), 2);
    EXPECT_EQ(f.svars.value(rules::keywordSVar(u"SoulbondSelf")), QLatin1String("DB$ Soulbond | Pair$ Pick"));
    EXPECT_EQ(f.svars.value(rules::keywordSVar(u"SoulbondOther")), QLatin1String("DB$ Soulbond | Pair$ Entering"));
    EXPECT_NE(f.triggers[1].param(QStringLiteral("ValidCard")).indexOf(QLatin1String("Other")), -1);
}

TEST(SoulbondSpecTest, KeywordIsRecognisedAndTriggersSupported)
{
    const CardFace f = face(QStringLiteral("K:Soulbond\n"));
    const FaceSupport s = checkSupport(f);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].recognised);
    EXPECT_TRUE(s.keywordLines[0].reasons.isEmpty());
    ASSERT_GE(s.abilities.size(), 2);
    for (const AbilitySupport &a : s.abilities) {
        EXPECT_TRUE(a.supported) << a.source.toStdString();
    }
    EXPECT_FALSE(s.vetoed);
}

TEST(SoulbondSpecTest, ParameterisedKeywordStaysManual)
{
    const CardFace f = face(QStringLiteral("K:Soulbond:2\n"));
    EXPECT_EQ(f.triggers.size(), 0);
}

TEST(SoulbondSpecTest, LinkShapes)
{
    EXPECT_TRUE(linkSupported(QStringLiteral("DB$ Soulbond | Pair$ Pick")));
    EXPECT_TRUE(linkSupported(QStringLiteral("DB$ Soulbond | Pair$ Entering")));
    EXPECT_FALSE(linkSupported(QStringLiteral("DB$ Soulbond")));
    EXPECT_FALSE(linkSupported(QStringLiteral("DB$ Soulbond | Pair$ Target")));
    EXPECT_FALSE(linkSupported(QStringLiteral("DB$ Soulbond | Pair$ Pick | Extra$ 1")));
}
