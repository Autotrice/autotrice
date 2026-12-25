// TRAIN-T8-299-AMOUNT-AND-COUNT-READER-SMALLER-KEYS-PART-P4-V2: Focused slice tests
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

TEST(T8299AmountAndCountReaderSmallerKeysPartP4V2Test, TargetedBarePropertyReads)
{
    EXPECT_TRUE(
        supported("StoreSVar | ValidTgts$ Creature | SVar$ Limit | Type$ Targeted | Expression$ CardToughness"));
    EXPECT_TRUE(supported(
        "StoreSVar | ValidTgts$ Planeswalker | SVar$ Limit | Type$ Targeted | Expression$ CardCounters.LOYALTY"));
    EXPECT_TRUE(
        supported("StoreSVar | ValidTgts$ Creature | SVar$ Limit | Type$ Targeted | Expression$ Targeted$CardPower"));
}

TEST(T8299AmountAndCountReaderSmallerKeysPartP4V2Test, TargetedUnknownPropertyStillRefused)
{
    EXPECT_FALSE(supported("StoreSVar | ValidTgts$ Creature | SVar$ Limit | Type$ Targeted | Expression$ CardBogus"));
    EXPECT_FALSE(supported("StoreSVar | ValidTgts$ Creature | SVar$ Limit | Type$ Targeted | Expression$ Nothing"));
}

TEST(T8299AmountAndCountReaderSmallerKeysPartP4V2Test, TriggeredBarePropertyNoLongerLabelOnly)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\nPT:1/1\nA:SP$ StoreSVar | SVar$ Seen | "
                                        "Type$ Triggered | Expression$ CardManaCost\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_FALSE(s.abilities.isEmpty());
    for (const QString &r : s.abilities[0].reasons) {
        EXPECT_NE(r, QStringLiteral("expr:StoreSVar.Triggered"));
    }
}
