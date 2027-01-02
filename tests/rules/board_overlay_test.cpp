/** @file board_overlay_test.cpp
 *  @brief Tests for rules::BoardOverlay read-only overrides, fast-path, base immutability, and uniform id flags.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/board_overlay.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/static_condition.h>

namespace
{

rules::CardFacts permanent(int ownerId, const QStringList &types, bool youControl)
{
    rules::CardFacts f;
    f.typesKnown = true;
    f.types = types;
    f.youControl = youControl;
    f.ownerKnown = true;
    f.ownerId = ownerId;
    f.youOwn = youControl;
    return f;
}

std::shared_ptr<const rules::BoardView> sampleBase()
{
    auto base = std::make_shared<rules::BoardView>();
    base->yourLife = 20;
    base->chosenNumber = 3;
    base->spellsCastThisGame = 5;
    base->yourTurn = false;
    base->battlefield = {
        permanent(1, {QStringLiteral("Creature")}, true),
        permanent(2, {QStringLiteral("Creature")}, false),
        permanent(3, {QStringLiteral("Creature")}, false),
    };
    base->battlefieldControllers = {1, 2, 3};
    base->yourGraveyard = {permanent(1, {QStringLiteral("Artifact")}, true)};
    base->oppGraveyards = {permanent(2, {QStringLiteral("Artifact")}, false)};
    return base;
}

TEST(BoardOverlayTest, NoOverridesFastPathMatchesBase)
{
    const auto base = sampleBase();
    const rules::BoardOverlay overlay(base);
    EXPECT_FALSE(overlay.hasOverrides());
    EXPECT_EQ(overlay.chosenNumber(), 3);
    EXPECT_EQ(overlay.spellsCastThisGame(), 5);
    const rules::CountExpr life = rules::CountExpr::parse(QStringLiteral("Count$YourLifeTotal"), {});
    ASSERT_TRUE(life.isSupported());
    EXPECT_EQ(life.evaluate(overlay), 20);
}

TEST(BoardOverlayTest, ScalarAndNulloptOverridesLeaveBaseUnchanged)
{
    const auto base = sampleBase();
    rules::BoardOverlay overlay(base);
    overlay.setYourLife(7).setChosenNumber(std::nullopt).setSpellsCastThisGame(4).setYourTurn(true);
    EXPECT_TRUE(overlay.hasOverrides());
    EXPECT_EQ(overlay.chosenNumber(), std::nullopt);
    EXPECT_EQ(overlay.spellsCastThisGame(), 4);

    // Base board remains strictly unchanged.
    EXPECT_EQ(base->yourLife, 20);
    EXPECT_EQ(base->chosenNumber, 3);
    EXPECT_EQ(base->spellsCastThisGame, 5);
    EXPECT_EQ(base->yourTurn, false);

    const rules::CountExpr life = rules::CountExpr::parse(QStringLiteral("Count$YourLifeTotal"), {});
    const rules::CountExpr chosen = rules::CountExpr::parse(QStringLiteral("Count$ChosenNumber"), {});
    const rules::CountExpr cast = rules::CountExpr::parse(QStringLiteral("Count$YouCastThisGame"), {});
    EXPECT_EQ(life.evaluate(overlay), 7);
    EXPECT_EQ(chosen.evaluate(overlay), std::nullopt);
    EXPECT_EQ(cast.evaluate(overlay), 4);
}

TEST(BoardOverlayTest, DefenderPlayerIdAppliesWithoutDetachingBattlefield)
{
    const auto base = sampleBase();
    const rules::CardFacts *const baseData = base->battlefield.constData();
    rules::BoardOverlay overlay(base);
    overlay.setDefenderPlayerId(2);

    const rules::BoardView view = overlay.materialize();
    EXPECT_EQ(view.battlefield.constData(), baseData) << "battlefield buffer must stay implicitly shared";

    const rules::CountExpr defCount = rules::CountExpr::parse(QStringLiteral("Count$Valid Creature.DefenderCtrl"), {});
    ASSERT_TRUE(defCount.isSupported());
    EXPECT_EQ(defCount.evaluate(overlay), 1);

    const rules::StaticCondition defCond = rules::StaticCondition::parseParams(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | IsPresent$ Creature.DefenderCtrl | PresentCompare$ EQ1")));
    ASSERT_TRUE(defCond.isSupported());
    EXPECT_EQ(defCond.evaluate(defCond.measure(overlay, {})), rules::Match::Yes);
}

TEST(BoardOverlayTest, TriggeredAttackerControllerIdAppliesToStaticConditionWithoutDetaching)
{
    const auto base = sampleBase();
    const rules::CardFacts *const baseData = base->battlefield.constData();
    rules::BoardOverlay overlay(base);
    overlay.setTriggeredAttackerControllerId(3);

    const rules::BoardView view = overlay.materialize();
    EXPECT_EQ(view.battlefield.constData(), baseData);

    const rules::StaticCondition cond = rules::StaticCondition::parseParams(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | IsPresent$ Creature.ControlledBy TriggeredAttackingPlayer | "
                       "PresentCompare$ EQ1")));
    ASSERT_TRUE(cond.isSupported());
    EXPECT_EQ(cond.evaluate(cond.measure(overlay, {})), rules::Match::Yes);
}

TEST(BoardOverlayTest, ChosenPlayerGraveyardFlagAppliesWithoutDetachingGraveyards)
{
    const auto base = sampleBase();
    const rules::CardFacts *const yourGraveData = base->yourGraveyard.constData();
    const rules::CardFacts *const oppGraveData = base->oppGraveyards.constData();
    rules::BoardOverlay overlay(base);
    overlay.setChosenPlayer(2, false, true);

    const rules::BoardView view = overlay.materialize();
    EXPECT_EQ(view.yourGraveyard.constData(), yourGraveData);
    EXPECT_EQ(view.oppGraveyards.constData(), oppGraveData);

    const rules::CountExpr graveCount =
        rules::CountExpr::parse(QStringLiteral("Count$ValidGraveyard Artifact.ChosenCtrl"), {});
    ASSERT_TRUE(graveCount.isSupported());
    EXPECT_EQ(graveCount.evaluate(overlay), 1);
}

TEST(BoardOverlayTest, CopyIsIndependent)
{
    const auto base = sampleBase();
    rules::BoardOverlay first(base);
    first.setYourLife(10);
    rules::BoardOverlay second = first;
    second.setYourLife(1);
    const rules::CountExpr life = rules::CountExpr::parse(QStringLiteral("Count$YourLifeTotal"), {});
    EXPECT_EQ(life.evaluate(first), 10);
    EXPECT_EQ(life.evaluate(second), 1);
}

} // namespace
