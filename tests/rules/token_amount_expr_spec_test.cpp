// Parser support checks for Token TokenAmount$ count expressions.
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

TEST(TokenAmountExprSpecTest, CountValidAmount)
{
    EXPECT_TRUE(supported("Token | TokenAmount$ X | TokenScript$ g_1_1_insect | TokenOwner$ You",
                          "SVar:X:Count$Valid Forest.YouCtrl"));
}

TEST(TokenAmountExprSpecTest, InlineCountExpr)
{
    EXPECT_TRUE(supported("Token | TokenAmount$ Count$Valid Creature.YouCtrl | TokenScript$ c_a_treasure_sac"));
}

TEST(TokenAmountExprSpecTest, CountXPaid)
{
    EXPECT_TRUE(supported("Token | TokenAmount$ X | TokenScript$ w_1_1_soldier", "SVar:X:Count$xPaid"));
}

TEST(TokenAmountExprSpecTest, AttackingYouShapeIsSupported)
{
    EXPECT_TRUE(supported("Token | TokenAmount$ X | TokenScript$ g_1_2_spider_reach | TokenOwner$ You",
                          "SVar:X:Count$Valid Creature.attackingYou"));
}

TEST(TokenAmountExprSpecTest, UnknownExprStaysManual)
{
    EXPECT_FALSE(supported("Token | TokenAmount$ X | TokenScript$ w_1_1_soldier", "SVar:X:Count$NoSuchShapeAtAll"));
}

namespace
{
/// A creature whose trigger runs `Execute$ Go`; true when every ability (the trigger's chain included) is supported.
bool triggerSupported(const char *trigger, const char *extra)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Elf\nPT:1/1\nT:") +
                         QString::fromLatin1(trigger) + QStringLiteral("\nSVar:Go:DB$ Token | TokenAmount$ X | ") +
                         QStringLiteral("TokenScript$ w_1_1_soldier | TokenOwner$ You\n") + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    if (s.abilities.isEmpty()) {
        return false;
    }
    for (const auto &ability : s.abilities) {
        if (!ability.supported) {
            return false;
        }
    }
    return true;
}
} // namespace

TEST(TokenAmountExprSpecTest, RolledDieResultIsReadableOnARolledDieTrigger)
{
    EXPECT_TRUE(triggerSupported("Mode$ RolledDie | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ Go",
                                 "SVar:X:TriggerCount$Result"));
}

TEST(TokenAmountExprSpecTest, RolledDieResultStaysManualOnAnotherTrigger)
{
    EXPECT_FALSE(triggerSupported("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                                  "Execute$ Go",
                                  "SVar:X:TriggerCount$Result"));
}

TEST(TokenAmountExprSpecTest, ScryNumIsReadableOnAScryTrigger)
{
    EXPECT_TRUE(triggerSupported("Mode$ Scry | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ Go",
                                 "SVar:X:TriggerCount$ScryNum"));
}

TEST(TokenAmountExprSpecTest, ScryNumStaysManualOnARolledDieTrigger)
{
    EXPECT_FALSE(triggerSupported("Mode$ RolledDie | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ Go",
                                  "SVar:X:TriggerCount$ScryNum"));
}

TEST(TokenAmountExprSpecTest, CastTotalManaSpentAlreadyWorksOnAnEnterTrigger)
{
    EXPECT_TRUE(triggerSupported("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                                 "Execute$ Go",
                                 "SVar:X:Count$CastTotalManaSpent Cave"));
}
