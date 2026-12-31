/** @file ignore_landwalk_test.cpp
 *  @brief `Mode$ IgnoreLandWalk` is a supported static; `ValidKeyword$ Landwalk:X` (or `Landwalk`, or none at all)
 *         and a readable `ValidBlocker$` are read.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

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
    EXPECT_TRUE(reasons(QStringLiteral("S:Mode$ IgnoreLandWalk\n")).isEmpty());
    EXPECT_TRUE(reasons(QStringLiteral("S:Mode$ IgnoreLandWalk | ValidBlocker$ Creature.EnchantedBy\n")).isEmpty());
    EXPECT_FALSE(reasons(QStringLiteral("S:Mode$ IgnoreLandWalk | ValidBlocker$ Creature.NotAProperty\n")).isEmpty());
    EXPECT_FALSE(reasons(QStringLiteral("S:Mode$ IgnoreLandWalk | ValidKeyword$ Landwalk:Forest | ValidCard$ Creature\n")).isEmpty());
}
