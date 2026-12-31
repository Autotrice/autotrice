// Fear, intimidate, skulk and horsemanship on blocks: the Pump forms that grant them stay supported.
// Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
using rules_test::supported;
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
