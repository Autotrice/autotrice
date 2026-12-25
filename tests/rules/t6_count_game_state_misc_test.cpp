// T6 second pass over the game-state Count$ operands: the shapes the first pass left manual. Facts are made up; no
// card names from any set are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <memory>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;
using rules::Match;
using rules::SpellFacts;
using rules::TurnCast;
using rules::TurnHistory;
using rules::TurnMove;

namespace
{

CardFacts card(const char *name, QStringList types = {QStringLiteral("Creature")}, bool youControl = true)
{
    CardFacts facts;
    facts.nameKnown = true;
    facts.name = QString::fromLatin1(name);
    facts.typesKnown = true;
    facts.types = types;
    facts.youControl = youControl;
    facts.ownerKnown = true;
    facts.youOwn = youControl;
    return facts;
}

std::optional<int> eval(const char *text, const BoardView &board, const QMap<QString, QString> &svars = {})
{
    const CountExpr expr = CountExpr::parseAmount(QString::fromLatin1(text), svars);
    EXPECT_TRUE(expr.isSupported()) << text << ' ' << expr.unsupported.join(',').toStdString();
    return expr.evaluate(board);
}

QStringList reasons(const char *text)
{
    return CountExpr::parseAmount(QString::fromLatin1(text), {}).unsupported;
}

} // namespace

TEST(T6CountGameStateMisc, LastStateGraveyardWithFallbackCountsTheGraveyard)
{
    BoardView board;
    board.yourGraveyard = {card("Aether Burst"), card("Bear"), card("Aether Burst")};
    // The graveyard as it was, with the current count as the fallback; the named filter is read like any graveyard
    // count.
    EXPECT_EQ(eval("Count$LastStateGraveyardWithFallback Card.namedAether_Burst/Plus.1", board), 3);
    EXPECT_EQ(eval("Count$LastStateGraveyardWithFallback Card", board), 3);
}

TEST(T6CountGameStateMisc, LeftBattlefieldThisTurnCountsEveryDestination)
{
    BoardView board;
    board.viewerId = 0;
    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    TurnMove died;
    died.from = QStringLiteral("table");
    died.to = QStringLiteral("grave");
    died.controllerId = 0;
    died.facts = card("Bear");
    history->moves.append(died);
    EXPECT_EQ(eval("Count$LeftBattlefieldThisTurn Creature.YouCtrl", board), 1);
    // A bounce counts too: "left the battlefield" is any destination.
    TurnMove bounced = died;
    bounced.to = QStringLiteral("hand");
    history->moves.append(bounced);
    EXPECT_EQ(eval("Count$LeftBattlefieldThisTurn Creature.YouCtrl", board), 2);
    // Another player's permanent does not.
    TurnMove theirs = died;
    theirs.controllerId = 1;
    history->moves.append(theirs);
    EXPECT_EQ(eval("Count$LeftBattlefieldThisTurn Creature.YouCtrl", board), 2);
    // A dropped move makes the count unknown.
    history->movesTruncated = true;
    EXPECT_EQ(eval("Count$LeftBattlefieldThisTurn Creature.YouCtrl", board), std::nullopt);
}

TEST(T6CountGameStateMisc, ChromaInGraveSumsYourGraveyardsSymbols)
{
    BoardView board;
    CardFacts spell = card("Spell", {QStringLiteral("Instant")});
    spell.manaCostKnown = true;
    spell.manaCost = QStringLiteral("B B G");
    board.yourGraveyard = {spell};
    EXPECT_EQ(eval("Count$ChromaInGrave.Black", board), 2);
    EXPECT_EQ(eval("Count$ChromaInGrave.Green", board), 1);
    board.yourGraveyard[0].manaCostKnown = false;
    EXPECT_EQ(eval("Count$ChromaInGrave.Black", board), std::nullopt);
    EXPECT_FALSE(CountExpr::parseAmount(QStringLiteral("Count$ChromaInGrave.Bogus"), {}).isSupported());
}

TEST(T6CountGameStateMisc, MostCardNameCountsTheLargestGroup)
{
    BoardView board;
    board.battlefield = {card("Island", {QStringLiteral("Land")}), card("Island", {QStringLiteral("Land")}),
                         card("Mountain", {QStringLiteral("Land")})};
    EXPECT_EQ(eval("Count$MostCardName Land.YouCtrl", board), 2);
    board.battlefield[2].nameKnown = false;
    EXPECT_EQ(eval("Count$MostCardName Land.YouCtrl", board), std::nullopt);
    board.battlefield[2].nameKnown = true;
    board.battlefield[2].name = QStringLiteral("Island");
    EXPECT_EQ(eval("Count$MostCardName Land.YouCtrl", board), 3);
}

TEST(T6CountGameStateMisc, MostProminentCreatureTypeCountsTheLargestTribe)
{
    BoardView board;
    board.battlefield = {card("A", {QStringLiteral("Creature"), QStringLiteral("Elf")}),
                         card("B", {QStringLiteral("Creature"), QStringLiteral("Elf")}),
                         card("C", {QStringLiteral("Creature"), QStringLiteral("Goblin")}),
                         card("D", {QStringLiteral("Artifact"), QStringLiteral("Elf")})};
    EXPECT_EQ(eval("Count$MostProminentCreatureType Creature.YouCtrl", board), 2);
    // A non-creature permanent's subtypes do not count.
    board.battlefield.removeLast();
    EXPECT_EQ(eval("Count$MostProminentCreatureType Creature.YouCtrl", board), 2);
    // A changeling has every type, and a mutable type line cannot be trusted: both stay manual.
    board.battlefield[0].changeling = true;
    EXPECT_EQ(eval("Count$MostProminentCreatureType Creature.YouCtrl", board), std::nullopt);
    board.battlefield[0].changeling = false;
    board.battlefield[0].typesMutable = true;
    EXPECT_EQ(eval("Count$MostProminentCreatureType Creature.YouCtrl", board), std::nullopt);
}

TEST(T6CountGameStateMisc, CastSaCountsReadTheCastSpell)
{
    BoardView board;
    // #2307: no board fills the cast spell's X for a trigger gate, so the CastSA form is refused.
    EXPECT_TRUE(reasons("CastSA>Count$xPaid").contains(QStringLiteral("count:CastSA>xPaid")));
    EXPECT_EQ(eval("CastSA>Count$OptionalGenericCostPaid.0.1", board), std::nullopt);
    board.optionalCostPaid = true;
    EXPECT_EQ(eval("CastSA>Count$OptionalGenericCostPaid.0.1", board), 0);
    board.optionalCostPaid = false;
    EXPECT_EQ(eval("CastSA>Count$OptionalGenericCostPaid.0.1", board), 1);
    // The Adamant count keeps reading the mana spent on the cast spell.
    board.manaSpent = QList<int>{1, 0, 0, 0, 0, 0};
    EXPECT_EQ(eval("CastSA>Count$Adamant_1.White.2.0", board), 2);
}

TEST(T6CountGameStateMisc, DeepSvarChainsResolve)
{
    const QMap<QString, QString> svars = {{"A", "SVar$B/Plus.1"}, {"B", "SVar$C/Plus.1"},
                                          {"C", "SVar$D/Plus.1"}, {"D", "SVar$E/Plus.1"},
                                          {"E", "SVar$F/Plus.1"}, {"F", "Count$Valid Creature"}};
    BoardView board;
    board.battlefield = {card("Bear")};
    EXPECT_EQ(eval("SVar$A", board, svars), 6);
    // A cycle still stops at the depth limit instead of recursing forever.
    EXPECT_TRUE(CountExpr::parseAmount(QStringLiteral("SVar$A"), {{"A", "SVar$B"}, {"B", "SVar$A"}})
                    .unsupported.contains(QStringLiteral("count:svar-depth")));
}

TEST(T6CountGameStateMisc, ThisTurnCastKeepsSpacesInCardNames)
{
    BoardView board;
    board.viewerId = 0;
    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    TurnCast cast;
    cast.casterId = 0;
    SpellFacts spell;
    spell.card = card("Peer Through Depths", {QStringLiteral("Instant")});
    cast.spell = spell;
    history->casts.append(cast);
    EXPECT_EQ(eval("Count$ThisTurnCast_Card.YouCtrl+namedPeer Through Depths/LimitMax.1", board), 1);
    EXPECT_EQ(eval("Count$ThisTurnCast_Card.YouCtrl+namedReach Through Mists/LimitMax.1", board), 0);
}

TEST(T6CountGameStateMisc, ThisTurnCastOfTheTriggeredActivator)
{
    BoardView board;
    board.viewerId = 0;
    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    TurnCast mine;
    mine.casterId = 0;
    mine.spell.card = card("Rock", {QStringLiteral("Artifact")});
    TurnCast theirs;
    theirs.casterId = 2;
    theirs.spell.card = card("Bauble", {QStringLiteral("Artifact")});
    history->casts = {mine, theirs};
    board.triggeredActivator = rules::BoardView::TriggeredPlayerView{};
    board.triggeredActivator->id = 2;
    EXPECT_EQ(eval("Count$ThisTurnCast_Card.nonCreature+ControlledBy TriggeredActivator", board), 1);
    board.triggeredActivator.reset();
    EXPECT_EQ(eval("Count$ThisTurnCast_Card.nonCreature+ControlledBy TriggeredActivator", board), std::nullopt);
}

TEST(T6CountGameStateMisc, ThisTurnEnteredKeepsTheRestOfTheValidText)
{
    BoardView board;
    board.viewerId = 0;
    board.targetPlayerId = 1;
    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    TurnMove milled;
    milled.from = QStringLiteral("deck");
    milled.to = QStringLiteral("grave");
    milled.controllerId = 1;
    milled.ownerId = 1;
    milled.facts = card("Milled", {QStringLiteral("Creature")}, false);
    milled.facts.ownerId = 1;
    history->moves.append(milled);
    EXPECT_EQ(eval("Count$ThisTurnEntered_Graveyard_from_Library_Card.OwnedBy Targeted", board), 1);
    board.targetPlayerId = 0;
    EXPECT_EQ(eval("Count$ThisTurnEntered_Graveyard_from_Library_Card.OwnedBy Targeted", board), 0);
}

TEST(T6CountGameStateMisc, PresenceDragonReadsDragonsAndTheReveal)
{
    BoardView board;
    EXPECT_EQ(eval("Count$Presence_Dragon.1.0", board), std::nullopt); // neither fact known
    board.optionalCostPaid = false;
    EXPECT_EQ(eval("Count$Presence_Dragon.1.0", board), 0);
    board.optionalCostPaid = true;
    EXPECT_EQ(eval("Count$Presence_Dragon.1.0", board), 1);
    board.optionalCostPaid.reset();
    CardFacts dragon = card("Dragon", {QStringLiteral("Creature"), QStringLiteral("Dragon")});
    board.battlefield = {dragon};
    EXPECT_EQ(eval("Count$Presence_Dragon.1.0", board), 1);
    board.battlefield[0].youControl = false;
    EXPECT_EQ(eval("Count$Presence_Dragon.1.0", board), std::nullopt);
}

TEST(T6CountGameStateMisc, ReasonsThatNeedAnotherSeamStayManual)
{
    // Each of these needs a record the count context does not carry yet: the stack's peak over the turn and a roll
    // tally. The colours X was paid with are read since #3561, but only for a named colour.
    EXPECT_TRUE(CountExpr::parseAmount(QStringLiteral("Count$xColorPaid B"), {}).isSupported());
    for (const char *text : {"Count$MaxDistinctOnStack", "Count$YouRollThisTurn", "Count$FinishedEndOfTurnsThisTurn",
                             "Count$xColorPaid"}) {
        EXPECT_FALSE(CountExpr::parseAmount(QString::fromLatin1(text), {}).isSupported()) << text;
    }
    // The activation history and the casts since your last turn are read since #2830. An unknown lowercase
    // filter stays manual (a capitalised word is read as a card type, see valid_selector.cpp).
    for (const char *text : {"Count$CastSinceBeginningOfYourLastTurn_Card.nonCreature+YouCtrl",
                             "Count$ThisTurnActivated_Activated.Cycling+YouCtrl"}) {
        EXPECT_TRUE(CountExpr::parseAmount(QString::fromLatin1(text), {}).isSupported()) << text;
    }
    for (const char *text : {"Count$CastSinceBeginningOfYourLastTurn_Card.noSuchFilter",
                             "Count$ThisTurnActivated_Activated.noSuchFilter"}) {
        EXPECT_FALSE(CountExpr::parseAmount(QString::fromLatin1(text), {}).isSupported()) << text;
    }
    // Issue #2960: Equip, Exhaust, PowerUp and Unearth are activation kinds, not card types. Refuse them so they
    // stay manual instead of being silently misread.
    for (const char *text : {"Count$ThisTurnActivated_Activated.Equip", "Count$ThisTurnActivated_Activated.Exhaust",
                             "Count$ThisTurnActivated_Activated.PowerUp", "Count$ThisTurnActivated_Activated.Unearth"}) {
        EXPECT_FALSE(CountExpr::parseAmount(QString::fromLatin1(text), {}).isSupported()) << text;
    }
    // The scry tally now comes from the turn history.
    EXPECT_TRUE(CountExpr::parseAmount(QStringLiteral("Count$YouScryThisTurn"), {}).isSupported());
    // So do the damage counts since #2799 (Impact Resonance, Reverse Polarity), but not with no damaged side.
    EXPECT_TRUE(CountExpr::parseAmount(QStringLiteral("Count$SingleMaxDamageThisTurn"), {}).isSupported());
    EXPECT_TRUE(CountExpr::parseAmount(QStringLiteral("Count$DamageThisTurn Artifact You"), {}).isSupported());
    EXPECT_FALSE(CountExpr::parseAmount(QStringLiteral("Count$DamageThisTurn Artifact"), {}).isSupported());
}
