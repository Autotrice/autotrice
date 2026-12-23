/** @file t8_241_amount_and_count_reader_smaller_keys_part_p1_test.cpp
 *  @brief T8-241 (part 1): the amount and count reader reads a card property off the
 *         `TriggerObjectsAttackers$` list (the attackers of the triggering declaration), not only its count and a
 *         `Valid` filter: Aloy, Savior of Meridian's `$GreatestCardPower` and Witch-king, Sky Scourge's summed
 *         `$CardPower`.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;
using rules::TriggerScope;
using rules::TriggerSpec;

namespace
{

CardFacts attacker(int power, int toughness = 1)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = {QStringLiteral("Creature")};
    card.powerKnown = true; // power and toughness are meaningful together
    card.power = power;
    card.toughness = toughness;
    return card;
}

const QList<CardFacts> twoAttackers = {attacker(2), attacker(5)};

CountExpr parse(const char *text)
{
    const CountExpr expr = CountExpr::parseAmount(QString::fromLatin1(text), {});
    EXPECT_TRUE(expr.isSupported()) << text << ' ' << expr.unsupported.join(',').toStdString();
    return expr;
}

} // namespace

// Aloy, Savior of Meridian: `SVar:X:TriggerObjectsAttackers$GreatestCardPower`.
TEST(T8_241AmountAndCountReaderSmallerKeysPartP1, AttackersGreatestCardPower)
{
    const CountExpr expr = parse("TriggerObjectsAttackers$GreatestCardPower");
    EXPECT_TRUE(expr.usesTriggerAttackerCount()); // the declaration is the only event that supplies the list
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // unset outside an attack trigger: no guess
    board.triggeredAttackers = twoAttackers;
    EXPECT_EQ(expr.evaluate(board), 5);
}

// Witch-king, Sky Scourge: `SVar:X:TriggerObjectsAttackers$CardPower`, the attackers' total power.
TEST(T8_241AmountAndCountReaderSmallerKeysPartP1, AttackersCardPowerSums)
{
    const CountExpr expr = parse("TriggerObjectsAttackers$CardPower");
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.triggeredAttackers = twoAttackers;
    EXPECT_EQ(expr.evaluate(board), 7);
}

// The whole list-property family is accepted for the attackers, like every other list head.
TEST(T8_241AmountAndCountReaderSmallerKeysPartP1, AttackersReadOtherCardProps)
{
    BoardView board;
    board.triggeredAttackers = twoAttackers;
    EXPECT_EQ(parse("TriggerObjectsAttackers$CardToughness").evaluate(board), 2);
    board.triggerAttackerCount = 2;
    EXPECT_EQ(parse("TriggerObjectsAttackers$Amount").evaluate(board), 2);
    EXPECT_EQ(parse("TriggerObjectsAttackers$Valid Creature").evaluate(board), 2);
    // An unknown property is still refused, naming the list and property.
    const CountExpr bad = CountExpr::parseAmount("TriggerObjectsAttackers$NoSuchProp", {});
    EXPECT_FALSE(bad.isSupported());
    EXPECT_TRUE(bad.unsupported.join(',').contains(QLatin1String("TriggerObjectsAttackers$NoSuchProp")))
        << bad.unsupported.join(',').toStdString();
}

// The attackers list is a declaration value: a trigger of another event can't supply it.
TEST(T8_241AmountAndCountReaderSmallerKeysPartP1, AttackersListIsAttackersDeclaredOnly)
{
    const TriggerScope declared = rules::triggerScopeFor(TriggerSpec::Event::AttackersDeclared);
    EXPECT_TRUE(declared.hasAttackerCount);
    const TriggerScope entered = rules::triggerScopeFor(TriggerSpec::Event::Entered);
    EXPECT_FALSE(entered.hasAttackerCount);
}

// Amber Gristle O'Maul: "draw a card for each player being attacked" -- the single-attacker Attacks
// trigger knows its defender, so PlayerCountPropertyYou$OpponentsAttackedThisCombat is readable there too.
TEST(T8_241AmountAndCountReaderSmallerKeysPartP1, OpponentsAttackedCountOnSingleAttacker)
{
    const TriggerScope attacks = rules::triggerScopeFor(TriggerSpec::Event::Attacks);
    EXPECT_TRUE(attacks.hasOpponentsAttackedCount);
    rules::CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("PlayerCountPropertyYou$OpponentsAttackedThisCombat"));
    const rules::ScriptAbility draw = rules::ScriptAbility::parse(QStringLiteral("DB$ Draw | NumCards$ X"));
    EXPECT_TRUE(rules::checkAbilityChain(face, draw, attacks).isEmpty());
    EXPECT_FALSE(
        rules::checkAbilityChain(face, draw, rules::triggerScopeFor(TriggerSpec::Event::Entered)).isEmpty());
}

// Curator of Sun's Creation: "whenever you discover, discover again for the same value" --
// `SVar:X:TriggerCount$Amount` reads the N of the Discover event that set the trigger off.
TEST(T8_241AmountAndCountReaderSmallerKeysPartP1, DiscoverTriggerExposesItsAmount)
{
    EXPECT_TRUE(rules::triggerScopeFor(TriggerSpec::Event::Discover).hasTriggerAmount);
    rules::CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("TriggerCount$Amount"));
    const rules::ScriptAbility discover = rules::ScriptAbility::parse(QStringLiteral("DB$ Discover | Num$ X"));
    const QStringList reasons =
        rules::checkAbilityChain(face, discover, rules::triggerScopeFor(TriggerSpec::Event::Discover));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
    // Another event carries no amount, so the same link stays manual there.
    EXPECT_FALSE(
        rules::checkAbilityChain(face, discover, rules::triggerScopeFor(TriggerSpec::Event::Entered)).isEmpty());
}
