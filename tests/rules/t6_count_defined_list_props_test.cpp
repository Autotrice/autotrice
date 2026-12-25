// T6-COUNT-DEFINED-LIST-PROPS: the second pass over the Defined-style list heads and Valid<Zone>
// counts. The list properties share one reader (T5A); this pass adds the type-sharing sum and a
// library count for a named player, and pins the forms that still need records the count context
// does not carry. Facts are made up; no card names from any set.

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;

namespace
{

CardFacts card(const char *name, int power, int cmc, QStringList types = {QStringLiteral("Creature")})
{
    CardFacts c;
    c.nameKnown = true;
    c.name = QString::fromLatin1(name);
    c.typesKnown = true;
    c.types = types;
    c.powerKnown = true;
    c.power = power;
    c.toughness = power;
    c.cmcKnown = true;
    c.cmc = cmc;
    return c;
}

std::optional<int> eval(const char *text, const BoardView &board)
{
    return CountExpr::parseAmount(QString::fromLatin1(text), {}).evaluate(board);
}

} // namespace

TEST(T6CountDefinedListProps, SharesCardTypesCountsTheLargestTypeGroup)
{
    BoardView board;
    board.remembered = QList<CardFacts>{card("A", 1, 1, {QStringLiteral("Creature"), QStringLiteral("Elf")}),
                                        card("B", 2, 2, {QStringLiteral("Creature"), QStringLiteral("Goblin")})};
    // Two cards sharing one card type: the number Rowdy Crew compares EQ2.
    EXPECT_EQ(eval("Remembered$SharesCardTypes", board), 2);
    board.remembered = QList<CardFacts>{card("Solo", 1, 1, {QStringLiteral("Artifact")})};
    EXPECT_EQ(eval("Remembered$SharesCardTypes", board), 1);
    // A chain of pairwise shares is not one shared type: A Creature, B Creature Artifact, C Artifact
    // leaves the largest group at two, so All Good Things' `SharesCardTypes EQ Amount` is false.
    board.remembered = QList<CardFacts>{card("A", 1, 1, {QStringLiteral("Creature")}),
                                        card("B", 2, 2, {QStringLiteral("Creature"), QStringLiteral("Artifact")}),
                                        card("C", 3, 3, {QStringLiteral("Artifact")})};
    EXPECT_EQ(eval("Remembered$SharesCardTypes", board), 2);
    // Every card sharing one type gives the whole list.
    board.remembered = QList<CardFacts>{card("A", 1, 1, {QStringLiteral("Creature")}),
                                        card("B", 2, 2, {QStringLiteral("Creature"), QStringLiteral("Elf")}),
                                        card("C", 3, 3, {QStringLiteral("Creature")})};
    EXPECT_EQ(eval("Remembered$SharesCardTypes", board), 3);
    // Only CR 205.2a card types count: a shared supertype (Legendary) or subtype (Elf) is not a shared
    // card type, so these pairs stay at one card each.
    board.remembered =
        QList<CardFacts>{card("Commander", 2, 3, {QStringLiteral("Legendary"), QStringLiteral("Creature")}),
                         card("Land", 0, 0, {QStringLiteral("Legendary"), QStringLiteral("Land")})};
    EXPECT_EQ(eval("Remembered$SharesCardTypes", board), 1);
    board.remembered = QList<CardFacts>{card("Elf1", 1, 1, {QStringLiteral("Creature"), QStringLiteral("Elf")}),
                                        card("Elf2", 2, 2, {QStringLiteral("Artifact"), QStringLiteral("Elf")})};
    EXPECT_EQ(eval("Remembered$SharesCardTypes", board), 1);
    // A real card type in common still groups them.
    board.remembered = QList<CardFacts>{card("Arti1", 1, 1, {QStringLiteral("Artifact"), QStringLiteral("Creature")}),
                                        card("Arti2", 2, 2, {QStringLiteral("Artifact")})};
    EXPECT_EQ(eval("Remembered$SharesCardTypes", board), 2);
    // A type line that can't be read makes the grouping a guess.
    board.remembered->last().typesKnown = false;
    EXPECT_EQ(eval("Remembered$SharesCardTypes", board), std::nullopt);
}

TEST(T6CountDefinedListProps, RememberedSizeCountsTheRememberedPlayersToo)
{
    BoardView board;
    board.remembered = QList<CardFacts>{card("A", 1, 1), card("B", 2, 2)};
    board.rememberedPlayerCount = 1; // a RepeatEach pass player is in Forge's remembered set
    EXPECT_EQ(eval("Count$RememberedSize", board), 3);
    EXPECT_EQ(eval("Count$RememberedSize/Minus.1", board), 2);
    // Remembered$Amount is cards-only (Dark Deal's script notes it does not consider the player), and so is a
    // property of the cards.
    EXPECT_EQ(eval("Remembered$Amount", board), 2);
    EXPECT_EQ(eval("Remembered$DifferentCardNames", board), 2);
    // Without a produced list the count stays unknown, never zero.
    board.remembered.reset();
    board.rememberedPlayerCount.reset();
    EXPECT_EQ(eval("Count$RememberedSize", board), std::nullopt);
}

TEST(T6CountDefinedListProps, ValidLibraryCountsTheTargetedPlayersLibrary)
{
    BoardView board;
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("Count$ValidLibrary Card.TargetedPlayerOwn"), {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_TRUE(expr.usesTarget());
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // the server did not read that player's library
    board.targetPlayerLibrary = 7;
    EXPECT_EQ(expr.evaluate(board), 7);
}

TEST(T6CountDefinedListProps, CasterLibrarySelectorsParse)
{
    // Avoided Stairwurm's `SVar:X:Count$ValidLibrary Creature.YouOwn`: only the caster's own cards.
    EXPECT_TRUE(CountExpr::parseAmount(QStringLiteral("Count$ValidLibrary Creature.YouOwn"), {}).isSupported());
    EXPECT_TRUE(CountExpr::parseAmount(QStringLiteral("Count$ValidLibrary Card.YouOwn"), {}).isSupported());
}

// The greatest mana value among the commanders you own on the battlefield or in the command zone.
TEST(T6CountDefinedListProps, CommandersAreCountedInTheCommandZoneToo)
{
    const char *text = "Count$ValidBattlefield,Command Card.IsCommander+YouOwn$GreatestCardManaCost";
    const auto commander = [](const char *name, int cmc, bool mine) {
        CardFacts c = card(name, 1, cmc);
        c.commanderKnown = true;
        c.isCommander = true;
        c.ownerKnown = true;
        c.youOwn = mine;
        return c;
    };
    BoardView board;
    board.battlefield = {commander("Fielded", 3, true)};
    board.commandZone = {commander("Waiting", 5, true), commander("Theirs", 8, false)};
    EXPECT_EQ(eval(text, board), std::nullopt) << "the command zones were not listed";
    board.commandKnown = true;
    EXPECT_EQ(eval(text, board), 5);
    // An Effect is kept as a stored entry, not as a card there: counting them would always give 0 (#2720).
    for (const char *effects : {"Count$ValidCommand Effect.YouCtrl", "Count$ValidCommand Card.YouOwn,Effect.YouCtrl",
                                "Count$ValidBattlefield,Command Effect.YouCtrl+namedTest"}) {
        EXPECT_FALSE(CountExpr::parseAmount(QString::fromLatin1(effects), {}).isSupported()) << effects;
    }
}

// VALID-ALL: ValidAll names every zone of the game, so the greatest mana value among your commanders reads the
// battlefield, the command zone (both partners), your hand and your library.
TEST(T6CountDefinedListProps, ValidAllGreatestReadsEveryZone)
{
    const char *text = "Count$ValidAll Card.IsCommander+YouOwn$GreatestCardManaCost";
    const auto commander = [](const char *name, int cmc, bool mine) {
        CardFacts c = card(name, 1, cmc);
        c.commanderKnown = true;
        c.isCommander = true;
        c.ownerKnown = true;
        c.youOwn = mine;
        return c;
    };
    BoardView board;
    board.battlefield = {commander("Fielded", 3, true)};
    board.commandZone = {commander("Waiting", 5, true), commander("Partner", 7, true), commander("Theirs", 8, false)};
    board.commandKnown = true;
    board.exileKnown = true;
    board.yourHand = QList<CardFacts>{commander("Held", 2, true)};
    // Your library is not listed: the count is unknown, never a low count of the other zones.
    EXPECT_EQ(eval(text, board), std::nullopt);
    board.yourLibrary = QList<CardFacts>{commander("Shelved", 6, true)};
    EXPECT_EQ(eval(text, board), 7);
    // A selector that could match another player's cards in a hand or library keeps the value manual.
    EXPECT_FALSE(CountExpr::parseAmount(QStringLiteral("Count$ValidAll Card.IsCommander$GreatestCardManaCost"), {})
                     .isSupported());
}

// The creatures a tapXType cost tapped are read from the board; without a record the amount stays unknown (#3274).
TEST(T6CountDefinedListProps, TappedCardPowerReadsTheTappedCreatures)
{
    const CountExpr expr =
        CountExpr::parseAmount(QStringLiteral("X"), {{QStringLiteral("X"), QStringLiteral("Tapped$CardPower")}});
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(QLatin1Char(',')).toStdString();
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.paidTapped = QList<CardFacts>{card("A", 2, 1), card("B", 3, 2)};
    EXPECT_EQ(expr.evaluate(board), 5);
}

TEST(T6CountDefinedListProps, FormsNeedingRecordsTheCountContextLacksStayManual)
{
    // The reason names the form. Bare list heads reach the parser as SVar values, the way Forge
    // scripts write them (`SVar:X:Collected$Amount`).
    const QList<QPair<QString, QString>> forms = {
        {QStringLiteral("Collected$Amount"), QStringLiteral("count:Collected")},
        {QStringLiteral("TargetedObjects$Amount"), QStringLiteral("count:TargetedObjects")},
        {QStringLiteral("TargetedByTarget$Valid Card.IsCommander+YouCtrl+inZoneBattlefield"),
         QStringLiteral("count:TargetedByTarget")},
        {QStringLiteral("Count$ValidLibrary Card.nonCreature+IsRemembered"), QStringLiteral("count:ValidLibrary")},
    };
    for (const auto &[text, reason] : forms) {
        const bool headIsCount = text.startsWith(QLatin1String("Count$"));
        const CountExpr expr = headIsCount ? CountExpr::parseAmount(text, {})
                                           : CountExpr::parseAmount(QStringLiteral("X"), {{QStringLiteral("X"), text}});
        EXPECT_FALSE(expr.isSupported()) << text.toStdString();
        EXPECT_TRUE(expr.unsupported.contains(reason))
            << text.toStdString() << " -> " << expr.unsupported.join(QLatin1Char(',')).toStdString();
    }
}
