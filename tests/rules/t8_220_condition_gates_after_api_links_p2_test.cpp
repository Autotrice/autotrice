// T8-220 (part 2 of 7): `condition:after-<api>` refusals for a gate that sits behind an earlier link.
//
// The gate is measured when the link is planned, before the earlier links have run. It stands when the earlier links
// can't write what it reads, or when the resolver can re-read it at step time. The fixtures below are the in-scope
// cards' scripts, trimmed to the links that carry the gate.

#include <QMap>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/link_facts.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

/// The support reasons of every ability of every face of @p script.
QStringList reasonsFor(const QString &script)
{
    QStringList reasons;
    for (const CardFace &face : CardScript::parse(script).faces) {
        for (const auto &ability : checkSupport(face).abilities) {
            reasons += ability.reasons;
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

/// True when @p reasons names @p reason (the coverage dump joins reasons with commas).
bool has(const QStringList &reasons, const QString &reason)
{
    return reasons.contains(reason);
}

/// True when @p reasons names an `condition:after-<api>` refusal.
bool afterReason(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(QLatin1String("condition:after-"))) {
            return true;
        }
    }
    return false;
}

// The in-scope cards, trimmed to the links that carry the gate. Kept verbatim otherwise.
const QMap<QString, QString> &inScopeCards()
{
    static const QMap<QString, QString> cards = {
        {QStringLiteral("Desperate Plea"),
         QStringLiteral(
             "Name:Desperate Plea\nManaCost:1 B\nTypes:Sorcery Lesson\n"
             "A:SP$ Charm | Cost$ 1 B Sac<1/Creature> | MinCharmNum$ 1 | CharmNum$ 2 | Choices$ "
             "DBChangeZone,DBDestroy\n"
             "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | "
             "ValidTgts$ Creature.YouOwn | TgtPrompt$ Select target creature card in your graveyard | "
             "ConditionDefined$ ThisTargetedCard | ConditionPresent$ Card.powerLEX | "
             "SpellDescription$ Return target creature card from your graveyard to the battlefield if its power is "
             "less than or equal to the sacrificed creature's power.\n"
             "SVar:DBDestroy:DB$ Destroy | ValidTgts$ Creature | SpellDescription$ Destroy target creature.\n"
             "SVar:X:Sacrificed$CardPower\n")},
        {QStringLiteral("Getaway Glamer"),
         QStringLiteral(
             "Name:Getaway Glamer\nManaCost:W\nTypes:Instant\nK:Spree\n"
             "A:SP$ Charm | Choices$ DBExile,DBDestroy | MinCharmNum$ 1 | CharmNum$ 2\n"
             "SVar:DBExile:DB$ ChangeZone | ModeCost$ 1 | Origin$ Battlefield | Destination$ Exile | "
             "ValidTgts$ Creature.!token | TgtPrompt$ Select target nontoken creature | SubAbility$ DelTrig | "
             "RememberChanged$ True | SpellDescription$ Exile target nontoken creature. Return it to the battlefield "
             "under its owner's control at the beginning of the next end step.\n"
             "SVar:DelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn | "
             "RememberObjects$ Remembered | SubAbility$ DBCleanup | TriggerDescription$ Return exiled card to the "
             "battlefield under its owner's control.\n"
             "SVar:TrigReturn:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | "
             "Defined$ DelayTriggerRememberedLKI\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
             "SVar:DBDestroy:DB$ Destroy | ModeCost$ 2 | ValidTgts$ Creature | ConditionDefined$ Targeted | "
             "ConditionPresent$ Creature.greatestPower | SpellDescription$ Destroy target creature if no other "
             "creature has greater power.\n")},
        {QStringLiteral("Once and Future"),
         QStringLiteral(
             "Name:Once and Future\nManaCost:3 G\nTypes:Instant\n"
             "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | TgtPrompt$ Select target card in your "
             "graveyard to return to your hand | ValidTgts$ Card.YouOwn | SubAbility$ DBTarget | AIManaPref$ G\n"
             "SVar:DBTarget:DB$ TargetOnly | TargetMin$ 0 | TargetMax$ 1 | TgtZone$ Graveyard | TgtPrompt$ Select up "
             "to one target card in your graveyard to put on top of your library | ValidTgts$ Card.YouOwn | "
             "TargetUnique$ True | RememberObjects$ ThisTargetedCard | SubAbility$ DBReturn\n"
             "SVar:DBReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Library | Hidden$ True | "
             "Defined$ Remembered | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ DBReturn2\n"
             "SVar:DBReturn2:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | Hidden$ True | "
             "Defined$ Remembered | ConditionCheckSVar$ X | SubAbility$ DBExile\n"
             "SVar:DBExile:DB$ ChangeZone | Defined$ Self | Origin$ Stack | Destination$ Exile | "
             "SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
             "SVar:X:Count$Adamant.Green.1.0\n")},
        {QStringLiteral("Phelia, Exuberant Shepherd"),
         QStringLiteral(
             "Name:Phelia, Exuberant Shepherd\nManaCost:1 W\nTypes:Legendary Creature Dog\nPT:2/2\nK:Flash\n"
             "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigExile\n"
             "SVar:TrigExile:DB$ ChangeZone | ValidTgts$ Permanent.Other+nonLand | TargetMin$ 0 | TargetMax$ 1 | "
             "Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | SubAbility$ DelTrig\n"
             "SVar:DelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigBounce | "
             "RememberObjects$ RememberedLKI | SubAbility$ DBCleanup\n"
             "SVar:TrigBounce:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | "
             "Defined$ DelayTriggerRememberedLKI | Imprint$ True | SubAbility$ DBPutCounter\n"
             "SVar:DBPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
             "ConditionDefined$ Imprinted | ConditionPresent$ Card.YouCtrl+ThisTurnEntered | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n")},
        {QStringLiteral("Planar Genesis"),
         QStringLiteral(
             "Name:Planar Genesis\nManaCost:G U\nTypes:Instant\n"
             "A:SP$ PeekAndReveal | Defined$ You | PeekAmount$ 4 | NoReveal$ True | RememberPeeked$ True | "
             "SubAbility$ PickOne\n"
             "SVar:PickOne:DB$ ChooseCard | Defined$ You | Amount$ 1 | Choices$ Card.IsRemembered | "
             "Mandatory$ True | ChoiceZone$ Library | SubAbility$ DBChangeZoneBattlefield\n"
             "SVar:DBChangeZoneBattlefield:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
             "Defined$ ChosenCard | ConditionDefined$ Remembered | ConditionPresent$ Card.Land+ChosenCard | "
             "ConditionCompare$ EQ1 | Tapped$ True | Optional$ True | SubAbility$ DBChangeZoneHand\n"
             "SVar:DBChangeZoneHand:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Library | Destination$ Hand | "
             "ConditionDefined$ Remembered | ConditionPresent$ Card.ChosenCard+inZoneBattlefield | "
             "ConditionCompare$ EQ0 | SubAbility$ DBRestRandomOrder\n"
             "SVar:DBRestRandomOrder:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Library | "
             "Destination$ Library | LibraryPosition$ -1 | RandomOrder$ True | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True | ClearRemembered$ True\n")},
        {QStringLiteral("Unyielding Gatekeeper"),
         QStringLiteral(
             "Name:Unyielding Gatekeeper\nManaCost:1 W\nTypes:Creature Elephant Cleric\nPT:3/2\n"
             "T:Mode$ TurnFaceUp | ValidCard$ Card.Self | Execute$ TrigExile\n"
             "SVar:TrigExile:DB$ ChangeZone | IsCurse$ True | ValidTgts$ Permanent.nonLand+Other | "
             "Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | SubAbility$ DBReturn\n"
             "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | ConditionDefined$ Targeted | "
             "GainControl$ True | ConditionPresent$ Card.YouCtrl | Destination$ Battlefield | "
             "SubAbility$ DBToken\n"
             "SVar:DBToken:DB$ Token | TokenScript$ wu_2_2_detective | TokenOwner$ TargetedController | "
             "ConditionDefined$ Targeted | ConditionPresent$ Card.YouCtrl | ConditionCompare$ EQ0 | "
             "SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        {QStringLiteral("Wanderwine Farewell"),
         QStringLiteral("Name:Wanderwine Farewell\nManaCost:5 U U\nTypes:Kindred Sorcery Merfolk\nK:Convoke\n"
                        "A:SP$ ChangeZone | TargetMin$ 1 | TargetMax$ 2 | ValidTgts$ Permanent.nonLand | "
                        "Origin$ Battlefield | Destination$ Hand | RememberChanged$ True | SubAbility$ DBToken\n"
                        "SVar:DBToken:DB$ Token | TokenAmount$ Remembered$Amount | TokenScript$ wu_1_1_merfolk | "
                        "ConditionPresent$ Merfolk.YouCtrl | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
    };
    return cards;
}

QString card(const char *name)
{
    return inScopeCards().value(QString::fromLatin1(name));
}

} // namespace

// The adamant count reads the mana spent to cast the spell, which no link of the resolve can change: the
// graveyard moves that read it are guarded.
TEST(T8_220ConditionGates, AdamantCountIsFixedAtCast)
{
    EXPECT_TRUE(linkfacts::castFixedCount(QStringLiteral("Count$Adamant.Green.1.0")));
    EXPECT_TRUE(linkfacts::castFixedCount(QStringLiteral("Count$Adamant.White.0.1")));
}

TEST(T8_220ConditionGates, OnceAndFutureMovesAfterAnAdamantCount)
{
    EXPECT_FALSE(afterReason(reasonsFor(card("Once and Future"))))
        << reasonsFor(card("Once and Future")).join(' ').toStdString();
}

// The gate sits on the link's own target, which is chosen when that link runs: no earlier link can have moved it,
// so the guard reads it live.
TEST(T8_220ConditionGates, CharmModeGateOnItsOwnTargetStands)
{
    EXPECT_FALSE(afterReason(reasonsFor(card("Desperate Plea"))))
        << reasonsFor(card("Desperate Plea")).join(' ').toStdString();
}

TEST(T8_220ConditionGates, SpreeModeGateOnItsOwnTargetStands)
{
    EXPECT_FALSE(afterReason(reasonsFor(card("Getaway Glamer"))))
        << reasonsFor(card("Getaway Glamer")).join(' ').toStdString();
}

TEST(T8_220ConditionGates, PheliaCountsTheImprintedCard)
{
    EXPECT_FALSE(afterReason(reasonsFor(card("Phelia, Exuberant Shepherd"))))
        << reasonsFor(card("Phelia, Exuberant Shepherd")).join(' ').toStdString();
}

// Still manual: the gate follows two ChangeZones and the link after it (a same-zone ChangeZoneAll) can't be
// guarded, so skipping the gated move could leave it working from a result that never happened.
TEST(T8_220ConditionGates, PlanarGenesisStaysManualForItsLaterChangeZoneAll)
{
    EXPECT_TRUE(has(reasonsFor(card("Planar Genesis")), QStringLiteral("condition:after-changezone")))
        << reasonsFor(card("Planar Genesis")).join(' ').toStdString();
}

// Still manual: the gate reads the chain's target after it left the battlefield (ChangeZone exile, then return),
// and a state selector can't be read as the target was (CR 608.2h).
TEST(T8_220ConditionGates, UnyieldingGatekeeperStaysManualForItsMovedTarget)
{
    EXPECT_TRUE(has(reasonsFor(card("Unyielding Gatekeeper")), QStringLiteral("condition:after-changezone")))
        << reasonsFor(card("Unyielding Gatekeeper")).join(' ').toStdString();
}

TEST(T8_220ConditionGates, WanderwineFarewellCountsTheMerfolkAfterTheReturn)
{
    EXPECT_FALSE(afterReason(reasonsFor(card("Wanderwine Farewell"))))
        << reasonsFor(card("Wanderwine Farewell")).join(' ').toStdString();
}

// The amount is readable only because the earlier ChangeZone plans what it remembers: with no planned set the
// guard can't work out `Remembered$Amount` when the step runs.
TEST(T8_220ConditionGates, RememberedAmountWithoutAPlannedSetStaysManual)
{
    const QString script =
        QStringLiteral("Name:Test Remembered Amount\nTypes:Sorcery\n"
                       "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBToken\n"
                       "SVar:DBToken:DB$ Token | TokenAmount$ Remembered$Amount | TokenScript$ wu_1_1_merfolk | "
                       "ConditionPresent$ Merfolk.YouCtrl\n");
    EXPECT_TRUE(afterReason(reasonsFor(script))) << reasonsFor(script).join(' ').toStdString();
}

// A gate on the imprint set needs an earlier link that imprints: without one the guard has nothing to read.
TEST(T8_220ConditionGates, ImprintGateWithoutAnImprintProducerStaysManual)
{
    const QString script =
        QStringLiteral("Name:Test Imprint Gate\nTypes:Sorcery\n"
                       "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBPut\n"
                       "SVar:DBPut:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
                       "ConditionDefined$ Imprinted | ConditionPresent$ Card.YouCtrl\n");
    EXPECT_TRUE(afterReason(reasonsFor(script))) << reasonsFor(script).join(' ').toStdString();
}
