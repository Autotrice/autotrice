// Amount expressions the server evaluates at resolve time. SVars below are made up in Forge's syntax.

#include <QFile>
#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/token_effect.h>

using namespace rules;

namespace
{
std::optional<int> eval(const char *amount, const QMap<QString, QString> &svars, const BoardView &board = {})
{
    const CountExpr expr = CountExpr::parseAmount(QString::fromUtf8(amount), svars);
    if (!expr.isSupported()) {
        return std::nullopt;
    }
    return expr.evaluate(board);
}
} // namespace

TEST(ExprEval, SourcePowerAndToughness)
{
    BoardView board;
    board.sourcePower = 4;
    board.sourceToughness = 5;
    const QMap<QString, QString> svars = {{"X", "Count$CardPower"}, {"Y", "Count$CardToughness/Plus.1"}};
    EXPECT_EQ(eval("X", svars, board), 4);
    EXPECT_EQ(eval("Y", svars, board), 6);
    EXPECT_EQ(eval("X", svars), std::nullopt); // power unknown: stays manual
}

TEST(ExprEval, LifeTotal)
{
    BoardView board;
    board.yourLife = 17;
    const QMap<QString, QString> svars = {{"X", "Count$YourLifeTotal/HalfDown"}};
    EXPECT_EQ(eval("X", svars, board), 8);
    EXPECT_EQ(eval("X", svars), std::nullopt);
}

TEST(ExprEval, NegativeAndPositiveSigns)
{
    BoardView board;
    board.sourcePower = 3;
    const QMap<QString, QString> svars = {{"X", "Count$CardPower"}};
    EXPECT_EQ(eval("-X", svars, board), -3);
    EXPECT_EQ(eval("+X", svars, board), 3);
    EXPECT_EQ(eval("-Count$CardPower/Plus.1", svars, board), -4);
    EXPECT_FALSE(CountExpr::parseAmount("-Y", svars).isSupported()); // unknown SVar
}

TEST(ExprEval, Compare)
{
    BoardView board;
    board.yourLife = 7;
    const QMap<QString, QString> svars = {{"Y", "Count$YourLifeTotal"},
                                          {"A", "Count$Compare Y GE5.3.1"},
                                          {"B", "Count$Compare Y LT5.3.1"},
                                          {"C", "Count$Compare Y EQ7.2.0"},
                                          {"D", "Count$Compare Z GE1.1.0"}};
    EXPECT_EQ(eval("A", svars, board), 3);
    EXPECT_EQ(eval("B", svars, board), 1);
    EXPECT_EQ(eval("C", svars, board), 2);
    EXPECT_EQ(eval("D", svars, board), std::nullopt); // Z is not an SVar
}

TEST(ExprEval, ArithmeticOnSVars)
{
    BoardView board;
    board.sourcePower = 5;
    const QMap<QString, QString> svars = {{"X", "Count$CardPower/Times.2/Plus.1"}, {"Z", "Count$CardPower/Minus.2"}};
    EXPECT_FALSE(CountExpr::parseAmount("X", svars).isSupported()); // chained math stays manual
    EXPECT_EQ(eval("Z", svars, board), 3);
}

TEST(ExprEval, TokenAmountExpressionNeedsSVars)
{
    const ScriptAbility token = ScriptAbility::parse("DB$ Token | TokenScript$ b_1_1_test | TokenAmount$ X");
    EXPECT_FALSE(TokenEffect::parse(token).unsupported.isEmpty());
    const QMap<QString, QString> svars = {{"X", "Count$YourLifeTotal"}};
    const TokenEffect effect = TokenEffect::parse(token, &svars);
    EXPECT_TRUE(effect.unsupported.isEmpty());
    EXPECT_EQ(effect.amountExpr, "X");
    const QMap<QString, QString> bad = {{"X", "Count$Devotion.Chartreuse"}};
    EXPECT_FALSE(TokenEffect::parse(token, &bad).unsupported.isEmpty());
}

TEST(ExprEval, RememberedAndTargetedLists)
{
    CardFacts a, b;
    a.powerKnown = b.powerKnown = true;
    a.power = 3;
    b.power = 4;
    a.toughness = 1;
    b.toughness = 2;
    a.cmcKnown = b.cmcKnown = true;
    a.cmc = 2;
    b.cmc = 5;
    BoardView board;
    const QMap<QString, QString> svars = {{"A", "Remembered$Amount"},
                                          {"P", "Remembered$CardPower"},
                                          {"M", "Remembered$CardManaCost"},
                                          {"S", "Count$RememberedSize/Twice"},
                                          {"T", "Targeted$CardToughness"}};
    EXPECT_EQ(eval("A", svars, board), std::nullopt); // no earlier link remembered anything: manual
    board.remembered = QList<CardFacts>{a, b};
    EXPECT_EQ(eval("A", svars, board), 2);
    EXPECT_EQ(eval("P", svars, board), 7);
    EXPECT_EQ(eval("M", svars, board), 7);
    EXPECT_EQ(eval("S", svars, board), 4);
    EXPECT_EQ(eval("T", svars, board), std::nullopt);
    board.targetedCard = b;
    EXPECT_EQ(eval("T", svars, board), 2);
    EXPECT_TRUE(CountExpr::parseAmount("T", svars).usesTarget());
    board.remembered = QList<CardFacts>{CardFacts{}};
    EXPECT_EQ(eval("P", svars, board), std::nullopt); // a card of unknown power
}

// The cards imprinted on the source (ImprintedSize): counted from the list the server fills, never guessed.
TEST(ExprEval, ImprintedSize)
{
    BoardView board;
    const QMap<QString, QString> svars = {{"I", "Count$ImprintedSize"},
                                          {"J", "Count$ImprintedSize/Plus.1"},
                                          {"P", "Count$ImprintedSize/Plus.X"},
                                          {"X", "Count$CardPower"}};
    EXPECT_EQ(eval("I", svars, board), std::nullopt); // the server didn't say what is imprinted: manual
    board.imprinted = QList<CardFacts>{};
    EXPECT_EQ(eval("I", svars, board), 0); // an empty imprint list is a real zero
    EXPECT_EQ(eval("J", svars, board), 1);
    // The imprint link already filtered the cards by type; the list keeps the facts of each imprinted card.
    CardFacts creatureCard;
    creatureCard.typesKnown = true;
    creatureCard.types = {"Creature", "Elf"};
    creatureCard.powerKnown = true;
    creatureCard.power = 2;
    CardFacts instantCard;
    instantCard.typesKnown = true;
    instantCard.types = {"Instant"};
    board.imprinted = QList<CardFacts>{creatureCard, instantCard};
    EXPECT_EQ(eval("I", svars, board), 2);
    board.sourcePower = 3;
    EXPECT_EQ(eval("P", svars, board), 5);
    // A face-down imprinted card has unknown types, but it is still one card.
    CardFacts faceDown;
    faceDown.typesKnown = false;
    board.imprinted->append(faceDown);
    EXPECT_EQ(eval("I", svars, board), 3);
}

TEST(ExprEval, CountersPlayersAndHands)
{
    BoardView board;
    const QMap<QString, QString> svars = {{"C", "Count$CardCounters.P1P1"},
                                          {"O", "PlayerCountOpponents$Amount/Plus.1"},
                                          {"H", "TargetedPlayer$CardsInHand"},
                                          {"Y", "Count$CardsInYourHand"}};
    EXPECT_EQ(eval("C", svars, board), std::nullopt);
    board.sourceCounters = QMap<QString, int>{{"P1P1", 3}};
    EXPECT_EQ(eval("C", svars, board), 3);
    board.opponentCount = 2;
    EXPECT_EQ(eval("O", svars, board), 3);
    EXPECT_EQ(eval("H", svars, board), std::nullopt);
    board.targetPlayerHand = 5;
    EXPECT_EQ(eval("H", svars, board), 5);
    board.yourHandSize = 4;
    EXPECT_EQ(eval("Y", svars, board), 4);
}

TEST(ExprEval, GreatestOfSelection)
{
    CardFacts a, b, c;
    for (CardFacts *f : {&a, &b, &c}) {
        f->youControl = true;
        f->typesKnown = true;
        f->types = {"Creature"};
        f->powerKnown = true;
    }
    a.power = 2;
    b.power = 6;
    c.types = {"Land"};
    c.power = 9;
    BoardView board;
    board.battlefield = {a, b, c};
    const QMap<QString, QString> svars = {{"X", "Count$Valid Creature.YouCtrl$GreatestCardPower"}};
    EXPECT_EQ(eval("X", svars, board), 6);
}

TEST(ExprEval, SumOfPowerToughnessAndManaValue)
{
    CardFacts a, b, c;
    for (CardFacts *f : {&a, &b, &c}) {
        f->youControl = true;
        f->typesKnown = true;
        f->types = {"Creature"};
        f->powerKnown = true;
        f->cmcKnown = true;
    }
    a.power = 2, a.toughness = 3, a.cmc = 1;
    b.power = 6, b.toughness = 1, b.cmc = 4;
    c.types = {"Land"};
    c.power = 9;
    BoardView board;
    board.battlefield = {a, b, c};
    const QMap<QString, QString> svars = {{"P", "Count$Valid Creature.YouCtrl$CardPower"},
                                          {"T", "Count$Valid Creature.YouCtrl$CardToughness"},
                                          {"M", "Count$Valid Creature.YouCtrl$CardManaCost"},
                                          {"G", "Count$ValidGraveyard Creature.YouOwn$CardPower"}};
    EXPECT_EQ(eval("P", svars, board), 8);
    EXPECT_EQ(eval("T", svars, board), 4);
    EXPECT_EQ(eval("M", svars, board), 5);
    board.battlefield[1].powerKnown = false; // a `*` power can't be added up
    EXPECT_EQ(eval("P", svars, board), std::nullopt);
    EXPECT_FALSE(CountExpr::parseAmount("G", svars).isSupported()); // only battlefield sums are modelled
}

TEST(ExprEval, PartyFillsEachRoleOnceAndChangelingFillsAny)
{
    auto creature = [](const QStringList &subtypes, bool changeling = false) {
        CardFacts f;
        f.youControl = true;
        f.typesKnown = true;
        f.types = QStringList{"Creature"} + subtypes;
        f.changeling = changeling;
        return f;
    };
    const QMap<QString, QString> svars = {{"X", "Count$Party"}};
    BoardView board;
    EXPECT_EQ(eval("X", svars, board), 0);
    board.battlefield = {creature({"Wizard"}), creature({"Wizard"})};
    EXPECT_EQ(eval("X", svars, board), 1);
    // A Cleric-Rogue and a second Rogue fill two roles (the multi-role creature takes Cleric).
    board.battlefield = {creature({"Cleric", "Rogue"}), creature({"Rogue"})};
    EXPECT_EQ(eval("X", svars, board), 2);
    board.battlefield = {creature({"Cleric", "Rogue"}), creature({"Rogue"}), creature({"Warrior"}), creature({}, true)};
    EXPECT_EQ(eval("X", svars, board), 4);
    board.battlefield.append(creature({"Wizard"})); // never more than four
    EXPECT_EQ(eval("X", svars, board), 4);
    CardFacts theirs = creature({"Warrior"});
    theirs.youControl = false;
    board.battlefield = {theirs};
    EXPECT_EQ(eval("X", svars, board), 0);
    board.battlefield = {creature({"Wizard"})};
    board.battlefield[0].typesMutable = true;
    EXPECT_EQ(eval("X", svars, board), std::nullopt);
}

TEST(ExprEval, AttackersDeclaredByAnyPlayer)
{
    const QMap<QString, QString> svars = {{"X", "PlayerCountPlayers$AttackersDeclared"},
                                          {"Y", "Count$AttackersDeclared"}};
    BoardView board;
    EXPECT_EQ(eval("X", svars, board), std::nullopt);
    auto history = std::make_shared<TurnHistory>();
    history->attackersDeclared = {{1, 2}, {2, 3}};
    board.turnHistory = history;
    board.viewerId = 1;
    EXPECT_EQ(eval("X", svars, board), 5);
    EXPECT_EQ(eval("Y", svars, board), 2);
    // Opponents attacked this turn: see token_amount_spec_test.
    EXPECT_TRUE(CountExpr::parseAmount("PlayerCountPropertyYou$OpponentsAttackedThisTurn", {}).isSupported());
}

TEST(ExprEval, SacrificedThisTurnScopesSelectorsAndTruncation)
{
    auto makeSac = [](int playerId, const QStringList &types, bool token = false) {
        TurnSacrifice s;
        s.playerId = playerId;
        s.ownerId = playerId;
        s.facts.typesKnown = true;
        s.facts.types = types;
        s.facts.tokenKnown = true;
        s.facts.isToken = token;
        return s;
    };

    const QMap<QString, QString> svars = {
        {"AllPerm", "PlayerCount$SacrificedThisTurn Permanent"},
        {"AllArt", "PlayerCountPlayers$SacrificedThisTurn Artifact"},
        {"YouPerm", "PlayerCountPropertyYou$SacrificedThisTurn Permanent"},
        {"YouFood2", "PlayerCountPropertyYou$SacrificedThisTurn Food/Times.2"},
        {"YouNonTok", "PlayerCountPropertyYou$SacrificedThisTurn Permanent.!token"},
        {"OppCreat", "PlayerCountOpponents$SacrificedThisTurn Creature"},
        {"BadSel", "PlayerCountPlayers$SacrificedThisTurn Card.StrictlySelf"},
    };

    BoardView emptyBoard;
    const CountExpr allPerm = CountExpr::parseAmount("AllPerm", svars);
    EXPECT_TRUE(allPerm.usesSacrificedThisTurn());
    EXPECT_TRUE(allPerm.isSupported());
    EXPECT_EQ(allPerm.evaluate(emptyBoard), std::nullopt);

    auto history = std::make_shared<TurnHistory>();
    history->addSacrifice(makeSac(0, {"Artifact", "Treasure"}, true));
    history->addSacrifice(makeSac(0, {"Artifact", "Food"}, true));
    history->addSacrifice(makeSac(0, {"Creature", "Goblin"}, false));
    history->addSacrifice(makeSac(1, {"Creature", "Elf"}, false));
    history->addSacrifice(makeSac(2, {"Artifact", "Clue"}, true));

    BoardView board;
    board.turnHistory = history;
    board.viewerId = 0;

    EXPECT_EQ(allPerm.evaluate(board), 5);
    EXPECT_EQ(CountExpr::parseAmount("AllArt", svars).evaluate(board), 3);
    EXPECT_EQ(CountExpr::parseAmount("YouPerm", svars).evaluate(board), 3);
    EXPECT_EQ(CountExpr::parseAmount("YouFood2", svars).evaluate(board), 2);
    EXPECT_EQ(CountExpr::parseAmount("YouNonTok", svars).evaluate(board), 1);
    EXPECT_EQ(CountExpr::parseAmount("OppCreat", svars).evaluate(board), 1);

    // An entry with unknown types makes typed queries return nullopt (leave manual).
    TurnSacrifice mystery;
    mystery.playerId = 0;
    history->addSacrifice(mystery);
    EXPECT_EQ(CountExpr::parseAmount("AllArt", svars).evaluate(board), std::nullopt);

    // Truncated history returns nullopt rather than a wrong count.
    auto capped = std::make_shared<TurnHistory>();
    for (int i = 0; i <= TurnHistory::kMaxEntries; ++i) {
        capped->addSacrifice(makeSac(0, {"Artifact", "Treasure"}, true));
    }
    EXPECT_TRUE(capped->sacrificesTruncated);
    board.turnHistory = capped;
    EXPECT_EQ(allPerm.evaluate(board), std::nullopt);

    // Unsupported selectors are rejected at parse time and do not build a node.
    const CountExpr bad = CountExpr::parseAmount("BadSel", svars);
    EXPECT_FALSE(bad.isSupported());
    EXPECT_FALSE(bad.usesSacrificedThisTurn());
    EXPECT_EQ(bad.evaluate(board), std::nullopt);
}

namespace
{
CardFacts creature(const QStringList &types, int power, bool mine, bool targetOwns = false, bool targetKnown = false)
{
    CardFacts f;
    f.youControl = mine;
    f.typesKnown = true;
    f.types = types;
    f.powerKnown = true;
    f.power = power;
    f.targetPlayerKnown = targetKnown;
    f.controlledByTarget = targetOwns;
    return f;
}
} // namespace

TEST(ExprEval, GreatestPowerAmongNonSubtypeCreatures)
{
    BoardView board;
    board.battlefield = {creature({"Creature", "Human"}, 6, true), creature({"Creature", "Elf"}, 3, true),
                         creature({"Creature", "Bear"}, 2, true), creature({"Creature", "Giant"}, 9, false)};
    const QMap<QString, QString> svars = {{"X", "Count$Valid Creature.YouCtrl+nonHuman$GreatestCardPower"}};
    EXPECT_EQ(eval("X", svars, board), 3);
    board.battlefield = {creature({"Creature", "Human"}, 6, true)};
    EXPECT_EQ(eval("X", svars, board), 0); // nothing matches
    CardFacts unsure = creature({"Creature"}, 4, true);
    unsure.typesKnown = false;
    board.battlefield.append(unsure);
    EXPECT_EQ(eval("X", svars, board), std::nullopt); // can't judge the types: stays manual
}

TEST(ExprEval, GreatestPowerAmongTargetedPlayersCreatures)
{
    const QMap<QString, QString> svars = {{"Z", "Count$Valid Creature.TargetedPlayerCtrl$GreatestCardPower"}};
    BoardView board;
    board.battlefield = {creature({"Creature"}, 5, false, true, true), creature({"Creature"}, 2, false, true, true),
                         creature({"Creature"}, 8, true, false, true)};
    EXPECT_EQ(eval("Z", svars, board), 5);
    board.battlefield = {creature({"Creature"}, 5, false, true, false)}; // no player target
    EXPECT_EQ(eval("Z", svars, board), std::nullopt);
}

/// The real scripts read from the Forge cardsfolder: their greatest-power SVars parse and evaluate.
TEST(ExprEval, RealScriptGreatestPowerSVars)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const auto svarsOf = [&](const QString &file) {
        QMap<QString, QString> svars;
        QFile f(folder + "/" + file);
        if (f.open(QIODevice::ReadOnly)) {
            for (const QString &line : QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'))) {
                if (line.startsWith("SVar:")) {
                    const QString rest = line.mid(5);
                    const int colon = rest.indexOf(':');
                    svars.insert(rest.left(colon), rest.mid(colon + 1).trimmed());
                }
            }
        }
        return svars;
    };
    BoardView board;
    board.battlefield = {creature({"Creature", "Human"}, 6, true, false, true),
                         creature({"Creature", "Elf"}, 3, true, false, true),
                         creature({"Creature", "Bear"}, 7, false, true, true)};
    const QMap<QString, QString> wild = svarsOf("r/return_of_the_wildspeaker.txt");
    ASSERT_TRUE(wild.contains("X"));
    EXPECT_EQ(eval("X", wild, board), 3);
    const QMap<QString, QString> abundance = svarsOf("i/inscription_of_abundance.txt");
    ASSERT_TRUE(abundance.contains("Z"));
    EXPECT_EQ(eval("Z", abundance, board), 7);
}

TEST(ExprEval, TriggeredCardCountersAndColors)
{
    // Real shape: Bloodtracker-style `TriggeredCard$CardCounters.P1P1`.
    const QMap<QString, QString> svars = {{"X", "TriggeredCard$CardCounters.P1P1"},
                                          {"A", "TriggeredCard$CardCounters.ALL"},
                                          {"N", "TriggeredCard$CardNumColors"}};
    BoardView board;
    EXPECT_EQ(eval("X", svars, board), std::nullopt); // no triggered card: manual
    CardFacts card;
    card.countersKnown = true;
    card.counters = {{"P1P1", 3}, {"LORE", 2}};
    card.colorsKnown = true;
    card.colors = {"White", "Blue"};
    board.triggeredCard = card;
    EXPECT_EQ(eval("X", svars, board), 3);
    EXPECT_EQ(eval("A", svars, board), 5);
    EXPECT_EQ(eval("N", svars, board), 2);
    EXPECT_TRUE(CountExpr::parseAmount("X", svars).usesTriggeredCard());
    board.triggeredCard->countersKnown = false; // an unnamed counter may be any kind
    EXPECT_EQ(eval("X", svars, board), std::nullopt);
}

TEST(ExprEval, TriggeredSpellManaValueAndTargetedPlayerZones)
{
    // Bounteous Kirin: X = TriggeredSpellAbility$CardManaCostLKI. Kitsune's Technique:
    // TargetedPlayer$CardsInLibrary/HalfUp.
    const QMap<QString, QString> svars = {{"X", "TriggeredSpellAbility$CardManaCostLKI"},
                                          {"L", "TargetedPlayer$CardsInLibrary/HalfUp"},
                                          {"G", "TargetedPlayer$CardsInGraveyard"}};
    BoardView board;
    const CountExpr spell = CountExpr::parseAmount("X", svars);
    ASSERT_TRUE(spell.isSupported());
    EXPECT_TRUE(spell.usesTriggeredSpell());
    EXPECT_EQ(eval("X", svars, board), std::nullopt);
    CardFacts card;
    card.cmcKnown = true;
    card.cmc = 4;
    board.triggeredCard = card;
    EXPECT_EQ(eval("X", svars, board), 4);
    EXPECT_EQ(eval("L", svars, board), std::nullopt);
    board.targetPlayerLibrary = 33;
    board.targetPlayerGraveyard = 6;
    EXPECT_EQ(eval("L", svars, board), 17);
    EXPECT_EQ(eval("G", svars, board), 6);
}

TEST(ExprEval, DifferentPowersVoidLeftGraveyardAndLifeLost)
{
    auto creature = [](int power) {
        CardFacts c;
        c.typesKnown = true;
        c.types = {"Creature"};
        c.youControl = true;
        c.powerKnown = true;
        c.power = power;
        c.toughness = 1;
        return c;
    };
    BoardView board;
    board.battlefield = {creature(2), creature(2), creature(3), creature(5)};
    const QMap<QString, QString> svars = {{"D", "Count$Valid Creature.YouCtrl$DifferentCardPower"},
                                          {"V", "Count$Void.1.0"},
                                          {"G", "Count$LeftGraveyardThisTurn Card.YouOwn"},
                                          {"L", "Count$LifeYouLostThisTurn"}};
    EXPECT_EQ(eval("D", svars, board), 3);
    board.battlefield[0].powerKnown = false;
    EXPECT_EQ(eval("D", svars, board), std::nullopt);

    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    board.viewerId = 1;
    EXPECT_EQ(eval("V", svars, board), 0);
    EXPECT_EQ(eval("G", svars, board), 0);
    history->lifeLost[1] = 4;
    EXPECT_EQ(eval("L", svars, board), 4);

    TurnMove move;
    move.from = "grave";
    move.to = "rfg";
    move.ownerId = 1;
    move.controllerId = 1;
    move.facts.typesKnown = true;
    move.facts.types = {"Creature"};
    history->addMove(move);
    EXPECT_EQ(eval("G", svars, board), 1);
    EXPECT_EQ(eval("V", svars, board), 0); // a graveyard move is not a battlefield exit

    move.from = "table";
    move.to = "grave";
    history->addMove(move);
    EXPECT_EQ(eval("V", svars, board), 1);

    // A spell cast whose keywords are unknown might have been warped, so "no void" can't be said.
    auto fresh = std::make_shared<TurnHistory>();
    TurnCast cast;
    cast.casterId = 1;
    fresh->addCast(cast);
    board.turnHistory = fresh;
    EXPECT_EQ(eval("V", svars, board), std::nullopt);
    fresh->casts[0].spell.card.keywordsKnown = true;
    EXPECT_EQ(eval("V", svars, board), 0);
}

TEST(ExprEval, WasCastFromHand)
{
    auto history = std::make_shared<TurnHistory>();
    auto cast = [](int caster, const QString &from, bool known = true) {
        TurnCast c;
        c.casterId = caster;
        c.spell.card.typesKnown = true;
        c.spell.card.types = {"Creature"};
        c.spell.card.castFromKnown = known;
        c.spell.card.castFromZone = from;
        return c;
    };
    history->addCast(cast(1, "hand"));
    history->addCast(cast(1, "command"));
    history->addCast(cast(2, "hand"));
    BoardView board;
    board.turnHistory = history;
    board.viewerId = 1;
    const QMap<QString, QString> svars = {{"A", "Count$ThisTurnCast_Card.wasCastFromHand"},
                                          {"B", "Count$ThisTurnCast_Card.wasCastFromYourHandByYou"}};
    EXPECT_EQ(eval("A", svars, board), 2);
    EXPECT_EQ(eval("B", svars, board), 1);
    history->addCast(cast(1, QString(), false));
    EXPECT_EQ(eval("A", svars, board), std::nullopt);
}

// CS4: the two-way cast-origin counts, each answering from its own board fact and staying unknown without it.
TEST(ExprEval, CastOriginCounts)
{
    const QMap<QString, QString> svars = {{"E", "Count$wasCastFromExile.3.1"},
                                          {"L", "Count$wasCastFromYourLibrary.2.1"},
                                          {"P", "Count$IfCastInOwnMainPhase.4.2"},
                                          {"N", "Count$IfCastInOwnMainPhase.N.0"},
                                          {"S", "Count$wasCastFromExile.X.1"}};
    BoardView board;
    for (const char *name : {"E", "L", "P"}) {
        EXPECT_EQ(eval(name, svars, board), std::nullopt) << name; // not recorded: manual
    }
    board.castFromExile = true;
    board.castFromLibrary = false;
    board.castInOwnMainPhase = true;
    EXPECT_EQ(eval("E", svars, board), 3);
    EXPECT_EQ(eval("L", svars, board), 1);
    EXPECT_EQ(eval("P", svars, board), 4);
    board.castFromExile = false;
    board.castFromLibrary = true;
    board.castInOwnMainPhase = false;
    EXPECT_EQ(eval("E", svars, board), 1);
    EXPECT_EQ(eval("L", svars, board), 2);
    EXPECT_EQ(eval("P", svars, board), 2);
    EXPECT_FALSE(CountExpr::parseAmount("Count$IfCastInOwnMainPhase.4", {}).isSupported()); // needs both results
}

namespace
{
CardFacts typed(const QStringList &types, bool you = true)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = types;
    card.youControl = you;
    card.ownerKnown = true;
    card.youOwn = you;
    return card;
}
} // namespace

// EXPR-AMOUNTS-3: `$CardTypes` counts the different card types among the matching cards (delirium).
TEST(ExprEval, DistinctCardTypesAndDelirium)
{
    BoardView board;
    board.yourGraveyard = {typed({"Creature", "Elf"}), typed({"Artifact", "Creature"}), typed({"Land"}),
                           typed({"Legendary", "Instant"})};
    const QMap<QString, QString> svars = {
        {"X", "Count$ValidGraveyard Card.YouOwn$CardTypes"}, {"D", "Count$Delirium.5.2"}, {"E", "Count$Delirium.1.0"}};
    EXPECT_EQ(eval("X", svars, board), 4);
    EXPECT_EQ(eval("D", svars, board), 5);
    EXPECT_EQ(eval("E", svars, board), 1);
    board.yourGraveyard.removeLast();
    EXPECT_EQ(eval("X", svars, board), 3);
    EXPECT_EQ(eval("D", svars, board), 2);
    board.yourGraveyard.last().typesKnown = false;
    EXPECT_EQ(eval("X", svars, board), std::nullopt); // a card whose types can't be read: stays manual
}

// EXPR-AMOUNTS-3: Metalcraft, Threshold and Hellbent are comparisons over counts the server already makes.
TEST(ExprEval, MetalcraftThresholdHellbent)
{
    BoardView board;
    board.battlefield = {typed({"Artifact"}), typed({"Artifact", "Creature"}), typed({"Artifact"}, false)};
    const QMap<QString, QString> svars = {{"M", "Count$Metalcraft.4.2"},
                                          {"T", "Count$Threshold.5.3"},
                                          {"H", "Count$Hellbent.3.1"},
                                          {"Bad", "Count$Metalcraft.x.2"}};
    EXPECT_EQ(eval("M", svars, board), 2); // two artifacts you control
    board.battlefield.append(typed({"Artifact"}));
    EXPECT_EQ(eval("M", svars, board), 4);
    for (int i = 0; i < 7; ++i) {
        board.yourGraveyard.append(typed({"Land"}));
    }
    EXPECT_EQ(eval("T", svars, board), 5);
    board.yourGraveyard.removeLast();
    EXPECT_EQ(eval("T", svars, board), 3);
    board.yourHandSize = 0;
    EXPECT_EQ(eval("H", svars, board), 3);
    board.yourHandSize = 2;
    EXPECT_EQ(eval("H", svars, board), 1);
    EXPECT_FALSE(CountExpr::parseAmount("Bad", svars).isSupported());
}

// EXPR-AMOUNTS-3: a planeswalker subtype is a valid property (the "Triumph" cycle).
TEST(ExprEval, PlaneswalkerSubtypeCount)
{
    BoardView board;
    board.battlefield = {typed({"Legendary", "Planeswalker", "Chandra"}), typed({"Legendary", "Planeswalker", "Jace"}),
                         typed({"Legendary", "Planeswalker", "Chandra"}, false)};
    const QMap<QString, QString> svars = {{"Y", "Count$Valid Planeswalker.Chandra+YouCtrl"},
                                          {"X", "Count$Compare Y GE1.5.3"}};
    EXPECT_EQ(eval("X", svars, board), 5);
    board.battlefield.removeFirst();
    EXPECT_EQ(eval("X", svars, board), 3);
}

// EXPR-AMOUNTS-4: list values beyond power and mana value, creature types, graveyard distinct counts.
TEST(ExprEval, ListSumPtCountersAndTypes)
{
    CardFacts a;
    a.powerKnown = true;
    a.power = 3;
    a.toughness = 4;
    a.cmcKnown = true;
    a.cmc = 5;
    a.colorsKnown = true;
    a.colors = {"Red", "Green"};
    a.countersKnown = true;
    a.counters = {{"LOYALTY", 3}, {"P1P1", 2}};
    a.typesKnown = true;
    a.types = {"Artifact", "Creature", "Golem"};
    CardFacts b = a;
    b.cmc = 2;
    b.types = {"Land"};
    b.counters = {{"LOYALTY", 1}};
    BoardView board;
    board.targetedCard = a;
    board.parentTargetedCard = a;
    board.remembered = QList<CardFacts>{a, b};
    const QMap<QString, QString> svars = {{"S", "Targeted$CardSumPT"},
                                          {"C", "Targeted$CardCounters.ALL"},
                                          {"L", "ParentTargeted$CardCounters.loyalty"},
                                          {"N", "Targeted$CardNumColors"},
                                          {"T", "Remembered$CardTypes"},
                                          {"G", "Remembered$GreatestCardManaCost"}};
    EXPECT_EQ(eval("S", svars, board), 7);
    EXPECT_EQ(eval("C", svars, board), 5);
    EXPECT_EQ(eval("L", svars, board), 3);
    EXPECT_EQ(eval("N", svars, board), 2);
    EXPECT_EQ(eval("T", svars, board), 3); // Artifact, Creature, Land
    EXPECT_EQ(eval("G", svars, board), 5);
    board.remembered->append(CardFacts{}); // nothing known about the third card
    EXPECT_EQ(eval("T", svars, board), std::nullopt);
    EXPECT_EQ(eval("G", svars, board), std::nullopt);
    board.targetedCard->powerKnown = false;
    EXPECT_EQ(eval("S", svars, board), std::nullopt);
}

TEST(ExprEval, TriggeredCardValid)
{
    CardFacts mountain;
    mountain.typesKnown = true;
    mountain.types = {"Land", "Mountain"};
    BoardView board;
    board.triggeredCard = mountain;
    const QMap<QString, QString> svars = {{"X", "TriggeredCard$Valid Mountain/Plus.2"}};
    EXPECT_EQ(eval("X", svars, board), 3);
    board.triggeredCard->types = {"Land", "Forest"};
    EXPECT_EQ(eval("X", svars, board), 2);
    EXPECT_EQ(eval("X", svars), std::nullopt);
}

TEST(ExprEval, CreatureTypesAndGraveyardDistinct)
{
    auto creature = [](QStringList types) {
        CardFacts c;
        c.typesKnown = true;
        c.types = types;
        c.youControl = true;
        return c;
    };
    BoardView board;
    board.battlefield = {creature({"Legendary", "Creature", "Elf", "Warrior"}), creature({"Creature", "Elf", "Druid"}),
                         creature({"Artifact", "Creature", "Golem"})};
    const QMap<QString, QString> svars = {{"T", "Count$Valid Creature.YouCtrl$CreatureType"},
                                          {"M", "Count$ValidGraveyard Card.YouOwn$DifferentCardManaCost"}};
    EXPECT_EQ(eval("T", svars, board), 4); // Elf, Warrior, Druid, Golem
    board.battlefield.append(creature({"Land", "Creature", "Forest", "Dryad"}));
    board.battlefield.append(creature({"Artifact", "Creature", "Equipment", "Lizard"}));
    EXPECT_EQ(eval("T", svars, board), 6); // + Dryad, Lizard; Forest and Equipment aren't creature types
    board.battlefield[0].changeling = true;
    EXPECT_EQ(eval("T", svars, board), std::nullopt); // has every type
    board.battlefield[0].changeling = false;
    board.battlefield[1].typesMutable = true;
    EXPECT_EQ(eval("T", svars, board), std::nullopt);

    CardFacts g1, g2, g3;
    for (CardFacts *g : {&g1, &g2, &g3}) {
        g->cmcKnown = true;
        g->ownerKnown = true;
        g->youOwn = true;
        g->typesKnown = true;
        g->types = {"Instant"};
    }
    g1.cmc = 2;
    g2.cmc = 2;
    g3.cmc = 4;
    board.yourGraveyard = {g1, g2, g3};
    EXPECT_EQ(eval("M", svars, board), 2);
    board.yourGraveyard[2].cmcKnown = false;
    EXPECT_EQ(eval("M", svars, board), std::nullopt);
}

TEST(ExprEval, DevotionCountsColouredSymbolsOfYourPermanents)
{
    auto perm = [](const QString &cost, bool mine = true) {
        CardFacts f;
        f.typesKnown = true;
        f.types = {"Creature"};
        f.youControl = mine;
        f.manaCostKnown = true;
        f.manaCost = cost;
        return f;
    };
    BoardView board;
    board.battlefield = {perm("2 B B"),     perm("1 B/R"),          perm("X B"),
                         perm("R P", true), perm("B B B B", false), perm("")};
    board.battlefield[3].manaCost = QStringLiteral("R/P");
    const QMap<QString, QString> svars = {{"B", "Count$Devotion.Black"},
                                          {"R", "Count$Devotion.Red"},
                                          {"D", "Count$DevotionDual.Black.Red"},
                                          {"W", "Count$Devotion.White"}};
    EXPECT_EQ(eval("B", svars, board), 4); // BB, hybrid B/R, X B; the opponent's permanent doesn't count
    EXPECT_EQ(eval("R", svars, board), 2); // hybrid B/R and Phyrexian R
    EXPECT_EQ(eval("D", svars, board), 5); // a B/R hybrid symbol counts once (CR 700.5a)
    EXPECT_EQ(eval("W", svars, board), 0);
    board.battlefield[0].manaCostKnown = false;
    EXPECT_EQ(eval("B", svars, board), std::nullopt);
    BoardView athreos;
    athreos.battlefield = {perm("W/B")};
    const QMap<QString, QString> dual = {{"A", "Count$DevotionDual.White.Black"}};
    EXPECT_EQ(eval("A", dual, athreos), 1); // a W/B symbol is white or black: one symbol, counted once
}

TEST(ExprEval, DifferentCardNamesCountsDistinctNames)
{
    auto land = [](const QString &name) {
        CardFacts f;
        f.typesKnown = true;
        f.types = {"Land"};
        f.youControl = true;
        f.nameKnown = true;
        f.name = name;
        return f;
    };
    BoardView board;
    board.battlefield = {land("Forest"), land("Forest"), land("Island"), land("Plains")};
    const QMap<QString, QString> svars = {{"X", "Count$Valid Land.YouCtrl$DifferentCardNames"},
                                          {"G", "Count$ValidGraveyard Permanent.YouOwn$DifferentCardNames"}};
    EXPECT_EQ(eval("X", svars, board), 3);
    board.battlefield[1].nameKnown = false; // a face-down card's name is hidden
    EXPECT_EQ(eval("X", svars, board), std::nullopt);
    CardFacts g = land("Swamp");
    g.ownerKnown = true;
    g.youOwn = true;
    board.battlefield.clear();
    board.yourGraveyard = {g, g};
    EXPECT_EQ(eval("G", svars, board), 1);
}
