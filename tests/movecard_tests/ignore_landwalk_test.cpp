/** @file ignore_landwalk_test.cpp
*  @brief `Mode$ IgnoreLandWalk` is a supported static; only `ValidKeyword$ Landwalk:X` is read.
*  @ingroup Tests
*/

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rng/rng_abstract.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

TEST(IgnoreLandWalkTest, SupportReasons)
{
    auto reasons = [](const QString &scriptText) {
        const auto script = rules::CardScript::parse(QStringLiteral("Name:Test Unit\nTypes:Artifact\n") + scriptText);
        return rules::checkSupport(script.faces.first()).vetoReasons;
    };
    EXPECT_TRUE(reasons(QStringLiteral("S:Mode$ IgnoreLandWalk | ValidKeyword$ Landwalk:Mountain | Description$ x\n")).isEmpty());
    EXPECT_TRUE(reasons(QStringLiteral("S:Mode$ IgnoreLandWalk | ValidKeyword$ Landwalk:Mountain | EffectZone$ Battlefield\n")).isEmpty());
    EXPECT_FALSE(reasons(QStringLiteral("S:Mode$ IgnoreLandWalk | ValidKeyword$ Landwalk:Mountain | EffectZone$ Command\n")).isEmpty());
    EXPECT_FALSE(reasons(QStringLiteral("S:Mode$ IgnoreLandWalk | ValidKeyword$ Landwalk:Mountain | EffectZone$ Graveyard\n")).isEmpty());
    EXPECT_FALSE(reasons(QStringLiteral("S:Mode$ IgnoreLandWalk | ValidKeyword$ Flying\n")).isEmpty());
    EXPECT_FALSE(reasons(QStringLiteral("S:Mode$ IgnoreLandWalk\n")).isEmpty());
    EXPECT_FALSE(reasons(QStringLiteral("S:Mode$ IgnoreLandWalk | ValidKeyword$ Landwalk:Forest | ValidCard$ Creature\n")).isEmpty());
}
