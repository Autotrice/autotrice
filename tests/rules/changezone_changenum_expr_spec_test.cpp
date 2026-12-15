// ChangeZone ChangeNum$ with a count expression (X / Count$ SVar), including a value that evaluates to 0.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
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

// The named cards of the spec, with their real Forge scripts (Oracle text dropped). Each verdict below is the
// engine's current answer for that shape, pinned so a change to it is deliberate.
FaceSupport realCard(const char *script)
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

TEST(ChangezoneChangenumExprSpecTest, AndromedanAutomatonsRealScript)
{
    const FaceSupport s = realCard(
        "Name:Andromedan Automatons\n"
        "ManaCost:2 W\n"
        "Types:Artifact Creature Android\n"
        "PT:3/1\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigSearch | "
        "OptionalDecider$ You | TriggerDescription$ When this creature enters, you may search your library for any "
        "number of cards named Andromedan Automatons, reveal them, put them into your hand, then shuffle.\n"
        "SVar:TrigSearch:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card.namedAndromedan "
        "Automatons | ChangeNum$ X | ShuffleNonMandatory$ True\n"
        "SVar:X:Count$ValidLibrary Card.YouOwn+namedAndromedan Automatons\n");
    // Verified already working: the ETB search with a Count$ValidLibrary X is fully supported.
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(ChangezoneChangenumExprSpecTest, BattalionFootSoldierRealScript)
{
    const FaceSupport s = realCard(
        "Name:Battalion Foot Soldier\n"
        "ManaCost:2 W\n"
        "Types:Creature Human Soldier\n"
        "PT:2/2\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChange | "
        "OptionalDecider$ You | TriggerDescription$ When CARDNAME enters, you may search your library for any number "
        "of cards named Battalion Foot Soldier, reveal them, put them into your hand, then shuffle.\n"
        "SVar:TrigChange:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card.namedBattalion Foot "
        "Soldier | ChangeNum$ X | ShuffleNonMandatory$ True\n"
        "SVar:X:Count$ValidLibrary Card.YouOwn+namedBattalion Foot Soldier\n");
    // Verified already working: the ETB search with a Count$ValidLibrary X is fully supported.
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(ChangezoneChangenumExprSpecTest, BoreasChargerRealScript)
{
    const FaceSupport s = realCard(
        "Name:Boreas Charger\n"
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
    // Stays manual for reasons outside ChangeNum$ expressions: the opponent is chosen through ChoosePlayer with a
    // withMoreLandsThanYou choice, and X reads that chosen player (Count$Valid Land.ChosenCtrl).
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(allReasons(s).contains(QStringLiteral("valid:ChosenCtrl")));
}

TEST(ChangezoneChangenumExprSpecTest, CounterboreRealScript)
{
    const FaceSupport s = realCard(
        "Name:Counterbore\n"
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
    // Stays manual: the ChangeNum$ values read the targeted spell's controller (TargetedController$CardsInHand), which
    // a count expression cannot use, and the chain uses ChangeZoneAll Defined$ TargetedController.
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(allReasons(s).contains(QStringLiteral("expr:ChangeZone.ChangeNum")));
}

TEST(ChangezoneChangenumExprSpecTest, OutOfScopeShapesStayManual)
{
    // A targeted card move and an exile origin do not read a count expression.
    EXPECT_FALSE(
        supported("ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | ChangeNum$ X", kX));
    EXPECT_FALSE(supported("ChangeZone | Hidden$ True | Origin$ Exile | Destination$ Hand | ChangeType$ Card.YouOwn | "
                           "ChangeNum$ X",
                           kX));
}
