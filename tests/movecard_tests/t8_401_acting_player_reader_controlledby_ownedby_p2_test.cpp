/** @file t8_401_acting_player_reader_controlledby_ownedby_p2_test.cpp
 *  @brief ControlledBy / OwnedBy player references (part 2): the support check no longer raises the
 *         `ControlledBy` / `OwnedBy` reasons for TargetedController, ChoosingPlayer, DelayTriggerRemembered,
 *         NextOpponentToYourLeft and the Spawner> forms; the selector answers from the facts it is given.
 *         Scripts are the Forge lines of the cards named.
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const auto &face : script.faces) {
        for (const rules::AbilitySupport &a : rules::checkSupport(face).abilities) {
            all.append(a.reasons);
        }
    }
    return all;
}

bool mentions(const QStringList &reasons, const QString &needle)
{
    for (const QString &r : reasons) {
        if (r.contains(needle)) {
            return true;
        }
    }
    return false;
}

void expectNoPlayerRef(const QString &script, const QString &needle)
{
    const QStringList reasons = faceReasons(script);
    EXPECT_FALSE(mentions(reasons, needle)) << reasons.join(" || ").toStdString();
}

} // namespace

TEST(T8_401ControlledByOwnedByP2, NezumiGraverobberOwnedByTargetedController)
{
    expectNoPlayerRef(
        QStringLiteral("Name:Nezumi Graverobber\nManaCost:1 B\nTypes:Creature Rat Rogue\nPT:2/1\n"
                       "A:AB$ ChangeZone | Cost$ 1 B | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card.OppOwn "
                       "| SubAbility$ DBFlip\n"
                       "SVar:DBFlip:DB$ SetState | Defined$ Self | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | "
                       "Mode$ Flip\n"
                       "SVar:X:Count$ValidGraveyard Card.OwnedBy TargetedController\n"),
        QStringLiteral("OwnedBy TargetedController"));
}

TEST(T8_401ControlledByOwnedByP2, BarroomBrawlNextOpponentToYourLeft)
{
    expectNoPlayerRef(
        QStringLiteral("Name:Test Brawl\nManaCost:1 G\nTypes:Sorcery\n"
                       "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | SubAbility$ DBFight\n"
                       "SVar:DBFight:DB$ Fight | Defined$ ParentTarget | ValidTgts$ Creature.ControlledBy "
                       "NextOpponentToYourLeft\n"),
        QStringLiteral("NextOpponentToYourLeft"));
}

TEST(T8_401ControlledByOwnedByP2, FatalLoreChoosingPlayer)
{
    expectNoPlayerRef(
        QStringLiteral("Name:Test Lore\nManaCost:2 B B\nTypes:Sorcery\n"
                       "A:SP$ Charm | Chooser$ Opponent | Choices$ DrawThree,DestroyAndDraw\n"
                       "SVar:DrawThree:DB$ Draw | NumCards$ 3 | Defined$ You\n"
                       "SVar:DestroyAndDraw:DB$ Destroy | ValidTgts$ Creature.ControlledBy ChoosingPlayer | "
                       "TargetMin$ 0 | TargetMax$ 2 | NoRegen$ True | SubAbility$ ChooserDraws\n"
                       "SVar:ChooserDraws:DB$ Draw | NumCards$ 3 | Defined$ ChoosingPlayer | Upto$ True\n"),
        QStringLiteral("ControlledBy ChoosingPlayer"));
}

TEST(T8_401ControlledByOwnedByP2, KittKantoDelayTriggerRemembered)
{
    expectNoPlayerRef(
        QStringLiteral(
            "Name:Test Kitt\nManaCost:1 R G W\nTypes:Legendary Creature Cat\nPT:3/3\n"
            "T:Mode$ Phase | Phase$ BeginCombat | Execute$ TrigImmediateTrig | TriggerZones$ Battlefield\n"
            "SVar:TrigImmediateTrig:AB$ ImmediateTrigger | Cost$ tapXType<2/Creature> | RememberObjects$ "
            "TriggeredPlayer | Execute$ TrigPump\n"
            "SVar:TrigPump:DB$ Pump | ValidTgts$ Creature.ControlledBy DelayTriggerRemembered | NumAtt$ +2 | "
            "NumDef$ +2 | KW$ Trample | SubAbility$ DBGoad\n"
            "SVar:DBGoad:DB$ Goad | Defined$ Targeted\n"),
        QStringLiteral("DelayTriggerRemembered"));
}

TEST(T8_401ControlledByOwnedByP2, MemoryVampireSpawnerDefendingPlayer)
{
    expectNoPlayerRef(
        QStringLiteral(
            "Name:Test Vampire\nManaCost:4 U B\nTypes:Creature Vampire\nPT:4/4\n"
            "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ "
            "TrigMill | TriggerZones$ Battlefield\n"
            "SVar:TrigMill:DB$ Mill | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ MaxTgt | NumCards$ X | "
            "SubAbility$ TrigImmediateTrig\n"
            "SVar:TrigImmediateTrig:DB$ ImmediateTrigger | UnlessCost$ CollectEvidence<9> | UnlessPayer$ You | "
            "UnlessSwitched$ True | Execute$ TrigCast\n"
            "SVar:TrigCast:DB$ Play | ValidTgts$ Card.nonLand+OwnedBy Spawner>TriggeredDefendingPlayer | "
            "TgtZone$ Graveyard | ValidSA$ Spell | WithoutManaCost$ True | Optional$ True\n"
            "SVar:MaxTgt:PlayerCountPlayers$Amount\nSVar:X:TriggerCount$DamageAmount\n"),
        QStringLiteral("OwnedBy Spawner>TriggeredDefendingPlayer"));
}

TEST(T8_401ControlledByOwnedByP2, FireLordSozinSpawnerTriggeredTarget)
{
    expectNoPlayerRef(
        QStringLiteral(
            "Name:Test Sozin\nManaCost:no cost\nTypes:Legendary Creature Human\nPT:5/5\n"
            "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ "
            "TrigImmediateTrig | TriggerZones$ Battlefield\n"
            "SVar:TrigImmediateTrig:AB$ ImmediateTrigger | Cost$ X | Execute$ TrigChangeZone\n"
            "SVar:TrigChangeZone:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | "
            "TargetMax$ Y | ValidTgts$ Creature.OwnedBy Spawner>TriggeredTarget | MaxTotalTargetCMC$ X | "
            "GainControl$ True\n"
            "SVar:X:Count$xPaid\nSVar:Y:Count$ValidGraveyard Creature.OwnedBy Spawner>TriggeredTarget\n"),
        QStringLiteral("OwnedBy Spawner>TriggeredTarget"));
}

// The selector reads the new players from the facts the caller resolved, and answers Unknown without them.
TEST(T8_401ControlledByOwnedByP2, SelectorAnswersFromFacts)
{
    using rules::Match;
    rules::CardFacts card;
    card.typesKnown = true;
    card.types = {QStringLiteral("Creature")};
    card.controllerId = 2;

    const auto left = rules::ValidSelector::parse(QStringLiteral("Creature.ControlledBy NextOpponentToYourLeft"));
    ASSERT_TRUE(left.isSupported());
    EXPECT_EQ(left.matches(card), Match::Unknown);
    card.mutableCold().nextOpponentLeftId = 2;
    EXPECT_EQ(left.matches(card), Match::Yes);
    card.mutableCold().nextOpponentLeftId = 3;
    EXPECT_EQ(left.matches(card), Match::No);

    const auto choosing = rules::ValidSelector::parse(QStringLiteral("Creature.ControlledBy ChoosingPlayer"));
    ASSERT_TRUE(choosing.isSupported());
    EXPECT_EQ(choosing.matches(card), Match::Unknown);
    card.mutableCold().choosingPlayerId = 2;
    EXPECT_EQ(choosing.matches(card), Match::Yes);
    card.mutableCold().choosingPlayerId = 1;
    EXPECT_EQ(choosing.matches(card), Match::No);
    EXPECT_EQ(rules::ValidSelector::parse(QStringLiteral("Creature.!ControlledBy ChoosingPlayer")).matches(card),
              Match::Yes);

    const auto delayed = rules::ValidSelector::parse(QStringLiteral("Creature.ControlledBy DelayTriggerRemembered"));
    ASSERT_TRUE(delayed.isSupported());
    EXPECT_EQ(delayed.matches(card), Match::Unknown);
    card.rememberedPlayerKnown = true;
    card.controlledByRememberedPlayer = true;
    EXPECT_EQ(delayed.matches(card), Match::Yes);
    card.controlledByRememberedPlayer = false;
    EXPECT_EQ(delayed.matches(card), Match::No);

    rules::CardFacts owned;
    owned.typesKnown = true;
    owned.types = {QStringLiteral("Card")};
    owned.ownerKnown = true;
    owned.ownerId = 2;
    const auto targetedCtrl = rules::ValidSelector::parse(QStringLiteral("Card.OwnedBy TargetedController"));
    ASSERT_TRUE(targetedCtrl.isSupported());
    EXPECT_EQ(targetedCtrl.matches(owned), Match::Unknown);
    owned.mutableCold().ownedBy.targetedController = 2;
    EXPECT_EQ(targetedCtrl.matches(owned), Match::Yes);
    owned.mutableCold().ownedBy.targetedController = 1;
    EXPECT_EQ(targetedCtrl.matches(owned), Match::No);
}

// A hand count reads only the caster's hand, so `OwnedBy TargetedController` (an opponent's hand) must stay refused
// rather than silently counting 0.
TEST(T8_401ControlledByOwnedByP2, ValidHandOwnedByTargetedControllerStaysRefused)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("Name:Test Hierarchy\nManaCost:2 U\nTypes:Instant\n"
                       "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Library | "
                       "LibraryPosition$ 0 | SubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X\n"
                       "SVar:X:Count$ValidHand Creature.OwnedBy TargetedController\n"));
    EXPECT_TRUE(mentions(reasons, QStringLiteral("ValidHand"))) << reasons.join(" || ").toStdString();
}
