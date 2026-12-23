// t6-remember-zone-move-producers-b: the second pass over RememberDrawn. The first pass read the
// plain "read how many were drawn" shapes; these are the followers that read the drawn cards through
// the count reader (their size, a player property of their controllers) and the reflexive trigger or
// the each-of loop that runs on them. Dig RememberRevealed without a full reveal and the spliced
// memory of a countered spell stay manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all.append(a.reasons);
    }
    return all;
}

::testing::AssertionResult noReason(const char *text, const char *reason)
{
    const QStringList r = reasonsOf(text);
    if (r.contains(QString::fromLatin1(reason))) {
        return ::testing::AssertionFailure()
               << reason << " still refused; all reasons: " << r.join(QStringLiteral(", ")).toStdString();
    }
    return ::testing::AssertionSuccess();
}

::testing::AssertionResult hasReason(const char *text, const char *reason)
{
    const QStringList r = reasonsOf(text);
    if (!r.contains(QString::fromLatin1(reason))) {
        return ::testing::AssertionFailure()
               << reason << " not refused; all reasons: " << r.join(QStringLiteral(", ")).toStdString();
    }
    return ::testing::AssertionSuccess();
}
} // namespace

// --- Draw: followers that read the drawn cards ------------------------------------------------------

TEST(T6RememberZoneMoveProducersB, RememberedSizeOfADrawIsRead)
{
    // Sarek: the draw is remembered, then a +1/+1 counters link is gated on how many cards were drawn.
    EXPECT_TRUE(noReason("Name:Test Sarek\nManaCost:1 G W\nTypes:Creature Advisor\nPT:0/5\n"
                         "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | "
                         "Execute$ TrigDraw\n"
                         "SVar:TrigDraw:DB$ Draw | NumCards$ Y | RememberDrawn$ True | SubAbility$ DBCounters\n"
                         "SVar:DBCounters:DB$ PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | "
                         "CounterNum$ 2 | ConditionCheckSVar$ Z | ConditionSVarCompare$ GE3 | SubAbility$ DBCleanup\n"
                         "SVar:Y:SVar$X/DivideEvenlyDown.5\n"
                         "SVar:X:Count$Valid Creature.YouCtrl$CreatureType\n"
                         "SVar:Z:Count$RememberedSize\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n",
                         "param:Draw.RememberDrawn"));
}

TEST(T6RememberZoneMoveProducersB, PlayerCountOfTheDrawnCardsIsRead)
{
    // Cut a Deal: each opponent draws, then the caster draws for each of those who drew or are remembered.
    EXPECT_TRUE(noReason("Name:Test Deal\nManaCost:2 W\nTypes:Sorcery\n"
                         "A:SP$ Draw | Defined$ Opponent | RememberDrawn$ AllReplaced | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ X | SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                         "SVar:X:PlayerCountOpponents$HasPropertyIsRememberedOrController\n",
                         "param:Draw.RememberDrawn"));
}

TEST(T6RememberZoneMoveProducersB, ImmediateTriggerReadsTheDrawnCards)
{
    // The Royal Scions: the reflexive trigger counts what the ultimate draw remembered.
    EXPECT_TRUE(noReason("Name:Test Scions\nManaCost:1 U R\nTypes:Planeswalker Will Rowan\nLoyalty:5\n"
                         "A:AB$ Draw | Cost$ SubCounter<8/LOYALTY> | Planeswalker$ True | Ultimate$ True | "
                         "NumCards$ 4 | RememberDrawn$ AllReplaced | SubAbility$ DBTrigger\n"
                         "SVar:DBTrigger:DB$ ImmediateTrigger | ConditionDefined$ Remembered | "
                         "ConditionPresent$ Card | ConditionCompare$ GE4 | Execute$ DBDamage | "
                         "SubAbility$ DBCleanup\n"
                         "SVar:DBDamage:DB$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                         "SVar:X:Count$ValidHand Card.YouOwn\n",
                         "param:Draw.RememberDrawn"));
}

TEST(T6RememberZoneMoveProducersB, RepeatEachOverTheDrawnCardsIsRead)
{
    // Read the Runes: each drawn card is discarded unless a permanent is sacrificed.
    EXPECT_TRUE(noReason("Name:Test Runes\nManaCost:X U\nTypes:Instant\n"
                         "A:SP$ Draw | NumCards$ X | SubAbility$ DBRepeat | RememberDrawn$ AllReplaced\n"
                         "SVar:DBRepeat:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Card.IsRemembered | "
                         "Zone$ Hand | RepeatSubAbility$ DBDiscard | SubAbility$ DBCleanup\n"
                         "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | "
                         "UnlessCost$ Sac<1/Permanent> | UnlessPayer$ You\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                         "SVar:X:Count$xPaid\n",
                         "param:Draw.RememberDrawn"));
}

TEST(T6RememberZoneMoveProducersB, SingleModeCharmDrawReadsTheDrawnCards)
{
    // Rise of the Deathbringer: the chosen mode is the only link that runs, so the draw is the branch's first link.
    EXPECT_TRUE(noReason("Name:Test Deathbringer\nManaCost:4 B\nTypes:Instant\n"
                         "A:SP$ Charm | Choices$ DBDraw,DBPumpAll\n"
                         "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | RememberDrawn$ AllReplaced | "
                         "SubAbility$ DBLoseLife\n"
                         "SVar:DBLoseLife:DB$ LoseLife | Defined$ You | LifeAmount$ Y | SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                         "SVar:DBPumpAll:DB$ PumpAll | ValidCards$ Creature | NumAtt$ -3 | NumDef$ -3 | IsCurse$ True\n"
                         "SVar:X:Count$Valid Creature.YouCtrl$GreatestCardPower\n"
                         "SVar:Y:Remembered$Amount\n",
                         "param:Draw.RememberDrawn"));
}

TEST(T6RememberZoneMoveProducersB, VoteChoiceDrawReadsTheDrawnCards)
{
    // Messenger Jays: the vote is the branch's only earlier link, so the quill draw is planned from the library as
    // it stands and the discard reads the drawn cards.
    EXPECT_TRUE(noReason("Name:Test Jays\nManaCost:4 U\nTypes:Creature Bird\nPT:2/1\n"
                         "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                         "Execute$ TrigVote\n"
                         "SVar:TrigVote:DB$ Vote | Defined$ Player | Choices$ DBVoteFeather,DBVoteQuill | "
                         "StoreVoteNum$ True\n"
                         "SVar:DBVoteFeather:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | "
                         "CounterNum$ VoteNum\n"
                         "SVar:DBVoteQuill:DB$ Draw | NumCards$ VoteNum | SubAbility$ DBDiscard | "
                         "RememberDrawn$ AllReplaced\n"
                         "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ X | Mode$ TgtChoose | "
                         "SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                         "SVar:X:Remembered$Amount\n",
                         "param:Draw.RememberDrawn"));
}

// --- Draw: what stays manual ------------------------------------------------------------------------

TEST(T6RememberZoneMoveProducersB, UpToDrawWithRememberedStaysManual)
{
    // Truce: the up-to handler asks each drawer how many to draw, so the remembered cards aren't planned.
    EXPECT_TRUE(hasReason("Name:Test Truce\nManaCost:2 W\nTypes:Instant\n"
                          "A:SP$ Draw | Defined$ Player | Upto$ True | NumCards$ 2 | RememberDrawn$ AllReplaced | "
                          "SubAbility$ DBRepeat\n"
                          "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBGainLife | "
                          "SubAbility$ DBCleanup\n"
                          "SVar:DBGainLife:DB$ GainLife | LifeAmount$ X | Defined$ Player.IsRemembered\n"
                          "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                          "SVar:X:Remembered$Amount\n",
                          "param:Draw.RememberDrawn"));
}

TEST(T6RememberZoneMoveProducersB, DiscardOfATargetedPlayerAfterADrawIsRead)
{
    // Laquatus's Creativity: the draw targets the player, so `Defined$ Targeted` is the drawer and the discard can
    // read the drawn cards.
    EXPECT_TRUE(noReason("Name:Test Creativity\nManaCost:4 U\nTypes:Sorcery\n"
                         "A:SP$ Draw | NumCards$ X | ValidTgts$ Player | RememberDrawn$ AllReplaced | "
                         "SubAbility$ DBDiscard\n"
                         "SVar:DBDiscard:DB$ Discard | Defined$ Targeted | Mode$ TgtChoose | NumCards$ 1 | "
                         "SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                         "SVar:X:TargetedPlayer$CardsInHand\n",
                         "param:Draw.RememberDrawn"));
}

// --- Dig: RememberRevealed needs a full reveal ------------------------------------------------------

TEST(T6RememberZoneMoveProducersB, DigRemembersRevealedOnlyWhenEveryLookedCardIsShown)
{
    const char *dig =
        "Name:Test Durin\nManaCost:3 R G\nTypes:Legendary Artifact\n"
        "T:Mode$ AttackersDeclared | AttackingPlayer$ You | Execute$ TrigDig | TriggerZones$ Battlefield\n"
        "SVar:TrigDig:DB$ Dig | DigNum$ 1 | ChangeNum$ All | Reveal$ True | RememberRevealed$ True | "
        "ChangeValid$ Creature.IsRemembered | DestinationZone$ Battlefield | Tapped$ True | "
        "Attacking$ True | DestinationZone2$ Library | LibraryPosition2$ 0 | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
    EXPECT_TRUE(noReason(dig, "param:Dig.RememberRevealed"));
    // With RevealOptional$ the shown cards are the player's choice. A Dig of one card has only one, so the
    // server asks and remembers it on a yes; with more looked cards it stays manual.
    EXPECT_TRUE(noReason("Name:Test Watchtower\nManaCost:no cost\nTypes:Land\n"
                         "A:AB$ Dig | Cost$ 2 T | DigNum$ 1 | RevealOptional$ True | RememberRevealed$ True | "
                         "ChangeValid$ Land.Basic+IsRemembered | ChangeNum$ All | DestinationZone$ Battlefield | "
                         "Tapped$ True | DestinationZone2$ Library | LibraryPosition2$ 0 | SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n",
                         "param:Dig.RememberRevealed"));
    EXPECT_TRUE(hasReason("Name:Test Watchtower Two\nManaCost:no cost\nTypes:Land\n"
                          "A:AB$ Dig | Cost$ 2 T | DigNum$ 2 | RevealOptional$ True | RememberRevealed$ True | "
                          "DestinationZone$ Hand | DestinationZone2$ Library | LibraryPosition2$ 0\n",
                          "param:Dig.RememberRevealed"));
}

// --- Counter: the cards spliced onto the countered spell -------------------------------------------

TEST(T6RememberZoneMoveProducersB, SplicedMemoryOfACounteredSpellStaysManual)
{
    // Minamo's Meddling: splice is not modelled, so the cards spliced onto the countered spell can't be read.
    EXPECT_TRUE(hasReason("Name:Test Meddling\nManaCost:2 U U\nTypes:Instant\n"
                          "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | "
                          "RememberSplicedOntoCounteredSpell$ True | SubAbility$ DBDiscard\n"
                          "SVar:DBDiscard:DB$ Discard | Defined$ TargetedController | "
                          "DiscardValid$ Card.sharesNameWith Remembered | Mode$ RevealDiscardAll\n",
                          "param:Counter.RememberSplicedOntoCounteredSpell"));
}
