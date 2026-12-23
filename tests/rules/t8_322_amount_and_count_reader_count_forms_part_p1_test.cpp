// Count forms of the amount reader: the exploited creature, the triggering spell ability's targets, and the
// triggered player's turn numbers. Scripts are made-up cards; the board numbers are filled by hand.
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/turn_history.h>

using namespace rules;

namespace
{

QStringList abilityReasons(const QString &text)
{
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("no ability parsed")}
                                       : support.abilities[0].reasons;
}

bool namesReason(const QStringList &reasons, const QString &prefix)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(prefix)) {
            return true;
        }
    }
    return false;
}

CardFacts creature(int power = 4, int toughness = 3, int cmc = 5)
{
    CardFacts card;
    card.powerKnown = true;
    card.power = power;
    card.toughness = toughness;
    card.cmcKnown = true;
    card.cmc = cmc;
    return card;
}

PlayerStats player(int id)
{
    PlayerStats stats;
    stats.id = id;
    return stats;
}

} // namespace

TEST(T8_322CountForms, ManaCostDevotionReadsTheTriggeringSpell)
{
    const CountExpr red = CountExpr::parseAmount("Count$TriggeredManaCostDevotion.Red", {});
    ASSERT_TRUE(red.isSupported()) << red.unsupported.join(',').toStdString();
    BoardView board;
    EXPECT_EQ(red.evaluate(board), std::nullopt);
    CardFacts card = creature(1, 1, 3);
    card.manaCostKnown = true;
    card.manaCost = "1 R R";
    board.triggeredCard = card;
    EXPECT_EQ(red.evaluate(board), 2);
    // An unknown colour is a real gap, not a silent zero.
    const CountExpr purple = CountExpr::parseAmount("Count$TriggeredManaCostDevotion.Purple", {});
    EXPECT_FALSE(purple.isSupported());
    EXPECT_TRUE(purple.unsupported.contains(QStringLiteral("count:TriggeredManaCostDevotion")));
}

TEST(T8_322CountForms, ExploitedPowerReadsTheEventCard)
{
    const CountExpr expr = CountExpr::parseAmount("TriggeredExploited$CardPower", {});
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.triggeredCard = creature(4, 3, 5);
    EXPECT_EQ(expr.evaluate(board), 4);
}

TEST(T8_322CountForms, DamageToTheTriggeredPlayersOpponents)
{
    const CountExpr expr = CountExpr::parseAmount("TriggeredPlayer$DamageToOppsThisTurn", {});
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no turn history: stays manual
    board.viewerId = 1;
    board.triggeredPlayerId = 2;
    board.playerStats = {player(1), player(2), player(3)};
    auto history = std::make_shared<TurnHistory>();
    history->damageTaken = {{1, 3}, {2, 5}, {3, 2}};
    board.turnHistory = history;
    // Every player but the triggered one, so the damage to 2 itself does not count.
    EXPECT_EQ(expr.evaluate(board), 5);
}

TEST(T8_322CountForms, DamageToOpponentsFallsBackToTheViewersOpponents)
{
    const CountExpr expr = CountExpr::parseAmount("TriggeredPlayer$DamageToOppsThisTurn", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.viewerId = 1;
    board.triggeredPlayerId = 1; // the triggered player is the caster, whose opponents are known
    board.opponentIds = {2, 3};
    auto history = std::make_shared<TurnHistory>();
    history->damageTaken = {{1, 9}, {2, 4}, {3, 1}};
    board.turnHistory = history;
    EXPECT_EQ(expr.evaluate(board), 5);
}

TEST(T8_322CountForms, LifeStartedThisTurnWithReadsTheTurnStartLife)
{
    const CountExpr expr = CountExpr::parseAmount("TriggeredPlayer$LifeStartedThisTurnWith", {});
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    BoardView board;
    board.triggeredPlayerId = 2;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    // Not recorded is unknown, never 0: a player with no entry stays manual.
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    history->lifeStarted = {{1, 40}, {2, 17}};
    EXPECT_EQ(expr.evaluate(board), 17);
    EXPECT_EQ(expr.evaluate(BoardView{}), std::nullopt);
}

TEST(T8_322CountForms, SpellAbilityTargetsAreFilteredByTheSelector)
{
    const CountExpr expr =
        CountExpr::parseAmount("TriggerObjectsSpellAbilityTargets$Valid Creature.YouCtrl,Vehicle.YouCtrl", {});
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no arrows read: stays manual
    CardFacts mine = creature();
    mine.typesKnown = true;
    mine.types = {QStringLiteral("Creature")};
    mine.youControl = true;
    CardFacts vehicle = mine;
    vehicle.types = {QStringLiteral("Artifact"), QStringLiteral("Vehicle")};
    CardFacts theirs = mine;
    theirs.youControl = false;
    board.triggeredSpellAbilityTargets = QList<CardFacts>{mine, vehicle, theirs};
    EXPECT_EQ(expr.evaluate(board), 2);
    board.triggeredSpellAbilityTargets = QList<CardFacts>{};
    EXPECT_EQ(expr.evaluate(board), 0); // a spell with no matching targets is a real zero
}

TEST(T8_322CountForms, ManaCostDevotionTriggerChainIsSupported)
{
    const QStringList reasons = abilityReasons(QStringLiteral(
        "Name:Test Phoenix\nManaCost:R R\nTypes:Creature Phoenix\nPT:2/2\n"
        "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Graveyard | "
        "Execute$ TrigPutCounter | TriggerDescription$ Whenever you cast a spell, put a flame counter on CARDNAME "
        "for each {R} in that spell's mana cost.\n"
        "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ FLAME | CounterNum$ X\n"
        "SVar:X:Count$TriggeredManaCostDevotion.Red\n"));
    EXPECT_FALSE(namesReason(reasons, QStringLiteral("count:TriggeredManaCostDevotion")))
        << reasons.join(", ").toStdString();
}

TEST(T8_322CountForms, ExploitTriggerChainIsSupported)
{
    const QStringList reasons = abilityReasons(QStringLiteral(
        "Name:Test Geneticist\nManaCost:B G U\nTypes:Legendary Creature Human Scientist\nPT:1/4\n"
        "T:Mode$ Exploited | ValidCard$ Creature.nonHuman | ValidSource$ Creature.YouCtrl | "
        "TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ Whenever a creature you control "
        "exploits a non-Human creature, you gain life equal to its power.\n"
        "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
        "SVar:X:TriggeredExploited$CardPower\n"));
    EXPECT_FALSE(namesReason(reasons, QStringLiteral("count:TriggeredExploited")))
        << reasons.join(", ").toStdString();
}

TEST(T8_322CountForms, TriggeredPlayerCountsInAPhaseTriggerAreSupported)
{
    const QStringList reasons = abilityReasons(QStringLiteral(
        "Name:Test Antagonism\nManaCost:3 R\nTypes:Enchantment\n"
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Player | Execute$ TeaseYou | TriggerZones$ Battlefield | "
        "TriggerDescription$ At the beginning of each player's end step, CARDNAME deals 2 damage to that player.\n"
        "SVar:TeaseYou:DB$ DealDamage | Defined$ TriggeredPlayer | NumDmg$ X\n"
        "SVar:X:TriggeredPlayer$DamageToOppsThisTurn\n"));
    EXPECT_FALSE(namesReason(reasons, QStringLiteral("count:TriggeredPlayer$DamageToOppsThisTurn")))
        << reasons.join(", ").toStdString();
    const QStringList lifeReasons = abilityReasons(QStringLiteral(
        "Name:Test Baron\nManaCost:4 B B\nTypes:Legendary Creature Vampire Noble\nPT:4/4\n"
        "T:Mode$ LosesGame | ValidPlayer$ Player.Other | TriggerZones$ Battlefield | Execute$ TrigGain | "
        "TriggerDescription$ Whenever another player loses the game, you gain life equal to that player's life "
        "total as the turn began.\n"
        "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
        "SVar:X:TriggeredPlayer$LifeStartedThisTurnWith\n"));
    EXPECT_FALSE(namesReason(lifeReasons, QStringLiteral("count:TriggeredPlayer$LifeStartedThisTurnWith")))
        << lifeReasons.join(", ").toStdString();
}

TEST(T8_322CountForms, SpellAbilityTargetsTriggerChainIsSupported)
{
    const QStringList reasons = abilityReasons(QStringLiteral(
        "Name:Test Coupe\nManaCost:no cost\nTypes:Legendary Artifact Vehicle\nPT:2/2\n"
        "T:Mode$ SpellCast | ValidActivatingPlayer$ You | TargetsValid$ Creature.YouCtrl,Vehicle.YouCtrl | "
        "Execute$ TrigPutCounters | TriggerDescription$ Whenever you cast a spell that targets one or more creatures "
        "or Vehicles you control, put that many +1/+1 counters on CARDNAME.\n"
        "SVar:TrigPutCounters:DB$ PutCounter | CounterType$ P1P1 | CounterNum$ X\n"
        "SVar:X:TriggerObjectsSpellAbilityTargets$Valid Creature.YouCtrl,Vehicle.YouCtrl\n"));
    EXPECT_FALSE(namesReason(reasons, QStringLiteral("count:TriggerObjectsSpellAbilityTargets")))
        << reasons.join(", ").toStdString();
}

TEST(T8_322CountForms, SpellAbilityTargetsNeedASpellCastTrigger)
{
    // The same count on a trigger that never casts a spell is not accepted: the arrows it reads would not exist.
    const CountExpr expr = CountExpr::parseAmount("TriggerObjectsSpellAbilityTargets$Valid Creature.YouCtrl", {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_TRUE(triggerValuesReadable(
        expr, triggerScopeFor(ScriptAbility::parse("Mode$ SpellCast | ValidActivatingPlayer$ You"))));
    EXPECT_FALSE(triggerValuesReadable(
        expr, triggerScopeFor(ScriptAbility::parse("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You"))));
}

TEST(T8_322CountForms, TriggeredPlayerCountsNeedATriggeredPlayer)
{
    const CountExpr damage = CountExpr::parseAmount("TriggeredPlayer$DamageToOppsThisTurn", {});
    const CountExpr life = CountExpr::parseAmount("TriggeredPlayer$LifeStartedThisTurnWith", {});
    ASSERT_TRUE(damage.isSupported() && life.isSupported());
    const TriggerScope phase =
        triggerScopeFor(ScriptAbility::parse("Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Player"));
    EXPECT_TRUE(triggerValuesReadable(damage, phase));
    EXPECT_TRUE(triggerValuesReadable(life, phase));
    const TriggerScope exploited = triggerScopeFor(ScriptAbility::parse("Mode$ Exploited | ValidCard$ Creature"));
    EXPECT_FALSE(triggerValuesReadable(damage, exploited));
    EXPECT_FALSE(triggerValuesReadable(life, exploited));
}
