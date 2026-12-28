// Card-valued references: Seek DefinedCards$ Top_N_OfLibrary. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const QString &ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(T8104DefinedCards, TopNWord)
{
    EXPECT_EQ(topNOfLibraryCount(QStringLiteral("Top_10_OfLibrary")), 10);
    EXPECT_EQ(topNOfLibraryCount(QStringLiteral("Top_4_OfLibrary")), 4);
    EXPECT_EQ(topNOfLibraryCount(QStringLiteral("Top__OfLibrary")), 0);
    EXPECT_EQ(topNOfLibraryCount(QStringLiteral("Top_0_OfLibrary")), 0);
    EXPECT_EQ(topNOfLibraryCount(QStringLiteral("Targeted")), 0);
}

TEST(T8104DefinedCards, SeekFromTopOfLibraryIsSupported)
{
    EXPECT_TRUE(supported(QStringLiteral("Seek | DefinedCards$ Top_10_OfLibrary | Num$ 2 | Type$ Creature")));
    EXPECT_TRUE(supported(QStringLiteral("Seek | DefinedCards$ Top_10_OfLibrary | Type$ Artifact")));
}

TEST(T8104DefinedCards, SeekOtherDefinedCardsStayManual)
{
    EXPECT_FALSE(supported(QStringLiteral("Seek | DefinedCards$ Remembered | Type$ Creature")));
    EXPECT_FALSE(supported(QStringLiteral("Seek | DefinedCards$ Top_X_OfLibrary | Type$ Creature")));
}
