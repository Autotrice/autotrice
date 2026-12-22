// A1: targets:none in attach.cpp
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(TargetsNoneAttachSpecTest, StepWithOnlyAnObjectAttachesItToTheSource)
{
    EXPECT_EQ(reasons("DB$ Attach | Object$ Valid Equipment.YouCtrl"), QStringList{});
    EXPECT_EQ(reasons("DB$ Attach | Object$ Remembered"), QStringList{});
    EXPECT_EQ(reasons("DB$ Attach | Object$ Remembered | RememberAttached$ True"), QStringList{});
}

TEST(TargetsNoneAttachSpecTest, AbilityNamingOnlyADefinedHostIsRead)
{
    EXPECT_EQ(reasons("AB$ Attach | Cost$ 1 | Defined$ TriggeredCard"), QStringList{});
    EXPECT_EQ(reasons("AB$ Attach | Cost$ 1 | Defined$ Remembered"), QStringList{});
    // ATTACH-SELF (#2285): Object$ defaults to Self, so a Self host would attach the permanent to itself.
    EXPECT_FALSE(reasons("AB$ Attach | Cost$ 1 | Defined$ Self").isEmpty());
}

TEST(TargetsNoneAttachSpecTest, PlayerHostIsReadWhenNoCardTargetCompetes)
{
    // `Defined$ You` names a player host: the attach handler puts the source on that player (ATTACH-PLAYER,
    // automated by #1781).
    EXPECT_TRUE(reasons("AB$ Attach | Cost$ 1 | Defined$ You").isEmpty());
    // A player host beside a card target that is not the object stays manual.
    EXPECT_EQ(reasons("AB$ Attach | Cost$ 1 | ValidTgts$ Creature | Defined$ You"),
              QStringList{QStringLiteral("param:Attach.Defined")});
}

TEST(TargetsNoneAttachSpecTest, StillRefusedWithNoHostOrObject)
{
    EXPECT_TRUE(reasons("DB$ Attach").contains(QStringLiteral("targets:none")));
    EXPECT_TRUE(reasons("DB$ Attach | Object$ Targeted").contains(QStringLiteral("targets:none")));
    EXPECT_TRUE(reasons("DB$ Attach | Object$ ParentTarget").contains(QStringLiteral("targets:none")));
    EXPECT_TRUE(reasons("AB$ Attach | Cost$ 1").contains(QStringLiteral("targets:none")));
    EXPECT_TRUE(reasons("SP$ Attach").contains(QStringLiteral("targets:none")));
    // An object the parser can't read still refuses, for its own reason.
    EXPECT_FALSE(reasons("DB$ Attach | Object$ Valid Bogus$$Thing").isEmpty());
    // A combined host stays manual.
    EXPECT_FALSE(reasons("AB$ Attach | Cost$ 1 | Defined$ Self & Remembered").isEmpty());
}
