// ChangeZone ChangeNum$ with a count expression (X / Count$ SVar), including a value that evaluates to 0.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *extra = "")
{
    const FaceSupport s = check(ability, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    const FaceSupport s = check(ability, extra);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

const char *kX = "SVar:X:Count$Valid Land.YouCtrl\n";
} // namespace

TEST(ChangezoneChangenumExprSpecTest, HandPickWithCountExpression)
{
    EXPECT_TRUE(supported("ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Battlefield | "
                          "ChangeType$ Creature | ChangeNum$ X",
                          kX));
    EXPECT_TRUE(supported("ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                          "ChangeNum$ X",
                          kX));
}

TEST(ChangezoneChangenumExprSpecTest, GraveyardPickWithCountExpression)
{
    EXPECT_TRUE(supported("ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ Hand | "
                          "ChangeType$ Creature.YouOwn | ChangeNum$ X",
                          kX));
}

TEST(ChangezoneChangenumExprSpecTest, BattlefieldPickWithCountExpression)
{
    EXPECT_TRUE(supported("ChangeZone | Hidden$ True | Origin$ Battlefield | Destination$ Hand | "
                          "ChangeType$ Creature.YouCtrl | ChangeNum$ X",
                          kX));
}

TEST(ChangezoneChangenumExprSpecTest, LibrarySearchWithCountExpression)
{
    EXPECT_TRUE(
        supported("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic | ChangeNum$ X", kX));
}

TEST(ChangezoneChangenumExprSpecTest, UnsupportedExpressionStaysManual)
{
    EXPECT_FALSE(supported("ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Battlefield | "
                           "ChangeType$ Creature | ChangeNum$ X",
                           "SVar:X:Count$NoSuchExpression\n"));
    EXPECT_FALSE(supported("ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Battlefield | "
                           "ChangeType$ Creature | ChangeNum$ Missing"));
}

// A literal `ChangeNum$ 0` differs from an expression that evaluates to 0 (the X = 0 case, which resolves as "find
// none"): a literal zero is a script that can never move a card, so no real card writes it and it is kept manual as
// a malformed script rather than automated as a silent no-op.
TEST(ChangezoneChangenumExprSpecTest, LiteralZeroStaysManual)
{
    EXPECT_FALSE(supported("ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Battlefield | "
                           "ChangeType$ Creature | ChangeNum$ 0"));
}

namespace
{
// Representative script shapes matching the spec, using synthetic test cards. Each verdict below is the
// engine's current answer for that shape, pinned so a change to it is deliberate.
FaceSupport testCard(const char *script)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(script)).faces[0]);
}

QStringList allReasons(const FaceSupport &s)
{
    QStringList all;
    for (const AbilitySupport &a : s.abilities) {
        all += a.reasons;
    }
    return all;
}
} // namespace

TEST(ChangezoneChangenumExprSpecTest, TestEtbSelfNamedSearch)
{
    const FaceSupport s = testCard(
        "Name:Test Etb Searcher\n"
        "ManaCost:2 W\n"
        "Types:Artifact Creature Android\n"
        "PT:3/1\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigSearch | "
        "OptionalDecider$ You | TriggerDescription$ When this creature enters, you may search your library for any "
        "number of cards named Test Etb Searcher, reveal them, put them into your hand, then shuffle.\n"
        "SVar:TrigSearch:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card.namedTest Etb "
        "Searcher | ChangeNum$ X | ShuffleNonMandatory$ True\n"
        "SVar:X:Count$ValidLibrary Card.YouOwn+namedTest Etb Searcher\n");
    // Verified already working: the ETB search with a Count$ValidLibrary X is fully supported.
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(ChangezoneChangenumExprSpecTest, TestEtbCardnameSearch)
{
    const FaceSupport s = testCard(
        "Name:Test Etb Squad\n"
        "ManaCost:2 W\n"
        "Types:Creature Human Soldier\n"
        "PT:2/2\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChange | "
        "OptionalDecider$ You | TriggerDescription$ When CARDNAME enters, you may search your library for any number "
        "of cards named Test Etb Squad, reveal them, put them into your hand, then shuffle.\n"
        "SVar:TrigChange:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card.namedTest Etb "
        "Squad | ChangeNum$ X | ShuffleNonMandatory$ True\n"
        "SVar:X:Count$ValidLibrary Card.YouOwn+namedTest Etb Squad\n");
    // Verified already working: the ETB search with a Count$ValidLibrary X is fully supported.
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(ChangezoneChangenumExprSpecTest, TestLtbChooseOpponentPlainsSearch)
{
    const FaceSupport s = testCard(
        "Name:Test Ltb Plains Searcher\n"
        "ManaCost:2 W\n"
        "Types:Creature Pegasus\n"
        "PT:2/1\n"
        "K:Flying\n"
        "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigChooseOpp "
        "| TriggerDescription$ When CARDNAME leaves the battlefield, choose an opponent who controls more lands than "
        "you. Search your library for a number of Plains cards equal to the difference, reveal those cards, put one of "
        "them onto the battlefield tapped and the rest into your hand, then shuffle.\n"
        "SVar:TrigChooseOpp:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent+withMoreLandsThanYou | "
        "SubAbility$ TrigSearchHand\n"
        "SVar:TrigSearchHand:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Plains.YouCtrl | "
        "ChangeNum$ Z | NoShuffle$ True | ConditionCheckSVar$ X | ConditionSVarCompare$ GE2 | StackDescription$ None | "
        "SubAbility$ TrigSearchPlay\n"
        "SVar:TrigSearchPlay:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Plains.YouCtrl "
        "| ChangeNum$ 1 | StackDescription$ None | NoLooking$ True | Tapped$ True | ConditionCheckSVar$ X\n"
        "SVar:X:Count$Valid Land.ChosenCtrl/Minus.Y\n"
        "SVar:Y:Count$Valid Land.YouCtrl\n"
        "SVar:Z:SVar$X/Minus.1\n");
    // Read end to end: the opponent is chosen through ChoosePlayer with a withMoreLandsThanYou choice, and X reads
    // that chosen player (Count$Valid Land.ChosenCtrl). The first search's NoShuffle$ True is read since #2159: the
    // search handler skips its own shuffle (library_search_handler reads spec.noShuffle) and the script's later
    // search does the shuffling, as in Forge.
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(ChangezoneChangenumExprSpecTest, TestCounterAndSameNameExile)
{
    const FaceSupport s = testCard(
        "Name:Test Same Name Counter\n"
        "ManaCost:3 U U\n"
        "Types:Instant\n"
        "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | SubAbility$ ExileYard | SpellDescription$ Counter "
        "target spell. Search its controller's graveyard, hand, and library for all cards with the same name as that "
        "spell and exile them. Then that player shuffles.\n"
        "SVar:ExileYard:DB$ ChangeZoneAll | Origin$ Graveyard | Destination$ Exile | Defined$ TargetedController | "
        "ChangeType$ TargetedCard.sameName | SubAbility$ ExileHand | StackDescription$ None\n"
        "SVar:ExileHand:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | DefinedPlayer$ TargetedController | "
        "ChangeType$ TargetedCard.sameName | ChangeNum$ NumInHand | Chooser$ You | SubAbility$ ExileLib | "
        "StackDescription$ None\n"
        "SVar:ExileLib:DB$ ChangeZone | Origin$ Library | Destination$ Exile | DefinedPlayer$ TargetedController | "
        "ChangeType$ TargetedCard.sameName | ChangeNum$ NumInLib | Chooser$ You | Shuffle$ True | StackDescription$ "
        "None\n"
        "SVar:NumInHand:TargetedController$CardsInHand\n"
        "SVar:NumInLib:TargetedController$CardsInLibrary\n");
    ASSERT_EQ(s.abilities.size(), 1);
    // Q2a: the ChangeZoneAll `Defined$ TargetedController` link is read now, so the whole chain is supported.
    EXPECT_TRUE(s.abilities[0].supported);
    // The ChangeNum$ amounts are read, and nothing refuses the ChangeZoneAll link.
    const QStringList all = allReasons(s);
    EXPECT_FALSE(all.contains(QStringLiteral("expr:ChangeZone.ChangeNum")));
    EXPECT_FALSE(all.contains(QStringLiteral("defined:ChangeZoneAll.TargetedController")));
}

TEST(ChangezoneChangenumExprSpecTest, OutOfScopeShapesStayManual)
{
    // A targeted card move does not read a count expression.
    EXPECT_FALSE(
        supported("ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | ChangeNum$ X", kX));
}

// P2a: TargetOnly's TargetMax$/TargetMin$ as a computed amount (the server reads it when the spell resolves).
TEST(ChangezoneChangenumExprSpecTest, TargetOnlyComputedBounds)
{
    EXPECT_TRUE(
        supported("TargetOnly | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X", "SVar:X:Count$Valid Creature\n"));
    EXPECT_TRUE(supported("TargetOnly | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ X",
                          "SVar:X:PlayerCountPlayers$Amount\n"));
    EXPECT_TRUE(supported("TargetOnly | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ X",
                          "SVar:X:PlayerCountOpponents$Amount\n"));
    EXPECT_TRUE(supported("TargetOnly | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X",
                          "SVar:X:Count$Valid Creature.YouCtrl+enchanted\n"));
    // A bound that reads the target it is choosing, or that the count language lacks, stays manual.
    EXPECT_FALSE(
        supported("TargetOnly | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X", "SVar:X:Targeted$CardPower\n"));
    EXPECT_FALSE(
        supported("TargetOnly | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X", "SVar:X:Count$NoSuchExpression\n"));
    EXPECT_FALSE(supported("TargetOnly | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ OneEach"));
    EXPECT_TRUE(
        reasons("TargetOnly | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X", "SVar:X:Count$NoSuchExpression\n")
            .contains(QStringLiteral("expr:TargetOnly.TargetMax")));
}

// P2a: DigNum$ X where X is the total mana value of the caster's exiled cards.
TEST(ChangezoneChangenumExprSpecTest, DigNumExileManaValue)
{
    EXPECT_TRUE(supported("Dig | Defined$ You | DigNum$ X | ChangeNum$ All | DestinationZone$ Exile",
                          "SVar:X:Count$ValidExile Card.YouOwn$CardManaCost\n"));
    EXPECT_FALSE(supported("Dig | Defined$ You | DigNum$ X | ChangeNum$ All | DestinationZone$ Exile",
                           "SVar:X:Count$CostCountersRemoved\n"));
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("Count$ValidExile Card.YouOwn$CardManaCost"), {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // exile not listed: stays manual
    board.exileKnown = true;
    CardFacts a;
    a.cmcKnown = true;
    a.cmc = 3;
    CardFacts b = a;
    b.cmc = 4;
    a.ownerKnown = true;
    a.youOwn = true;
    b.ownerKnown = true;
    b.youOwn = true;
    board.yourExile = {a, b};
    EXPECT_EQ(expr.evaluate(board), 7);
}

// P2a: the pick on the targeted player's own zone sized by that player's zone (Cranial Extraction's hand and library).
TEST(ChangezoneChangenumExprSpecTest, TargetedPlayerZoneSizedPick)
{
    const char *target = "SP$ TargetOnly | ValidTgts$ Player | SubAbility$ Pick\n";
    for (const char *zone : {"CardsInHand", "CardsInLibrary", "CardsInGraveyard"}) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QLatin1String(target) +
                             "SVar:Pick:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | DefinedPlayer$ Targeted | "
                             "ChangeType$ Card | ChangeNum$ N | Chooser$ You\nSVar:N:TargetedPlayer$" +
                             QLatin1String(zone) + "\n";
        const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
        QStringList all;
        for (const AbilitySupport &a : s.abilities) {
            all += a.reasons;
        }
        EXPECT_FALSE(all.contains(QStringLiteral("expr:ChangeZone.ChangeNum"))) << zone << all.join(",").toStdString();
    }
    // Without an earlier target the amount has no player to read.
    const FaceSupport none = checkSupport(
        CardScript::parse("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ Exile "
                          "| DefinedPlayer$ Targeted | "
                          "ChangeType$ Card | ChangeNum$ N | Chooser$ You\nSVar:N:TargetedPlayer$CardsInHand\n")
            .faces[0]);
    QStringList all;
    for (const AbilitySupport &a : none.abilities) {
        all += a.reasons;
    }
    EXPECT_TRUE(all.contains(QStringLiteral("expr:ChangeZone.ChangeNum")));
}

CountExpr term(const QString &text)
{
    return CountExpr::parseAmount(QStringLiteral("X"), {{QStringLiteral("X"), text}});
}

// P2a: `TargetedController$CardsIn<Zone>` counts the zone of the controller of the card an earlier link targeted.
TEST(ChangezoneChangenumExprSpecTest, TargetedControllerZoneCounts)
{
    for (const char *zone : {"Hand", "Library", "Graveyard"}) {
        const CountExpr expr = term(QStringLiteral("TargetedController$CardsIn%1").arg(zone));
        ASSERT_TRUE(expr.isSupported()) << zone;
        EXPECT_TRUE(expr.usesTarget()) << zone;
        EXPECT_FALSE(expr.usesTargetBeyondController()) << zone;
        BoardView board;
        EXPECT_EQ(expr.evaluate(board), std::nullopt) << zone; // no target card: stays manual
        board.targetedControllerHand = 3;
        board.targetedControllerLibrary = 40;
        board.targetedControllerGraveyard = 7;
        const int want = QLatin1String(zone) == QLatin1String("Hand")      ? 3
                         : QLatin1String(zone) == QLatin1String("Library") ? 40
                                                                           : 7;
        EXPECT_EQ(expr.evaluate(board), want) << zone;
    }
    EXPECT_FALSE(term(QStringLiteral("TargetedController$CardsInExile")).isSupported());
    // The targeted player's own number is a different term and still reads this link's own target.
    EXPECT_TRUE(term(QStringLiteral("TargetedPlayer$CardsInHand")).usesTargetBeyondController());
}

// The one-card-at-a-time ChangeZone chain ("search its controller's graveyard, hand and library for any number of
// cards with the same name"): each ChangeNum$ names the controller's zone size.
TEST(ChangezoneChangenumExprSpecTest, SameNameSearchChainReadsTargetedController)
{
    const FaceSupport s = testCard(
        "Name:Test Same Name Exile\n"
        "ManaCost:1 B\n"
        "Types:Instant\n"
        "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | SubAbility$ ExileHand\n"
        "SVar:ExileHand:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | DefinedPlayer$ TargetedController | "
        "ChangeType$ TargetedCard.sameName | ChangeNum$ NumInHand | Chooser$ You | SubAbility$ ExileLib | "
        "StackDescription$ None\n"
        "SVar:ExileLib:DB$ ChangeZone | Origin$ Library | Destination$ Exile | DefinedPlayer$ TargetedController | "
        "ChangeType$ TargetedCard.sameName | ChangeNum$ NumInLib | Chooser$ You | Shuffle$ True | StackDescription$ "
        "None\n"
        "SVar:NumInHand:TargetedController$CardsInHand\n"
        "SVar:NumInLib:TargetedController$CardsInLibrary\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(ChangezoneChangenumExprSpecTest, OtherTargetTermsInChangeNumStayManual)
{
    EXPECT_FALSE(supported("ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                           "ChangeNum$ X",
                           "SVar:X:TargetedPlayer$CardsInHand\n"));
}
