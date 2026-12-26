/** @file t5_count_playercount_test.cpp
 *  @brief T5a: `PlayerCount<set>$<prop>` reads one property over a player set (the set is the players the operand
 *         names, the property is one entry of the table: a public number, an extreme, a `HasProperty` test, a
 *         condition or a turn-history tally).
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <memory>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;
using rules::PlayerStats;
using rules::TurnAttacker;
using rules::TurnDamageEvent;
using rules::TurnHistory;

namespace
{

PlayerStats player(int id, bool you, int life, int hand = 0, int graveyard = 0, int library = 0)
{
    PlayerStats stats;
    stats.id = id;
    stats.you = you;
    stats.life = life;
    stats.hand = hand;
    stats.graveyard = graveyard;
    stats.library = library;
    return stats;
}

CardFacts creature()
{
    CardFacts card;
    card.typesKnown = true;
    card.types = {QStringLiteral("Creature")};
    return card;
}

/// You (id 0, 10 life), two opponents (id 1, 25 life, 2 hand; id 2, 15 life, 6 hand).
BoardView board()
{
    BoardView view;
    view.viewerId = 0;
    view.playerCount = 3;
    view.opponentCount = 2;
    view.opponentIds = {1, 2};
    view.registeredPlayerIds = QList<int>{0, 1, 2};
    view.playerStats = {player(0, true, 10, 7, 0, 30), player(1, false, 25, 2, 5, 20), player(2, false, 15, 6, 1, 10)};
    return view;
}

std::optional<int> eval(const char *text, const BoardView &view, const QMap<QString, QString> &svars = {})
{
    const CountExpr expr = CountExpr::parseAmount(QString::fromLatin1(text), svars);
    EXPECT_TRUE(expr.isSupported()) << text << ' ' << expr.unsupported.join(',').toStdString();
    return expr.evaluate(view);
}

} // namespace

TEST(T5CountPlayerCount, SetSizes)
{
    BoardView view = board();
    view.registeredPlayerIds = QList<int>{0, 1, 2, 9};
    view.lostPlayerIds = QList<int>{9};
    view.rememberedPlayerIds = QList<int>{1};
    EXPECT_EQ(eval("PlayerCountPlayers$Amount", view), 3);
    EXPECT_EQ(eval("PlayerCountOpponents$Amount", view), 2);
    EXPECT_EQ(eval("PlayerCountOther$Amount", view), 2); // "each other player"
    EXPECT_EQ(eval("PlayerCountPropertyYou$Amount", view), 1);
    EXPECT_EQ(eval("PlayerCountRemembered$Amount", view), 1);
    EXPECT_EQ(eval("PlayerCountHasLost$Amount", view), 1);
    // Registered sets include players who already left the game.
    EXPECT_EQ(eval("PlayerCountRegisteredOpponents$Amount", view), 3);
    EXPECT_EQ(eval("PlayerCountDefinedRegistered.Other$Amount", view), 3);
}

TEST(T5CountPlayerCount, NumbersOverASet)
{
    BoardView view = board();
    // A plain number is the sum over the set (Enemy of Enlightenment: each card in your opponents' hands).
    EXPECT_EQ(eval("PlayerCountOpponents$CardsInHand", view), 8);
    EXPECT_EQ(eval("PlayerCountPlayers$LifeTotal", view), 50);
    // Highest / Lowest keep their own min/max node.
    EXPECT_EQ(eval("PlayerCountOpponents$HighestLifeTotal", view), 25);
    EXPECT_EQ(eval("PlayerCountOpponents$LowestLifeTotal", view), 15);
    view.rememberedPlayerIds = QList<int>{2};
    EXPECT_EQ(eval("PlayerCountRemembered$LifeTotal", view), 15);
    EXPECT_EQ(eval("PlayerCountRemembered$LifeTotal/HalfUp", view), 8);
    EXPECT_EQ(eval("PlayerCountRemembered$Counters.Poison", view), 0);
}

TEST(T5CountPlayerCount, HighestValidOverOtherPlayers)
{
    BoardView view = board();
    CardFacts mine = creature();
    mine.youControl = true;
    CardFacts theirs = creature();
    view.battlefield = {mine, theirs, theirs, theirs};
    view.battlefieldControllers = {0, 1, 1, 2};
    // The most creatures any other player controls (Advice from the Fae).
    EXPECT_EQ(eval("PlayerCountOther$HighestValid Creature.YouCtrl", view), 2);
}

TEST(T5CountPlayerCount, TurnHistoryTallies)
{
    BoardView view = board();
    auto history = std::make_shared<TurnHistory>();
    view.turnHistory = history;
    history->lifeLost = {{0, 4}, {1, 2}, {2, 3}};
    history->discarded = {{0, 1}, {2, 2}};
    EXPECT_EQ(eval("PlayerCountPlayers$LifeLostThisTurn", view), 9);   // Tainted Sigil
    EXPECT_EQ(eval("PlayerCountOpponents$LifeLostThisTurn", view), 5); // Azula's condition stat
    EXPECT_EQ(eval("PlayerCountPlayers$ConditionGE1 CardsDiscardedThisTurn", view), 2);
    EXPECT_EQ(eval("PlayerCountDefinedRegistered.Other$HasPropertyLostLifeThisTurn", view), 2);
}

TEST(T5CountPlayerCount, ConditionComparesEachPlayersNumber)
{
    BoardView view = board();
    view.startingLife = 20;
    const QMap<QString, QString> svars = {
        {"Z", "PlayerCountDefinedPlayer.PlayerUID_RelativePlayerUID$StartingLife/HalfDown"}};
    // Anya: opponents below half their starting life.
    EXPECT_EQ(eval("PlayerCountOpponents$ConditionLTZ LifeTotal", view, svars), 0);
    view.playerStats[2].life = 9;
    EXPECT_EQ(eval("PlayerCountOpponents$ConditionLTZ LifeTotal", view, svars), 1);
}

TEST(T5CountPlayerCount, HasPropertyLifeComparison)
{
    BoardView view = board();
    view.triggeredAttackedTargetId = 2; // the attacked opponent, 15 life
    QMap<QString, QString> svars = {{"X", "3"}};
    EXPECT_EQ(eval("PlayerCountDefinedTriggeredAttackedTarget$HasPropertylifeGTX", view, svars), 1);
    svars["X"] = "PlayerCountOpponents$LowestLifeTotal";
    EXPECT_EQ(eval("PlayerCountDefinedTriggeredAttackedTarget$HasPropertylifeGTX", view, svars), 0);
}

TEST(T5CountPlayerCount, HasPropertyTests)
{
    BoardView view = board();
    CardFacts mine = creature();
    mine.youControl = true;
    CardFacts theirs = creature();
    view.battlefield = {mine, mine, theirs, theirs, theirs};
    view.battlefieldControllers = {0, 0, 1, 2, 2};
    EXPECT_EQ(eval("PlayerCountOpponents$HasPropertyhasFewerCreaturesInPlayThanYou", view), 1);
    view.rememberedPlayerIds = QList<int>{1};
    EXPECT_EQ(eval("PlayerCountOpponents$HasPropertyIsRememberedOrController", view), 1);
    auto history = std::make_shared<TurnHistory>();
    view.turnHistory = history;
    TurnAttacker attacker;
    attacker.defenderId = 2;
    history->attackers.append(attacker);
    EXPECT_EQ(eval("PlayerCountPlayers$HasPropertyDefending", view), 1); // Pack Attack
    history->combatsBegun = 1; // another combat: the earlier attack no longer counts
    EXPECT_EQ(eval("PlayerCountPlayers$HasPropertyDefending", view), 0);
}

TEST(T5CountPlayerCount, CombatDamageBySelector)
{
    BoardView view = board();
    view.sourceKey = {123, 1};
    auto history = std::make_shared<TurnHistory>();
    view.turnHistory = history;
    // Estinien: opponents dealt combat damage by him or a Dragon this turn.
    const char *estinien =
        "PlayerCountRegisteredOpponents$HasPropertywasDealtCombatDamageThisTurnBy Card.Self,Dragon GE1";
    TurnAttacker attacker;
    attacker.defenderId = 1;
    attacker.card = {123, 1};
    attacker.facts = creature();
    history->attackers.append(attacker);
    EXPECT_EQ(eval(estinien, view), 0) << "attacking is not dealing damage";
    TurnDamageEvent self;
    self.source = {123, 1};
    self.sourceFacts = creature();
    self.recipientPlayerId = 1;
    self.combat = true;
    self.amount = 2;
    history->damageEvents.append(self);
    TurnDamageEvent dragon = self;
    dragon.source = {456, 1};
    dragon.sourceFacts.types.append(QStringLiteral("Dragon"));
    dragon.recipientPlayerId = 2;
    dragon.combat = false;
    history->damageEvents.append(dragon);
    EXPECT_EQ(eval(estinien, view), 1) << "the Dragon's damage was not combat damage";
    dragon.combat = true;
    history->damageEvents.append(dragon);
    EXPECT_EQ(eval(estinien, view), 2);
    history->damageEvents.append(dragon); // double strike: still one source
    const char *twoSources =
        "PlayerCountRegisteredOpponents$HasPropertywasDealtCombatDamageThisTurnBy Card.Self,Dragon GE2";
    EXPECT_EQ(eval(twoSources, view), 0);
    history->damageTruncated = true;
    EXPECT_EQ(eval(estinien, view), std::nullopt);
}

TEST(T5CountPlayerCount, TriggeredPlayerSets)
{
    BoardView view = board();
    view.triggeredCardOwnerId = 1;
    EXPECT_EQ(eval("PlayerCountDefinedTriggeredCardOwner$LifeTotal/HalfUp", view), 13);
    view.triggeredSourceControllerId = 2;
    EXPECT_EQ(eval("PlayerCountDefinedTriggeredSourceController$LifeTotal/Twice", view), 30);
    view.nonTriggeredTargetIds = QList<int>{0, 2};
    EXPECT_EQ(eval("PlayerCountDefinedNonTriggeredTarget$HighestCardsInHand", view), 7);
    EXPECT_EQ(eval("PlayerCountDefinedNonTriggeredTarget$HighestLifeTotal", view), 15);
}

TEST(T5CountPlayerCount, MonarchTest)
{
    BoardView view = board();
    view.playerStats[1].monarch = true;
    EXPECT_EQ(eval("PlayerCountPlayers$HasPropertyisMonarch", view), 1);
    view.rememberedPlayerIds = QList<int>{1};
    EXPECT_EQ(eval("PlayerCountRememberedPlayer$HasPropertyisMonarch", view), 1);
}

TEST(T5CountPlayerCount, MissingFactsStayManual)
{
    const BoardView empty;
    EXPECT_FALSE(eval("PlayerCountRemembered$LifeTotal", empty).has_value());
    EXPECT_FALSE(eval("PlayerCountHasLost$Amount", empty).has_value());
    EXPECT_FALSE(eval("PlayerCountOther$HighestValid Creature.YouCtrl", empty).has_value());
    EXPECT_FALSE(eval("PlayerCountDefinedTriggeredCardOwner$LifeTotal", empty).has_value());
}

TEST(T5CountPlayerCount, RingTemptedCount)
{
    BoardView view = board();
    view.yourRingLevel = 2;
    EXPECT_EQ(eval("PlayerCountPropertyYou$RingTemptedYou", view), 2); // Frodo
    view.yourRingLevel.reset();
    EXPECT_FALSE(eval("PlayerCountPropertyYou$RingTemptedYou", view).has_value());
}

TEST(T5CountPlayerCount, UnreadPropertiesStayManual)
{
    for (const char *text :
         {"PlayerCountPropertyYou$AttractionsVisitedThisTurn", "PlayerCountPropertyYou$StartingLibrarySize",
          "PlayerCountOpponents$HasPropertyNotedForIntelligence",
          "PlayerCountPlayers$HasPropertyHasCardsInGraveyard_Instant,Sorcery_GE1"}) {
        const CountExpr expr = CountExpr::parseAmount(QString::fromLatin1(text), {});
        EXPECT_FALSE(expr.isSupported()) << text;
    }
}
