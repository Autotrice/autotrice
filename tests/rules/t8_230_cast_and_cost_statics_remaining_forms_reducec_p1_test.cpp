/** @file t8_230_cast_and_cost_statics_remaining_forms_reducec_p1_test.cpp
 *  @brief Cast and cost statics, remaining forms (part 1): ReduceCost's `Condition$ Night`, `IsPresent$ ... |
 *         PresentZone$ Hand` and `ValidTarget$ Player.EnchantedBy`. Lines are `S:` values in Forge's script syntax;
 *         the cards themselves are not copied.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
QStringList coverageReasons(const char *line)
{
    CardFace face;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}
CostModifier mod(const char *line)
{
    return CostModifier::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
CardFacts card(const QStringList &types)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = types;
    facts.ownerKnown = true;
    facts.youOwn = true;
    return facts;
}
} // namespace

// COST-COND: `Condition$ Night` is the game's day/night state, which a running game knows. A board that did not
// fill it answers Unknown (the cost is not priced), never "it is day".
TEST(CostModifierNight, NightConditionIsReadAndMeasured)
{
    EXPECT_TRUE(coverageReasons("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 2 | "
                                "EffectZone$ All | Condition$ Night")
                    .isEmpty());
    const CostModifier m = mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 2 | "
                               "EffectZone$ All | Condition$ Night");
    ASSERT_TRUE(m.isSupported());
    ASSERT_TRUE(m.condition.conditional);
    EXPECT_EQ(m.condition.named, "Night");
    BoardView board;
    EXPECT_EQ(m.condition.evaluate(m.condition.measure(board, {})), Match::Unknown);
    board.isNight = true;
    EXPECT_EQ(m.condition.evaluate(m.condition.measure(board, {})), Match::Yes);
    board.isNight = false;
    EXPECT_EQ(m.condition.evaluate(m.condition.measure(board, {})), Match::No);
}

// COST-COND: a typed `IsPresent$` in hand is matched against the cards of the caster's own hand. A hand only
// known by its size can't answer it: that stays Unknown instead of counting every card as a match.
TEST(CostModifierHandZone, TypedSelectorInHandIsMatchedAgainstTheHandCards)
{
    const char *line = "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 2 | EffectZone$ All | "
                       "IsPresent$ Land.YouOwn | PresentZone$ Hand | PresentCompare$ EQ0";
    EXPECT_TRUE(coverageReasons(line).isEmpty());
    const CostModifier m = mod(line);
    ASSERT_TRUE(m.isSupported());
    ASSERT_TRUE(m.condition.hasPresence);
    EXPECT_EQ(m.condition.presentZone, "Hand");
    EXPECT_EQ(m.condition.presentPlayer, "You");

    BoardView board;
    EXPECT_EQ(m.condition.evaluate(m.condition.measure(board, {})), Match::Unknown); // nothing listed
    board.yourHandSize = 2;
    EXPECT_EQ(m.condition.evaluate(m.condition.measure(board, {})), Match::Unknown); // a size is not a typed count
    board.yourHand = QList<CardFacts>{card({"Land"})};
    EXPECT_EQ(m.condition.evaluate(m.condition.measure(board, {})), Match::No); // one land: EQ0 fails
    board.yourHand = QList<CardFacts>{card({"Creature"}), card({"Instant"})};
    EXPECT_EQ(m.condition.evaluate(m.condition.measure(board, {})), Match::Yes); // no land in hand
}

// #2999: the You-scope of a typed hand selector is read per comma alternative and per `.`/`+` qualifier token, never
// as a substring: `Creature.YouOwn,Artifact` also counts an opponent's Artifact, `Creature.Other+YouOwn` is yours.
TEST(CostModifierHandZone, YouScopeIsReadPerAlternativeAndQualifier)
{
    auto cond = [](const char *selector) {
        return StaticCondition::parseParams(ScriptAbility::parse(QStringLiteral("Mode$ Continuous | IsPresent$ ") +
                                                                 QString::fromLatin1(selector) +
                                                                 QStringLiteral(" | PresentZone$ Hand")),
                                         false, true);
    };
    EXPECT_FALSE(cond("Creature.YouOwn,Artifact").isSupported());
    EXPECT_TRUE(cond("Creature.YouOwn,Artifact.YouCtrl").isSupported());
    const StaticCondition chained = cond("Creature.Other+YouOwn");
    EXPECT_TRUE(chained.isSupported());
    EXPECT_EQ(chained.presentPlayer, "You");
}

// #2999: a caller whose board does not list the hand (an AB$ activation gate, a non-cost static) keeps the typed Hand
// selector as a reason: it would measure Unknown, which an activation gate lets through and a static never applies.
TEST(CostModifierHandZone, TypedHandSelectorIsRefusedWhereTheHandIsNotListed)
{
    const ScriptAbility line =
        ScriptAbility::parse("Mode$ Continuous | IsPresent$ Land.YouOwn | PresentZone$ Hand | PresentCompare$ EQ0");
    EXPECT_FALSE(StaticCondition::parseParams(line).isSupported());
    EXPECT_TRUE(StaticCondition::parseParams(line, false, true).isSupported());
    EXPECT_FALSE(StaticCondition::parseParams(line, true, true).isSupported()); // a trigger gate never reads it
}

// A selector every card in a hand meets is still counted by the hand's size alone, as before.
TEST(CostModifierHandZone, PlainCardSelectorIsCountedBySize)
{
    const StaticCondition c = StaticCondition::parseParams(
        ScriptAbility::parse("Mode$ Continuous | IsPresent$ Card.YouOwn | PresentZone$ Hand"));
    ASSERT_TRUE(c.isSupported());
    BoardView board;
    board.yourHandSize = 2;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
}

// COST-S1: `Type$ Foretell` is the foretell special action's cost, priced by the foretell payment and never by
// ordinary spell pricing. `FirstForetell$ True` limits it to the first card foretold each turn, which the server
// counts from the exile.
TEST(CostModifierForetell, TypeForetellIsASpecialActionNotASpell)
{
    const CostModifier m = mod("Mode$ ReduceCost | ValidCard$ Card | Type$ Foretell | Amount$ 2 | "
                               "FirstForetell$ True | Activator$ You");
    EXPECT_TRUE(m.isSupported());
    EXPECT_EQ(m.applies, CostModifier::Applies::SpecialAction);
    EXPECT_EQ(m.amount, 2);
    EXPECT_EQ(m.activator, CostModifier::Activator::You);
    EXPECT_EQ(mod("Mode$ ReduceCost | Type$ Spell | Amount$ 1").applies, CostModifier::Applies::Spell);
}

// COST-COND: `ValidTarget$ Player.EnchantedBy` is a player word (the player the source Aura is attached to), not
// a card selector; the server matches it against the arrows' player targets.
TEST(CostModifierValidTarget, PlayerEnchantedByIsReadAsAPlayerTarget)
{
    const CostModifier m =
        mod("Mode$ ReduceCost | ValidTarget$ Player.EnchantedBy | Activator$ You | Type$ Spell | Amount$ 1");
    EXPECT_TRUE(m.isSupported());
    EXPECT_TRUE(m.hasValidTarget);
    EXPECT_TRUE(m.validTargetEnchantedPlayer);
    // The card half of a mixed list still parses.
    const CostModifier mix =
        mod("Mode$ ReduceCost | ValidTarget$ Player.EnchantedBy,Card.Self | Type$ Spell | Amount$ 1");
    EXPECT_TRUE(mix.isSupported());
    EXPECT_TRUE(mix.validTargetEnchantedPlayer);
    // A player word nothing reads stays manual.
    EXPECT_FALSE(mod("Mode$ ReduceCost | ValidTarget$ Player.SomeWhereElse | Type$ Spell | Amount$ 1").isSupported());
}
