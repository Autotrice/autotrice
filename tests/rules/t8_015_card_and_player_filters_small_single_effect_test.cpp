// t8-015: card and player filter pieces read at the rules level. Facts are made up; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <memory>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;
using rules::SpellFacts;
using rules::TurnCast;
using rules::TurnHistory;

namespace
{

CardFacts card(const char *name, QStringList types, bool typesKnown = true)
{
    CardFacts facts;
    facts.nameKnown = true;
    facts.name = QString::fromLatin1(name);
    facts.typesKnown = typesKnown;
    facts.types = types;
    facts.youControl = true;
    facts.ownerKnown = true;
    facts.youOwn = true;
    return facts;
}

std::optional<int> eval(const char *text, const BoardView &board)
{
    const CountExpr expr = CountExpr::parseAmount(QString::fromLatin1(text), {});
    EXPECT_TRUE(expr.isSupported()) << text << ' ' << expr.unsupported.join(',').toStdString();
    return expr.evaluate(board);
}

TurnCast cast(QStringList types, int casterId = 0, bool typesKnown = true)
{
    TurnCast entry;
    entry.casterId = casterId;
    entry.spell.card = card("Test Spell", std::move(types), typesKnown);
    return entry;
}

BoardView boardWith(const QList<TurnCast> &casts)
{
    BoardView board;
    board.viewerId = 0;
    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    history->casts = casts;
    return board;
}

} // namespace

TEST(T8CardAndPlayerFilters, ThisTurnCastCardTypesCountsDistinctTypes)
{
    // April O'Neil, Hacktivist: "a card for each card type among spells you've cast this turn".
    const BoardView board = boardWith({cast({QStringLiteral("Instant")}), cast({QStringLiteral("Sorcery")}),
                                       cast({QStringLiteral("Creature")}), cast({QStringLiteral("Creature")}, 0),
                                       cast({QStringLiteral("Artifact")}, 1)});
    // The plain cast count stays as it was (you cast four spells).
    EXPECT_EQ(eval("Count$ThisTurnCast_Card.YouCtrl", board), 4);
    // Distinct types among your casts: Instant, Sorcery, Creature.
    EXPECT_EQ(eval("Count$ThisTurnCast_Card.YouCtrl$CardTypes", board), 3);
    // Every player's casts: Instant, Sorcery, Creature, Artifact.
    EXPECT_EQ(eval("Count$ThisTurnCast_Card$CardTypes", board), 4);
}

TEST(T8CardAndPlayerFilters, ThisTurnCastCardTypesReadsTheTriggeredCaster)
{
    BoardView board = boardWith({cast({QStringLiteral("Creature")}, 0), cast({QStringLiteral("Instant")}, 2),
                                 cast({QStringLiteral("Sorcery")}, 2)});
    board.triggeredPlayerId = 2;
    EXPECT_EQ(eval("Count$ThisTurnCast_Card.ControlledBy TriggeredPlayer$CardTypes", board), 2);
    board.triggeredPlayerId = 1; // cast nothing: no distinct types
    EXPECT_EQ(eval("Count$ThisTurnCast_Card.ControlledBy TriggeredPlayer$CardTypes", board), 0);
}

TEST(T8CardAndPlayerFilters, ThisTurnCastCardTypesStaysUnknownWhenATypeLineIsHidden)
{
    const BoardView board = boardWith({cast({QStringLiteral("Creature")}),
                                       cast({QStringLiteral("Instant")}, 0, /*typesKnown=*/false)});
    EXPECT_EQ(eval("Count$ThisTurnCast_Card.YouCtrl$CardTypes", board), std::nullopt);
}

TEST(T8CardAndPlayerFilters, ThisTurnCastCardTypesIsRefusedForABadFilter)
{
    // A selector the card filter cannot read stays manual instead of being counted as zero.
    EXPECT_FALSE(CountExpr::parseAmount(QStringLiteral("Count$ThisTurnCast_Card.NotAProperty$CardTypes"), {})
                     .isSupported());
}
