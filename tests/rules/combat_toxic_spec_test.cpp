// Combat damage from a creature with Toxic: the keyword forms combat reads (Toxic:N, printed or granted).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(CombatToxicSpecTest, PrintedToxicIsAKeywordOfTheFace)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test Rat\nManaCost:1 B\nTypes:Creature Rat\nPT:1/1\nK:Toxic:2\nK:Toxic:1\n"));
    ASSERT_FALSE(script.faces.isEmpty());
    const QStringList &kw = script.faces[0].keywords;
    EXPECT_TRUE(kw.contains(QStringLiteral("Toxic:2")));
    EXPECT_TRUE(kw.contains(QStringLiteral("Toxic:1")));
}

TEST(CombatToxicSpecTest, GrantedToxicAmountsAreNumbers)
{
    QStringList bad;
    EXPECT_EQ(pumpKeywords(QStringLiteral("Toxic:2"), &bad), QStringList{QStringLiteral("Toxic:2")});
    EXPECT_TRUE(bad.isEmpty());
    for (const char *kw : {"Toxic", "Toxic:0", "Toxic:X"}) {
        QStringList unsupported;
        EXPECT_TRUE(pumpKeywords(QString::fromLatin1(kw), &unsupported).isEmpty()) << kw;
        EXPECT_FALSE(unsupported.isEmpty()) << kw;
    }
}
