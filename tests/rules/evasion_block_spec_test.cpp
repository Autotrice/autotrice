// Check fear, intimidate, skulk and horsemanship on blocks: Check fear, intimidate, skulk and horsemanship on blocks
// Scripts are made-up cards.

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

// A Pump grants the four evasion keywords the block check now reads; they stay supported (pinned, already worked).
TEST(EvasionBlockSpecTest, PumpGrantsFearIntimidateSkulkHorsemanship)
{
    for (const char *kw : {"Fear", "Intimidate", "Skulk", "Horsemanship"}) {
        QStringList bad;
        EXPECT_EQ(pumpKeywords(QString::fromLatin1(kw), &bad), QStringList{QString::fromLatin1(kw)}) << kw;
        EXPECT_TRUE(bad.isEmpty()) << kw;
        EXPECT_TRUE(supported((std::string("Pump | Defined$ Self | KW$ ") + kw).c_str())) << kw;
    }
}

TEST(EvasionBlockSpecTest, UnknownEvasionKeywordStaysUnsupported)
{
    QStringList bad;
    pumpKeywords(QStringLiteral("Landwalk:Forest & Unblockable Zebra"), &bad);
    EXPECT_FALSE(bad.isEmpty());
}
