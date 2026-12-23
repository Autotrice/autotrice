// t8-486: one record of every damage event this turn, and the counts over it (DamageThisTurn,
// NumDamageThisTurn, NumCombatDamageThisTurn, TotalDamageThisTurn, SingleMaxDamageThisTurn).
// The board is built by hand: no card names are branched on.
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/turn_history.h>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;
using rules::TurnDamageEvent;
using rules::TurnHistory;

namespace
{

CardFacts card(const QString &name, const QStringList &types, int toughness = 0)
{
    CardFacts facts;
    facts.name = name;
    facts.nameKnown = true;
    facts.typesKnown = true;
    facts.types = types;
    if (toughness > 0) {
        facts.powerKnown = true;
        facts.power = 0;
        facts.toughness = toughness;
    }
    return facts;
}

TurnDamageEvent toPlayer(quintptr source,
                         int sourceZoneChanges,
                         int sourceController,
                         CardFacts sourceFacts,
                         int player,
                         int amount,
                         bool combat = false)
{
    TurnDamageEvent entry;
    entry.source = qMakePair(source, sourceZoneChanges);
    entry.sourceControllerId = sourceController;
    entry.sourceFacts = sourceFacts;
    entry.recipientPlayerId = player;
    entry.amount = amount;
    entry.combat = combat;
    return entry;
}

TurnDamageEvent toCard(quintptr source,
                       int sourceController,
                       CardFacts sourceFacts,
                       quintptr recipient,
                       int recipientZoneChanges,
                       int recipientController,
                       CardFacts recipientFacts,
                       int amount,
                       bool combat = false)
{
    TurnDamageEvent entry = toPlayer(source, 1, sourceController, sourceFacts, -1, amount, combat);
    entry.recipient = qMakePair(recipient, recipientZoneChanges);
    entry.recipientControllerId = recipientController;
    entry.recipientFacts = recipientFacts;
    return entry;
}

void useHistory(BoardView &board, const TurnHistory &history)
{
    board.turnHistory = std::make_shared<const TurnHistory>(history);
}

std::optional<int> amount(const QString &text, const QMap<QString, QString> &svars, const BoardView &board)
{
    const CountExpr expr = CountExpr::parseAmount(text, svars);
    EXPECT_TRUE(expr.isSupported()) << text.toStdString() << ": " << expr.unsupported.join(';').toStdString();
    return expr.evaluate(board);
}

const CardFacts kArtifact = card(QStringLiteral("Test Relic"), {QStringLiteral("Artifact")});
const CardFacts kBear = card(QStringLiteral("Test Bear"), {QStringLiteral("Creature")}, 2);

} // namespace

TEST(T8486DamageRecord, DamageThisTurnSumsOneSourceToTheDamagedSide)
{
    TurnHistory history;
    history.damageEvents = {
        toPlayer(100, 1, 0, kArtifact, 0, 2),
        toPlayer(100, 1, 0, kArtifact, 0, 1, true), // combat damage is still damage
        toPlayer(101, 1, 0, kBear, 0, 4),           // another source
        toPlayer(100, 1, 0, kArtifact, 1, 8),       // another damaged player
    };
    BoardView board;
    board.viewerId = 0;
    board.opponentIds = {1};
    useHistory(board, history);
    EXPECT_EQ(amount(QStringLiteral("Count$DamageThisTurn Artifact You/Times.2"), {}, board), 6);
    // The damaged side is matched, not just the source: only damage to you counts.
    EXPECT_EQ(amount(QStringLiteral("Count$DamageThisTurn Artifact Player"), {}, board), 11);
}

TEST(T8486DamageRecord, SourceControllerIsTheOneAtDamageTime)
{
    TurnHistory history;
    history.damageEvents = {
        toPlayer(100, 1, 0, kArtifact, 0, 2), toPlayer(101, 1, 1, kArtifact, 0, 5), // the source changed controller
    };
    BoardView board;
    board.viewerId = 0;
    useHistory(board, history);
    EXPECT_EQ(amount(QStringLiteral("Count$DamageThisTurn Artifact.YouCtrl You"), {}, board), 2);
    EXPECT_EQ(amount(QStringLiteral("Count$DamageThisTurn Artifact You"), {}, board), 7);
}

TEST(T8486DamageRecord, UnknownSourceMakesTheCountUnknownNotZero)
{
    TurnHistory history;
    CardFacts hidden;
    hidden.typesKnown = false; // a face-down source
    history.damageEvents = {toPlayer(100, 1, 0, kArtifact, 0, 2), toPlayer(101, 1, 0, hidden, 0, 3)};
    BoardView board;
    board.viewerId = 0;
    useHistory(board, history);
    EXPECT_EQ(amount(QStringLiteral("Count$DamageThisTurn Artifact You"), {}, board), std::nullopt);
}

TEST(T8486DamageRecord, NumDamageThisTurnCountsDifferentSources)
{
    TurnHistory history;
    history.damageEvents = {
        toCard(100, 0, kBear, 200, 2, 0, kBear, 1),
        toCard(100, 0, kBear, 200, 2, 0, kBear, 1), // the same source twice is one source
        toCard(101, 0, kBear, 200, 2, 0, kBear, 3),
        toPlayer(102, 0, 0, kBear, 0, 4), // a second source, but it hit a player
        toCard(103, 0, kBear, 200, 2, 0, kBear, 5, true),
    };
    BoardView board;
    board.viewerId = 0;
    useHistory(board, history);
    EXPECT_EQ(amount(QStringLiteral("Count$NumDamageThisTurn Card Creature"), {}, board), 3);
    EXPECT_EQ(amount(QStringLiteral("Count$NumDamageThisTurn Card Player"), {}, board), 1);
}

TEST(T8486DamageRecord, NumCombatDamageThisTurnReadsOnlyCombatEntries)
{
    TurnHistory history;
    history.damageEvents = {
        toCard(100, 0, kBear, 200, 2, 0, kBear, 1), toCard(101, 0, kBear, 200, 2, 0, kBear, 3, true),
        toCard(101, 0, kBear, 200, 2, 0, kBear, 2, true), // the same source in combat is still one
    };
    BoardView board;
    board.viewerId = 0;
    useHistory(board, history);
    EXPECT_EQ(amount(QStringLiteral("Count$NumCombatDamageThisTurn Card Creature"), {}, board), 1);
}

TEST(T8486DamageRecord, TotalDamageToThisCardIsReadAfterItDied)
{
    TurnHistory history;
    const CardFacts effigy = card(QStringLiteral("Blazing Effigy"), {QStringLiteral("Creature")}, 3);
    const CardFacts other = card(QStringLiteral("Blazing Effigy"), {QStringLiteral("Creature")}, 3);
    const CardFacts stranger = card(QStringLiteral("Stranger"), {QStringLiteral("Creature")}, 3);
    // The card was damaged while it had zone changes 5; it then died (zone changes 6) before the trigger reads.
    history.damageEvents = {
        toCard(100, 0, effigy, 300, 5, 0, effigy, 2), toCard(101, 0, other, 300, 5, 0, effigy, 3),
        toCard(102, 0, stranger, 300, 5, 0, effigy, 7), // another source name
        toCard(100, 0, effigy, 301, 2, 0, kBear, 11),   // another damaged card
    };
    BoardView board;
    board.viewerId = 0;
    board.sourceIdentity = 300;
    useHistory(board, history);
    EXPECT_EQ(amount(QStringLiteral("Count$TotalDamageThisTurn Card.Other+namedBlazing_Effigy/Plus.3"), {}, board),
              8); // 2 + 3, plus 3
}

TEST(T8486DamageRecord, TotalDamageUnderTriggeredCardUsesTheRememberedPlayer)
{
    TurnHistory history;
    const CardFacts grothama = card(QStringLiteral("Grothama"), {QStringLiteral("Creature")}, 8);
    history.damageEvents = {
        toCard(100, 1, kBear, 300, 4, 0, grothama, 4),
        toCard(101, 0, kBear, 300, 4, 0, grothama, 5),
        toCard(100, 1, kBear, 301, 2, 0, kBear, 9),
    };
    BoardView board;
    board.viewerId = 0;
    board.triggeredCardIdentity = 300;
    board.rememberedPlayerIds = QList<int>{1};
    useHistory(board, history);
    EXPECT_EQ(amount(QStringLiteral("TriggeredCard$TotalDamageThisTurn Card.RememberedPlayerCtrl"), {}, board), 4);
}

TEST(T8486DamageRecord, SingleMaxDamageThisTurnIsTheLargestAmount)
{
    TurnHistory history;
    history.damageEvents = {
        toPlayer(100, 1, 0, kBear, 0, 2),
        toPlayer(101, 1, 0, kBear, 1, 7),
        toPlayer(100, 1, 0, kBear, 1, 3),
    };
    BoardView board;
    board.viewerId = 0;
    useHistory(board, history);
    EXPECT_EQ(amount(QStringLiteral("Count$SingleMaxDamageThisTurn"), {}, board), 7);
    TurnHistory empty;
    useHistory(board, empty);
    EXPECT_EQ(amount(QStringLiteral("Count$SingleMaxDamageThisTurn"), {}, board), 0);
}

TEST(T8486DamageRecord, ExcessIsReadWhenKnownAndUnknownOtherwise)
{
    TurnHistory history;
    TurnDamageEvent entry = toCard(100, 0, kBear, 200, 2, 1, kBear, 3); // the damaged creature is an opponent's
    entry.excess = 1;
    entry.excessKnown = true;
    history.damageEvents = {entry};
    BoardView board;
    board.viewerId = 0;
    useHistory(board, history);
    EXPECT_EQ(
        amount(QStringLiteral("Count$NumDamageThisTurn Card Creature.OppCtrl+wasDealtExcessDamageThisTurn"), {}, board),
        1);
    history.damageEvents[0].excess = 0;
    useHistory(board, history);
    EXPECT_EQ(
        amount(QStringLiteral("Count$NumDamageThisTurn Card Creature.OppCtrl+wasDealtExcessDamageThisTurn"), {}, board),
        0);
    history.damageEvents[0].excessKnown = false;
    useHistory(board, history);
    EXPECT_EQ(
        amount(QStringLiteral("Count$NumDamageThisTurn Card Creature.OppCtrl+wasDealtExcessDamageThisTurn"), {}, board),
        std::nullopt);
}

TEST(T8486DamageRecord, TruncatedRecordAnswersNothing)
{
    TurnHistory history;
    history.damageEvents = {toPlayer(100, 1, 0, kArtifact, 0, 2)};
    history.damageTruncated = true;
    BoardView board;
    board.viewerId = 0;
    useHistory(board, history);
    EXPECT_EQ(amount(QStringLiteral("Count$DamageThisTurn Artifact You"), {}, board), std::nullopt);
    EXPECT_EQ(amount(QStringLiteral("Count$SingleMaxDamageThisTurn"), {}, board), std::nullopt);
}

TEST(T8486DamageRecord, TheRecordIsPlainDataSoACopyIsTheUndoSnapshot)
{
    TurnHistory history;
    history.damageEvents = {toPlayer(100, 1, 0, kArtifact, 0, 2)};
    const TurnHistory snapshot = history;
    history.addDamageEvent(toPlayer(101, 1, 0, kArtifact, 0, 5));
    EXPECT_EQ(snapshot.damageEvents.size(), 1);
    EXPECT_EQ(history.damageEvents.size(), 2);
    BoardView board;
    board.viewerId = 0;
    useHistory(board, snapshot);
    EXPECT_EQ(amount(QStringLiteral("Count$DamageThisTurn Artifact You"), {}, board), 2);
}
