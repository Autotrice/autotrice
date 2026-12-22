// T8-058: targeting pieces that read the target of an earlier step. Each case mirrors a real Forge script
// (Riptide Mangler, Sentinel, Sworn Defender, Tahngarth's Glare); scripts are made-up cards in Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

bool supported(const char *ability, const char *extra = "")
{
    return reasonsOf(ability, extra).isEmpty();
}
} // namespace

// Riptide Mangler / Sentinel / Sworn Defender: `TargetOnly | ValidTgts$ Creature` then
// `Animate | Defined$ Self | Power$ X` where `X` is `Targeted$CardPower`. The Animate link has no target of its
// own, but the chain's earlier target supplies the count (the resolver keeps it as the latest target).
TEST(T8_058TargetingTest, AnimatePtExpressionReadsAnEarlierTarget)
{
    EXPECT_TRUE(supported("AB$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBAnimate",
                          "SVar:DBAnimate:DB$ Animate | Defined$ Self | Power$ X | Duration$ Permanent\n"
                          "SVar:X:Targeted$CardPower"));
    EXPECT_TRUE(supported("AB$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBAnimate",
                          "SVar:DBAnimate:DB$ Animate | Defined$ Self | Toughness$ X | Duration$ Permanent\n"
                          "SVar:X:Targeted$CardToughness/Plus.1"));
    // Both sides at once (Sworn Defender).
    EXPECT_TRUE(supported("AB$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBAnimate",
                          "SVar:DBAnimate:DB$ Animate | Defined$ Self | Power$ X | Toughness$ Y\n"
                          "SVar:X:Targeted$CardToughness/Minus.1\nSVar:Y:Targeted$CardPower/Plus.1"));
}

TEST(T8_058TargetingTest, AnimatePtExpressionWithNoTargetStaysManual)
{
    // No earlier link targeted anything: the count has nothing to read.
    EXPECT_FALSE(supported("AB$ Animate | Defined$ Self | Power$ X | Duration$ Permanent",
                           "SVar:X:Targeted$CardPower"));
    // A parent-target count with no earlier targeted link.
    EXPECT_FALSE(supported("AB$ Animate | Defined$ Self | Power$ X | Duration$ Permanent",
                           "SVar:X:ParentTargeted$CardPower"));
}

// Tahngarth's Glare: `RearrangeTopOfLibrary | ValidTgts$ Opponent | NumCards$ 3 | SubAbility$ ...` then
// `RearrangeTopOfLibrary | Defined$ You | RearrangePlayer$ Targeted | NumCards$ 3`.
TEST(T8_058TargetingTest, RearrangePlayerTargetedIsRead)
{
    EXPECT_TRUE(supported(
        "SP$ RearrangeTopOfLibrary | ValidTgts$ Opponent | NumCards$ 3 | RearrangePlayer$ Targeted"));
    EXPECT_TRUE(supported(
        "SP$ RearrangeTopOfLibrary | ValidTgts$ Opponent | NumCards$ 3 | SubAbility$ DBRearrange",
        "SVar:DBRearrange:DB$ RearrangeTopOfLibrary | Defined$ You | RearrangePlayer$ Targeted | NumCards$ 3"));
    // Asking another player to rearrange with nothing targeted is not something the server can do.
    EXPECT_FALSE(supported("SP$ RearrangeTopOfLibrary | NumCards$ 3 | RearrangePlayer$ Targeted"));
    // A remembered player set is not the one player a prompt is asked of.
    EXPECT_FALSE(supported(
        "SP$ RearrangeTopOfLibrary | ValidTgts$ Opponent | NumCards$ 3 | RearrangePlayer$ Remembered"));
}
