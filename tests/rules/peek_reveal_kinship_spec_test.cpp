// PeekAndReveal RevealValid sharing a creature type, and ImprintRevealed: PeekAndReveal RevealValid sharing a creature
// type, and ImprintRevealed Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(PeekRevealKinshipSpecTest, SharesCreatureTypeSelectorsAreSupported)
{
    EXPECT_TRUE(supported("PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card.sharesCreatureTypeWith | "
                          "RememberRevealed$ True"));
    EXPECT_TRUE(supported("PeekAndReveal | PeekAmount$ 1 | RevealValid$ Creature.sharesCreatureTypeWith | "
                          "RevealOptional$ True"));
}

TEST(PeekRevealKinshipSpecTest, ImprintRevealedOnAPermanentOrASpell)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Elf\nPT:1/1\n"
                                        "A:AB$ PeekAndReveal | Cost$ T | PeekAmount$ 1 | "
                                        "RevealValid$ Card.sharesCreatureTypeWith | ImprintRevealed$ True\n");
    const FaceSupport ok = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(ok.abilities.size(), 1);
    EXPECT_TRUE(ok.abilities[0].supported);
    // A spell has no permanent: the revealed cards stay in the resolve's memory.
    EXPECT_TRUE(supported("PeekAndReveal | PeekAmount$ 1 | ImprintRevealed$ True"));
    EXPECT_FALSE(supported("PeekAndReveal | PeekAmount$ 1 | ImprintRevealed$ Maybe"));
}

TEST(PeekRevealKinshipSpecTest, UnreadableSelectorStaysManual)
{
    EXPECT_FALSE(supported("PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card.sharesCreatureTypeWith Bogus"));
}
