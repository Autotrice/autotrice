// T5A-COUNT-DEFINED-LIST-PROPS: the card lists a Defined-style word names (Remembered, Targeted, Sacrificed,
// Discarded, Revealed, ChosenCard, ...) resolve through DefinedSpec and share one card-property reader; the
// Valid<Zone> heads count the zone lists the board carries. Facts are made up; no card names from any set.

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;

namespace
{

CardFacts
card(const char *name, int power, int cmc, QStringList types = {QStringLiteral("Creature")}, QStringList colors = {})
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
    c.colorsKnown = true;
    c.colors = colors;
    return c;
}

std::optional<int> eval(const char *text, const BoardView &board)
{
    return CountExpr::parseAmount(QString::fromLatin1(text), {}).evaluate(board);
}

} // namespace

TEST(T5CountDefinedListProps, EveryDefinedListHeadSharesThePropertyReader)
{
    for (const char *form :
         {"Remembered$CardPower", "Targeted$CardManaCost", "Sacrificed$CardToughness", "Discarded$CardManaCost",
          "ChosenCard$CardPower", "Revealed$CardPower", "RevealedCards$CardPower", "Imprinted$CardManaCost",
          "ExiledWith$CardManaCost", "ParentTargeted$CardPower", "Remembered$Valid Card.nonLand"}) {
        EXPECT_TRUE(CountExpr::parseAmount(QString::fromLatin1(form), {}).isSupported()) << form;
    }
}

TEST(T5CountDefinedListProps, DefinedFiltersKeepOnlyMatchingCards)
{
    BoardView board;
    board.remembered = QList<CardFacts>{card("Bear", 2, 2), card("Rock", 0, 3, {QStringLiteral("Artifact")})};
    EXPECT_EQ(eval("Remembered$Amount", board), 2);
    EXPECT_EQ(eval("Remembered.Creature$Amount", board), 1);
    EXPECT_EQ(eval("Remembered.Creature$CardPower", board), 2);
    // A filter the selector can't read (X without a caller that binds it) keeps the whole form manual.
    const CountExpr bogus = CountExpr::parseAmount(QStringLiteral("Remembered.Card.cmcEQX$Amount"), {});
    EXPECT_FALSE(bogus.isSupported());
}

TEST(T5CountDefinedListProps, ChosenCardReadsTheChosenCards)
{
    BoardView board;
    EXPECT_EQ(eval("ChosenCard$Amount", board), std::nullopt); // nothing said what was chosen
    board.chosenCards = QList<CardFacts>{card("A", 3, 2), card("B", 4, 5)};
    EXPECT_EQ(eval("ChosenCard$Amount", board), 2);
    EXPECT_EQ(eval("ChosenCard$CardPower", board), 7);
    EXPECT_EQ(eval("ChosenCard$GreatestCardPower", board), 4);
    EXPECT_EQ(eval("ChosenCard$LeastCardPower", board), 3);
}

TEST(T5CountDefinedListProps, RevealedReadsTheRevealedCards)
{
    BoardView board;
    EXPECT_EQ(eval("Revealed$CardManaCost", board), std::nullopt);
    EXPECT_EQ(eval("RevealedCards$CardPower", board), std::nullopt);
    board.revealedCards = QList<CardFacts>{card("A", 3, 2), card("B", 4, 5)};
    EXPECT_EQ(eval("Revealed$CardManaCost", board), 7);
    EXPECT_EQ(eval("RevealedCards$CardPower", board), 7);
}

TEST(T5CountDefinedListProps, OriginalHostReadsTheGrantor)
{
    // R6a: the card a granted ability was printed on; unset when the ability was printed itself.
    EXPECT_EQ(eval("OriginalHost$CardPower", BoardView()), std::nullopt);
    BoardView board;
    CardFacts aura = card("Aura", 0, 2, {QStringLiteral("Enchantment")});
    aura.countersKnown = true;
    aura.counters = {{QStringLiteral("TRAINING"), 2}};
    board.originalHostCard = aura;
    EXPECT_EQ(eval("OriginalHost$CardCounters.ALL", board), 2);
    EXPECT_EQ(eval("OriginalHost$CardCounters.TRAINING", board), 2);
    board.originalHostCard->countersKnown = false;
    EXPECT_EQ(eval("OriginalHost$CardCounters.ALL", board), std::nullopt);
}

TEST(T5CountDefinedListProps, DistinctPropertiesCountOncePerValue)
{
    BoardView board;
    board.remembered = QList<CardFacts>{card("A", 1, 1), card("B", 2, 2), card("A", 1, 2)};
    EXPECT_EQ(eval("Remembered$DifferentCardNames", board), 2);
    EXPECT_EQ(eval("Remembered$DifferentCardManaCost", board), 2);
    // A card whose name can't be read makes the distinct count a guess.
    board.remembered->last().nameKnown = false;
    EXPECT_EQ(eval("Remembered$DifferentCardNames", board), std::nullopt);
    EXPECT_EQ(eval("Remembered$DifferentCardManaCost", board), 2);
}

TEST(T5CountDefinedListProps, ChromaSourceSumsTheAskedColoursSymbols)
{
    BoardView board;
    CardFacts spell = card("Spell", 0, 2);
    spell.manaCostKnown = true;
    spell.manaCost = QStringLiteral("R R G");
    board.paidSacrificed = QList<CardFacts>{spell};
    EXPECT_EQ(eval("Sacrificed$ChromaSource.Red", board), 2);
    EXPECT_EQ(eval("Sacrificed$ChromaSource", board), 3); // no colour named: every colour counts
    board.paidSacrificed->first().manaCostKnown = false;
    EXPECT_EQ(eval("Sacrificed$ChromaSource.Red", board), std::nullopt);
}

TEST(T5CountDefinedListProps, CardMulticolorChoosesTheBranchForEachCard)
{
    BoardView board;
    board.paidDiscarded = QList<CardFacts>{card("Gold", 1, 2, {}, {QStringLiteral("Red"), QStringLiteral("Green")})};
    EXPECT_EQ(eval("Discarded$CardMulticolor.4.2", board), 4);
    board.paidDiscarded = QList<CardFacts>{card("Mono", 1, 2, {}, {QStringLiteral("Red")})};
    EXPECT_EQ(eval("Discarded$CardMulticolor.4.2", board), 2);
    EXPECT_EQ(eval("Discarded$CardMulticolor", board), 0);
    board.paidDiscarded->first().colorsKnown = false;
    EXPECT_EQ(eval("Discarded$CardMulticolor.4.2", board), std::nullopt);
}

TEST(T5CountDefinedListProps, AllTypesCountsEveryTypeWord)
{
    BoardView board;
    board.targetedCard =
        card("Bear", 2, 2, {QStringLiteral("Legendary"), QStringLiteral("Creature"), QStringLiteral("Bear")});
    EXPECT_EQ(eval("Targeted$AllTypes", board), 3);
    // A static may change the type line, so the count would be a guess.
    board.targetedCard->typesMutable = true;
    EXPECT_EQ(eval("Targeted$AllTypes", board), std::nullopt);
    board.targetedCard->typesMutable = false;
    board.targetedCard->typesKnown = false;
    EXPECT_EQ(eval("Targeted$AllTypes", board), std::nullopt);
}

TEST(T5CountDefinedListProps, CastTotalManaSpentSumsTheCastRecord)
{
    BoardView board;
    CardFacts spell = card("Spell", 0, 3);
    spell.manaSpent = {1, 0, 2, 0, 0, 0};
    board.targetedCard = spell;
    EXPECT_EQ(eval("Targeted$CastTotalManaSpent", board), 3);
    // A manual cast leaves no record: the amount stays manual.
    board.targetedCard->manaSpent.clear();
    EXPECT_EQ(eval("Targeted$CastTotalManaSpent", board), std::nullopt);
}

TEST(T5CountDefinedListProps, TotalDamageReceivedReadsTheTurnHistory)
{
    BoardView board;
    EXPECT_EQ(eval("Targeted$TotalDamageReceivedThisTurn", board), std::nullopt);
    board.targetedDamageReceivedThisTurn = 3;
    EXPECT_EQ(eval("Targeted$TotalDamageReceivedThisTurn", board), 3);
}

TEST(T5CountDefinedListProps, ListPropertiesShareTheLastKnownManaCost)
{
    BoardView board;
    board.remembered = QList<CardFacts>{card("A", 1, 2), card("B", 2, 5)};
    EXPECT_EQ(eval("Remembered$CardManaCostLKI", board), 7);
}

TEST(T5CountDefinedListProps, ColorsCountsTheColoursOfTheList)
{
    BoardView board;
    board.exiledWith = QList<CardFacts>{card("A", 1, 2, {}, {QStringLiteral("Red")}),
                                        card("B", 2, 5, {}, {QStringLiteral("Red"), QStringLiteral("Blue")})};
    EXPECT_EQ(eval("ExiledWith$Colors", board), 2);
    board.exiledWith->last().colorsKnown = false;
    EXPECT_EQ(eval("ExiledWith$Colors", board), std::nullopt);
}

TEST(T5CountDefinedListProps, EquippedReadsCountersThroughTheSharedReader)
{
    BoardView board;
    CardFacts host = card("Host", 2, 2);
    host.countersKnown = true;
    host.counters.insert(QStringLiteral("P1P1"), 2);
    board.attachedHostCard = host;
    EXPECT_EQ(eval("Equipped$CardCounters.P1P1", board), 2);
    EXPECT_EQ(eval("Equipped$CardPower", board), 2);
}

TEST(T5CountDefinedListProps, TargetedControllerReadsItsCounters)
{
    BoardView board;
    // Like TargetedPlayer$Counters, a kind the player has none of is 0.
    EXPECT_EQ(eval("TargetedController$Counters.Poison", board), 0);
    board.targetedControllerCounters.insert(QStringLiteral("poison"), 2);
    EXPECT_EQ(eval("TargetedController$Counters.Poison", board), 2);
    EXPECT_EQ(eval("TargetedController$Speed", board), std::nullopt);
    board.targetedControllerSpeed = 2;
    EXPECT_EQ(eval("TargetedController$Speed", board), 2);
    EXPECT_EQ(eval("TargetedController$LandsInGraveyard", board), std::nullopt);
    board.targetedControllerGraveyardCards =
        QList<CardFacts>{card("Land", 0, 0, {QStringLiteral("Land")}), card("Bear", 2, 2)};
    EXPECT_EQ(eval("TargetedController$LandsInGraveyard", board), 1);
}

TEST(T5CountDefinedListProps, ValidZoneHeadsCountTheirZoneLists)
{
    BoardView board;
    board.yourGraveyard = QList<CardFacts>{card("G1", 1, 1), card("G2", 2, 2)};
    board.oppGraveyards = QList<CardFacts>{card("G3", 3, 3)};
    board.yourExile = QList<CardFacts>{card("E1", 1, 1)};
    board.exileKnown = true;
    board.yourLibrary = QList<CardFacts>{card("L1", 1, 1), card("L2", 2, 2)};
    EXPECT_EQ(eval("Count$ValidGraveyard Card", board), 3);
    EXPECT_EQ(eval("Count$ValidExile Card", board), 1);
    // The caster's own hand and library are listed with their owner known.
    for (QList<CardFacts> *zone : {&board.yourGraveyard, &*board.yourLibrary}) {
        for (CardFacts &c : *zone) {
            c.ownerKnown = true;
            c.youOwn = true;
        }
    }
    board.oppGraveyards[0].ownerKnown = true;
    EXPECT_EQ(eval("Count$ValidLibrary Creature.YouOwn", board), 2);
    EXPECT_EQ(eval("Count$ValidGraveyard,Exile Card", board), 4);
    // The caster's own hand and library are read together with the graveyard when the selector keeps to them.
    board.yourHand = QList<CardFacts>{card("H1", 1, 1)};
    (*board.yourHand)[0].ownerKnown = true;
    (*board.yourHand)[0].youOwn = true;
    EXPECT_EQ(eval("Count$ValidGraveyard,Library,Hand Card.YouOwn", board), 5);
    // Any owner: the opponents' hands and libraries aren't listed, so it stays manual (#1909).
    EXPECT_EQ(eval("Count$ValidLibrary Card", board), std::nullopt);
    EXPECT_EQ(eval("Count$ValidGraveyard,Library,Hand Card", board), std::nullopt);
}

TEST(T5CountDefinedListProps, ValidAllCountsEveryListedZone)
{
    BoardView board;
    board.battlefield = QList<CardFacts>{card("B1", 1, 1)};
    board.yourGraveyard = QList<CardFacts>{card("G1", 2, 2)};
    board.commandZone = QList<CardFacts>{card("C1", 3, 3)};
    board.commandKnown = true;
    board.exileKnown = true;
    board.yourHand = QList<CardFacts>{card("H1", 4, 4)};
    for (QList<CardFacts> *zone : {&board.battlefield, &board.yourGraveyard, &board.commandZone, &*board.yourHand}) {
        for (CardFacts &c : *zone) {
            c.ownerKnown = true;
            c.youOwn = true;
        }
    }
    // The library is not listed: the count is unknown, never the four cards of the other zones.
    EXPECT_EQ(eval("Count$ValidAll Card.YouOwn", board), std::nullopt);
    board.yourLibrary = QList<CardFacts>{card("L1", 5, 5), card("L2", 6, 6)};
    for (CardFacts &c : *board.yourLibrary) {
        c.ownerKnown = true;
        c.youOwn = true;
    }
    EXPECT_EQ(eval("Count$ValidAll Card.YouOwn", board), 6);
    // Another player's hand or library is not listed: a selector that could match their cards stays manual.
    EXPECT_FALSE(CountExpr::parseAmount(QStringLiteral("Count$ValidAll Card"), {}).isSupported());
}

TEST(T5CountDefinedListProps, CountDevouredReadsTheDevouredCards)
{
    EXPECT_TRUE(CountExpr::parseAmount(QStringLiteral("Count$Devoured Card"), {}).isSupported());
    BoardView board;
    EXPECT_EQ(eval("Count$Devoured Card", board), std::nullopt); // the server did not say: stays manual
    board.devoured = QList<CardFacts>{card("A", 1, 1), card("B", 2, 2)};
    EXPECT_EQ(eval("Count$Devoured Card", board), 2);
    board.devoured = QList<CardFacts>{};
    EXPECT_EQ(eval("Count$Devoured Card", board), 0); // devoured nothing
}

TEST(T5CountDefinedListProps, HeadsWithADifferentSeamStayManual)
{
    // Owned by other slices or needing records the count context has not: the reason names the form. Bare list
    // heads reach the parser as SVar values, the way Forge scripts write them (`SVar:X:Tapped$CardPower`).
    const QList<QPair<QString, QString>> forms = {
        {QStringLiteral("Collected$Amount"), QStringLiteral("count:Collected")},
        {QStringLiteral("TargetedObjects$Amount"), QStringLiteral("count:TargetedObjects")},
        {QStringLiteral("TargetedByTarget$Valid Card"), QStringLiteral("count:TargetedByTarget")},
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

TEST(T5CountDefinedListProps, OnlyTheTargetedListReadsTheDamageRecord)
{
    // #1909: no other list has a branch for it; it stays manual instead of answering a toughness sum.
    for (const char *text : {"Remembered$TotalDamageReceivedThisTurn", "ParentTargeted$TotalDamageReceivedThisTurn",
                             "Sacrificed$TotalDamageReceivedThisTurn"}) {
        EXPECT_FALSE(CountExpr::parseAmount(QString::fromLatin1(text), {}).isSupported()) << text;
    }
    EXPECT_FALSE(CountExpr::parseAmount(QStringLiteral("Enchanted$TotalDamageReceivedThisTurn"), {}).isSupported());
    // The Targeted list still reads the damage record.
    BoardView board;
    board.targetedDamageReceivedThisTurn = 4;
    EXPECT_EQ(eval("Targeted$TotalDamageReceivedThisTurn", board), 4);
}

TEST(T5CountDefinedListProps, HandAndLibrarySelectorsKeepToTheCastersOwnCards)
{
    // #1909: only the caster's hand and library are listed, so a selector another player's cards can match stays
    // manual instead of counting 0 for them. A selector that names a whole hand (its size is public) is counted.
    for (const char *text :
         {"Count$ValidHand Card.YouOwn", "Count$ValidHand Land.YouOwn", "Count$ValidHand Card.OppOwn",
          "Count$ValidHand Creature.YouCtrl", "Count$ValidHand Permanent.YouCtrl+cmcGE5",
          "Count$ValidHand Card.TargetedPlayerOwn", "Count$ValidHand Card.RememberedPlayerCtrl",
          "Count$ValidHand Card.ChosenCtrl", "Count$ValidLibrary Card.YouOwn",
          "Count$ValidLibrary Creature.Elf+YouCtrl", "Count$ValidLibrary Instant.Red+YouOwn,Sorcery.Red+YouOwn"}) {
        EXPECT_TRUE(CountExpr::parseAmount(QString::fromLatin1(text), {}).isSupported()) << text;
    }
    for (const char *text :
         {"Count$ValidHand Card", "Count$ValidHand Card.nonLand", "Count$ValidHand Creature.Legendary+IsRemembered",
          "Count$ValidLibrary Creature.IsRemembered", "Count$ValidLibrary Land.YourTeamCtrl",
          "Count$ValidLibrary Creature.YouOwn,Artifact", "Count$ValidHand Card.!YouOwn",
          "Count$ValidHand Card.YouDontOwn", "Count$ValidHand Card.nonYouOwn"}) {
        EXPECT_FALSE(CountExpr::parseAmount(QString::fromLatin1(text), {}).isSupported()) << text;
    }
}
