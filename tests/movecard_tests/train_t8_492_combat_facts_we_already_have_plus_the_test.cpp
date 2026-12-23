/** @file train_t8_492_combat_facts_we_already_have_plus_the_test.cpp
 *  @brief t8-492: firstTurnControlled means "came under control this turn", the LKI "attacking you" spelling,
 *         ValidAll over combat facts, damage taken last turn, wasAttackedThisTurnBy and MustAttack's
 *         AffectedZone$ Battlefield. Made-up scripts and facts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rng/rng_abstract.h>

#include <memory>

using namespace rules;

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

CardFacts creature(const QStringList &types)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = types;
    return card;
}

} // namespace

// ------------------------------------------------------------------ firstTurnControlled

TEST(T8_492CombatFacts, FirstTurnControlledMeansCameUnderControlThisTurn)
{
    const ValidSelector plain = ValidSelector::parse(QStringLiteral("Creature.firstTurnControlled"));
    const ValidSelector negated = ValidSelector::parse(QStringLiteral("Creature.!firstTurnControlled"));
    ASSERT_TRUE(plain.isSupported());
    ASSERT_TRUE(negated.isSupported());

    CardFacts bear = creature({QStringLiteral("Creature"), QStringLiteral("Bear")});
    EXPECT_EQ(plain.matches(bear), Match::Unknown);

    bear.controlledSinceTurnKnown = true;
    // Summoning sick: it came under its controller's control this turn, so firstTurnControlled holds.
    bear.controlledSinceTurnStart = false;
    EXPECT_EQ(plain.matches(bear), Match::Yes);
    EXPECT_EQ(negated.matches(bear), Match::No);

    // Controlled since the turn began: it did not come under control this turn.
    bear.controlledSinceTurnStart = true;
    EXPECT_EQ(plain.matches(bear), Match::No);
    EXPECT_EQ(negated.matches(bear), Match::Yes);
}

// ------------------------------------------------------------------ attackingYouOrYourPWLKI

TEST(T8_492CombatFacts, AttackingYouOrYourPWLKIReadsTheSameFact)
{
    const ValidSelector plain =
        ValidSelector::parse(QStringLiteral("Creature.attackingYouOrYourPW"), false, false, true);
    const ValidSelector lki =
        ValidSelector::parse(QStringLiteral("Creature.attackingYouOrYourPWLKI"), false, false, true);
    ASSERT_TRUE(plain.isSupported());
    ASSERT_TRUE(lki.isSupported());

    CardFacts attacker = creature({QStringLiteral("Creature")});
    attacker.attacking = true;
    attacker.attackingYouKnown = true;
    attacker.attackingYou = true;
    EXPECT_EQ(plain.matches(attacker), Match::Yes);
    EXPECT_EQ(lki.matches(attacker), Match::Yes);

    attacker.attackingYou = false;
    EXPECT_EQ(plain.matches(attacker), Match::No);
    EXPECT_EQ(lki.matches(attacker), Match::No);

    // An unread attack is Unknown for both spellings, never a wrong No.
    attacker.attackingYouKnown = false;
    EXPECT_EQ(plain.matches(attacker), Match::Unknown);
    EXPECT_EQ(lki.matches(attacker), Match::Unknown);
}

// ------------------------------------------------------------------ ValidAll over combat facts

TEST(T8_492CombatFacts, ValidAllLeavesOutHandAndLibraryForCombatSelectors)
{
    const CountExpr count = CountExpr::parse(QStringLiteral("Count$ValidAll Creature.attackingYouOrYourPWLKI"), {});
    ASSERT_TRUE(count.isSupported());

    BoardView board;
    board.viewerId = 0;
    board.opponentIds = {1};
    CardFacts attacker = creature({QStringLiteral("Creature")});
    attacker.youControl = true;
    attacker.attacking = true;
    attacker.attackingYouKnown = true;
    attacker.attackingYou = true;
    board.battlefield = {attacker};
    board.commandKnown = true;
    board.exileKnown = true;
    // The caster's hand and library hold cards whose combat references are unreadable: nothing there is in combat,
    // so a combat selector must not make the count manual.
    CardFacts inHand = creature({QStringLiteral("Creature")});
    inHand.offBattlefield = true;
    board.yourHand = QList<CardFacts>{inHand};
    board.yourLibrary = QList<CardFacts>{inHand};

    EXPECT_EQ(count.evaluate(board), std::optional<int>(1));
}

TEST(T8_492CombatFacts, ValidAllStillKeepsTheHandGuardForOrdinarySelectors)
{
    // A selector that could match another player's hidden cards still stays manual.
    const CountExpr count = CountExpr::parse(QStringLiteral("Count$ValidAll Creature.OppCtrl"), {});
    EXPECT_FALSE(count.isSupported());
}

// ------------------------------------------------------------------ damage taken last turn

TEST(T8_492CombatFacts, DamageTakenLastTurnReadsTheCarriedHistory)
{
    const CountExpr count =
        CountExpr::parse(QStringLiteral("PlayerCountOpponents$HasPropertywasDealtDamageLastTurn"), {});
    ASSERT_TRUE(count.isSupported());
    const CountExpr combat =
        CountExpr::parse(QStringLiteral("PlayerCountOpponents$HasPropertywasDealtCombatDamageLastTurn"), {});
    ASSERT_TRUE(combat.isSupported());

    auto history = std::make_shared<TurnHistory>();
    history->damageTakenLastTurn = {{0, 5}, {1, 2}, {2, 3}};
    history->combatDamageTakenLastTurn = {{0, 4}, {1, 1}, {2, 0}};
    // This turn's damage is different and must not be read.
    history->damageTaken = {{0, 7}, {1, 6}, {2, 6}};
    history->combatDamageTaken = {{0, 7}, {1, 6}, {2, 6}};

    BoardView board;
    board.viewerId = 0;
    board.opponentIds = {1, 2};
    board.turnHistory = history;
    EXPECT_EQ(count.evaluate(board), std::optional<int>(2));
    EXPECT_EQ(combat.evaluate(board), std::optional<int>(1));

    // A first turn has no last turn: the carried maps are empty and the count is 0, not this turn's total.
    auto fresh = std::make_shared<TurnHistory>();
    fresh->damageTaken = {{1, 6}};
    board.turnHistory = fresh;
    EXPECT_EQ(count.evaluate(board), std::optional<int>(0));
}

// ------------------------------------------------------------------ wasAttackedThisTurnBy

TEST(T8_492CombatFacts, LosesGameValidPlayerReadsWasAttackedThisTurnBy)
{
    const QString line = QStringLiteral("Mode$ LosesGame | ValidPlayer$ Player.Other+wasAttackedThisTurnBy "
                                        "Assassin.YouCtrl | Execute$ TrigDraw");
    CardFace face;
    face.triggers.append(ScriptAbility::parse(line));
    face.svars.insert(QStringLiteral("TrigDraw"), QStringLiteral("DB$ Draw | NumCards$ 1"));
    const FaceSupport support = checkSupport(face);
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities.first().reasons.isEmpty())
        << support.abilities.first().reasons.join(QLatin1Char(',')).toStdString();

    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_EQ(spec.player, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_EQ(spec.playerAttackedBy.source, QStringLiteral("Assassin.YouCtrl"));
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::LosesGame);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    CardFacts assassin = creature({QStringLiteral("Creature"), QStringLiteral("Assassin")});
    assassin.youControl = true;
    assassin.attacking = true;
    context.subjectAttackersThisTurn = {assassin};
    EXPECT_TRUE(rule->matches(spec, context));
    context.subjectAttackersThisTurn.first().types = {QStringLiteral("Creature"), QStringLiteral("Bear")};
    EXPECT_FALSE(rule->matches(spec, context));
}

// ------------------------------------------------------------------ MustAttack AffectedZone

TEST(T8_492CombatFacts, MustAttackReadsAffectedZoneBattlefield)
{
    const CombatRestriction battlefield = CombatRestriction::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ MustAttack | ValidCreature$ Creature | MustAttack$ Player | AffectedZone$ Battlefield")));
    EXPECT_EQ(battlefield.kind, CombatRestriction::MustAttack);
    EXPECT_TRUE(battlefield.isSupported()) << battlefield.reasons.join(QLatin1Char(',')).toStdString();

    // Another zone is not enforced, so it keeps its reason instead of being counted automated.
    const CombatRestriction other = CombatRestriction::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ MustAttack | ValidCreature$ Creature | MustAttack$ Player | AffectedZone$ Graveyard")));
    EXPECT_FALSE(other.isSupported());
}
