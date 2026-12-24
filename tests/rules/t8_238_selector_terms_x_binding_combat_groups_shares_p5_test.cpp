// t8-238 part 5: shares-with references (`sharesCreatureTypeWith Valid <selector>`, `sharesCreatureTypeWithAll
// Tapped`, `sharesNameWith MovedToGrave`, `sharesNameWith Valid <selector>`, `sharesOwnerWith TriggeredCard`,
// `sharesPermanentTypeWith`). Made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QString reasons(const QString &face)
{
    const FaceSupport support = checkSupport(CardScript::parse(face).faces[0]);
    QStringList all = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        all.append(ability.reasons);
    }
    return all.join(QStringLiteral(";"));
}
} // namespace

// Still manual: the server records no tapped-as-cost / moved-to-graveyard cards for a selector to read.
TEST(T8_238SharesP5, SharesCreatureTypeWithAllTappedStaysManual)
{
    EXPECT_NE(reasons(QStringLiteral(
                  "Name:T1\nManaCost:5\nTypes:Artifact\n"
                  "A:AB$ ChangeZone | Cost$ tapXType<2/Creature> | ChangeType$ Creature.sharesCreatureTypeWithAll Tapped "
                  "| Origin$ Hand | Destination$ Battlefield | ChangeNum$ 1 | Optional$ True\n")),
              QString());
}

TEST(T8_238SharesP5, SharesNameWithMovedToGraveStaysManual)
{
    EXPECT_NE(reasons(QStringLiteral(
                  "Name:T2\nManaCost:3\nTypes:Artifact\n"
                  "A:AB$ Counter | Cost$ 2 T ExiledMoveToGrave<1/Card.ExiledWithSource/card> | TargetType$ Spell | "
                  "ValidTgts$ Card | ConditionCheckSVar$ X\nSVar:X:Targeted$Valid Card.sharesNameWith MovedToGrave\n")),
              QString());
}

TEST(T8_238SharesP5, SharesNameWithValidCreatureYouCtrl)
{
    EXPECT_EQ(reasons(QStringLiteral(
                  "Name:T3\nManaCost:4\nTypes:Artifact Creature Golem\nPT:3/3\n"
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
                  "TrigChange | OptionalDecider$ You\n"
                  "SVar:TrigChange:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card.sharesNameWith "
                  "Valid Creature.YouCtrl+Other | ChangeNum$ 1 | ShuffleNonMandatory$ True\n")),
              QString());
}

TEST(T8_238SharesP5, SharesOwnerWithTriggeredCard)
{
    EXPECT_EQ(reasons(QStringLiteral(
                  "Name:T4\nManaCost:1 G G\nTypes:Instant\n"
                  "A:SP$ DelayedTrigger | ValidTgts$ Creature | Mode$ ChangesZone | RememberObjects$ Targeted | "
                  "ValidCard$ Card.IsTriggerRemembered | Origin$ Battlefield | Destination$ Graveyard | ThisTurn$ True | "
                  "Execute$ TrigReturn\n"
                  "SVar:TrigReturn:DB$ ChangeZone | ChangeType$ Creature.sharesOwnerWith TriggeredCard | Origin$ "
                  "Graveyard | Destination$ Battlefield | Mandatory$ True | ChangeNum$ 1 | Hidden$ True\n")),
              QString());
}

TEST(T8_238SharesP5, SharesPermanentTypeWithTriggered)
{
    EXPECT_EQ(reasons(QStringLiteral(
                  "Name:T5\nManaCost:3\nTypes:Artifact\n"
                  "T:Mode$ ChangesZone | ValidCard$ Permanent.YouCtrl+nonArtifact | Origin$ Any | Destination$ "
                  "Battlefield | TriggerZones$ Battlefield | Execute$ TrigBounce\n"
                  "SVar:TrigBounce:DB$ ChangeZone | DefinedPlayer$ TriggeredCardController | ChangeType$ "
                  "Triggered.Other+sharesPermanentTypeWith | ChangeNum$ 1 | Origin$ Battlefield | Destination$ Hand | "
                  "Hidden$ True | Optional$ You\n")),
              QString());
}

TEST(T8_238SharesP5, SharesCreatureTypeWithValidCreatureYouCtrl)
{
    EXPECT_EQ(reasons(QStringLiteral(
                  "Name:T6\nManaCost:2 G G\nTypes:Creature Wizard\nPT:2/5\n"
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                  "Execute$ TrigDig\n"
                  "SVar:TrigDig:DB$ Dig | DigNum$ 3 | ChangeNum$ 1 | Optional$ True | ChangeValid$ "
                  "Card.Creature+!sharesCreatureTypeWith Valid Creature.YouCtrl | DestinationZone$ Hand | "
                  "DestinationZone2$ Library | RestRandomOrder$ True\n")),
              QString());
}

// `sharesOwnerWith TriggeredCard` compares the candidate's owner with the trigger card's owner.
TEST(T8_238SharesP5, SharesOwnerWithTriggeredCardJudgesOwners)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.sharesOwnerWith TriggeredCard"));
    EXPECT_TRUE(sel.isSupported());
    CardFacts card;
    card.typesKnown = true;
    card.types = {QStringLiteral("Creature")};
    card.ownerId = 1;
    card.triggeredCardOwnerId = 1;
    EXPECT_EQ(sel.matches(card), Match::Yes);
    card.triggeredCardOwnerId = 0;
    EXPECT_EQ(sel.matches(card), Match::No);
    card.triggeredCardOwnerId = -1; // not supplied: unanswerable, never "no"
    EXPECT_EQ(sel.matches(card), Match::Unknown);
}

// Other references of `sharesOwnerWith` are not read.
TEST(T8_238SharesP5, SharesOwnerWithOtherReferenceRefused)
{
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Creature.sharesOwnerWith Remembered")).isSupported());
}
