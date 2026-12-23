// T8-387 (part 2): the acting-player reader for `Defined$` on the group effects that act on one player's
// permanents (TapAll / UntapAll / PumpAll), the "top card of that player's library" forms Manifest and Cloak
// read, and PeekAndReveal's target beside a Defined player. Scripts are made-up cards in the shape the real
// cards use (Power Sink, Mana Web, War's Toll, Sands of Time, Curse of Bounty, Reins of Power, Concussive Bolt,
// Sleep, Orochi Soul-Reaver, Thieving Amalgam, Etrata, Deadly Fugitive, Keen Duelist, Phyrexian Portal,
// Chaos Dragon).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport check(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString card(const QString &ability, const QString &svars = QString())
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n') + svars;
}

/// A face with one trigger and the SVar links it runs.
QString cardWithTrigger(const QString &trigger, const QString &svars)
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\nT:") + trigger + QLatin1Char('\n') + svars;
}

QStringList allReasons(const FaceSupport &support)
{
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.removeDuplicates();
    return reasons;
}

/// Every line of the face (the links and the trigger's chain) is automated: what a card leaving the dump needs.
void expectRead(const FaceSupport &support)
{
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << " "
                                       << ability.reasons.join(QStringLiteral(", ")).toStdString();
    }
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(QStringLiteral(", ")).toStdString();
}

/// The face keeps raising exactly @p reason (a form left manual for now).
void expectRefused(const FaceSupport &support, const char *reason)
{
    const QStringList reasons = allReasons(support);
    EXPECT_TRUE(reasons.contains(QString::fromLatin1(reason))) << reasons.join(QStringLiteral(", ")).toStdString();
}

} // namespace

// Power Sink: "that player taps all lands with mana abilities they control" - the target spell's controller.
TEST(T8_387ActingPlayerReaderDefinedP2, TapAllActsForTheTargetsController)
{
    expectRead(check(card(QStringLiteral("DealDamage | ValidTgts$ Creature | NumDmg$ 1 | SubAbility$ DBTap"),
                          QStringLiteral("SVar:DBTap:DB$ TapAll | ValidCards$ Land | Defined$ TargetedController\n"))));
}

// Mana Web: "tap all lands that player controls" - the controller of the land the trigger saw tapped.
TEST(T8_387ActingPlayerReaderDefinedP2, TapAllActsForTheTriggeredCardController)
{
    expectRead(check(cardWithTrigger(
        QStringLiteral("Mode$ TapsForMana | ValidCard$ Land.OppCtrl | TriggerZones$ Battlefield | Execute$ TrigTapAll"),
        QStringLiteral("SVar:TrigTapAll:DB$ TapAll | ValidCards$ Land | Defined$ TriggeredCardController\n"))));
}

// War's Toll: "tap all lands that player controls" - the opponent who tapped the land.
TEST(T8_387ActingPlayerReaderDefinedP2, TapAllActsForTheTriggeredActivator)
{
    expectRead(check(cardWithTrigger(
        QStringLiteral("Mode$ TapsForMana | ValidCard$ Land | Activator$ Opponent | TriggerZones$ Battlefield | "
                       "Execute$ TrigTapAll"),
        QStringLiteral("SVar:TrigTapAll:DB$ TapAll | ValidCards$ Land | Defined$ TriggeredActivator\n"))));
}

// Sands of Time: "that player simultaneously untaps each tapped ... they control".
TEST(T8_387ActingPlayerReaderDefinedP2, UntapAllActsForTheTriggeredPlayer)
{
    expectRead(check(cardWithTrigger(
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | "
                       "Execute$ TrigSands"),
        QStringLiteral("SVar:TrigSands:DB$ UntapAll | Defined$ TriggeredPlayer | ValidCards$ "
                       "Artifact.tapped,Creature.tapped,Land.tapped | RememberUntapped$ True\n"))));
}

// Curse of Bounty: "untap all nonland permanents you control".
TEST(T8_387ActingPlayerReaderDefinedP2, UntapAllActsForYou)
{
    expectRead(check(card(QStringLiteral("UntapAll | Defined$ You | ValidCards$ Permanent.nonLand"))));
}

// Curse of Bounty: "each opponent attacking that player untaps all nonland permanents they control" - a
// compound player form (opponents controlling a creature that attacks the enchanted player).
TEST(T8_387ActingPlayerReaderDefinedP2, UntapAllActsForEachOpponentAttackingTheEnchantedPlayer)
{
    expectRead(check(cardWithTrigger(
        QStringLiteral("Mode$ AttackersDeclared | AttackedTarget$ Player.EnchantedBy | TriggerZones$ Battlefield | "
                       "Execute$ TrigUntap"),
        QStringLiteral("SVar:TrigUntap:DB$ UntapAll | Defined$ "
                       "Player.Opponent+controlsCreature.attacking Player.EnchantedBy | ValidCards$ "
                       "Permanent.nonLand\n"))));
}

// Reins of Power: "untap all creatures you control and all creatures target opponent controls".
TEST(T8_387ActingPlayerReaderDefinedP2, UntapAllActsForTheTargetAndYou)
{
    expectRead(
        check(card(QStringLiteral("UntapAll | ValidTgts$ Opponent | Defined$ TargetedAndYou | ValidCards$ Creature"))));
}

// Sleep: "those creatures don't untap ..." - the pump acts on the player the earlier tap targeted.
TEST(T8_387ActingPlayerReaderDefinedP2, PumpAllActsForTheEarlierLinksTarget)
{
    expectRead(check(card(
        QStringLiteral("TapAll | ValidTgts$ Player | ValidCards$ Creature | SubAbility$ DBPumpAll"),
        QStringLiteral("SVar:DBPumpAll:DB$ PumpAll | Defined$ Targeted | ValidCards$ Creature | "
                       "KW$ HIDDEN This card doesn't untap during your next untap step. | Duration$ Permanent\n"))));
}

// Concussive Bolt: "target creature's controller ... creatures they control get +2/+0" - the pump arm cannot
// read a Defined player yet (pump_arm.cpp is owned by another slice), so this form stays manual.
TEST(T8_387ActingPlayerReaderDefinedP2, PumpAllForTheTargetsControllerStaysManual)
{
    expectRefused(check(card(QStringLiteral("DealDamage | ValidTgts$ Creature | NumDmg$ 4 | SubAbility$ DBPump"),
                             QStringLiteral("SVar:DBPump:DB$ PumpAll | Defined$ TargetedOrController | ValidCards$ "
                                            "Creature | NumAtt$ +2\n"))),
                  "param:PumpAll.Defined");
}

// Thieving Amalgam: "you manifest the top card of that player's library" - the top of a triggered player's
// library, written as a card selector around the player.
TEST(T8_387ActingPlayerReaderDefinedP2, ManifestTakesTheTopCardOfTheTriggeredPlayersLibrary)
{
    expectRead(check(cardWithTrigger(
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Opponent | TriggerZones$ Battlefield | "
                       "Execute$ TrigManifest"),
        QStringLiteral("SVar:TrigManifest:DB$ Manifest | Amount$ 1 | Defined$ ValidLibrary "
                       "Card.TopLibrary+ControlledBy TriggeredPlayer\n"))));
}

// Orochi Soul-Reaver: "manifest the top card of that player's library" - the damaged player.
TEST(T8_387ActingPlayerReaderDefinedP2, ManifestTakesTheTopCardOfTheTriggeredTargetsLibrary)
{
    expectRead(check(
        cardWithTrigger(QStringLiteral("Mode$ DamageDoneOnce | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | "
                                       "CombatDamage$ True | TriggerZones$ Battlefield | Execute$ TrigManifest"),
                        QStringLiteral("SVar:TrigManifest:DB$ Manifest | Amount$ 1 | Defined$ ValidLibrary "
                                       "Card.TopLibrary+ControlledBy TriggeredTarget\n"))));
}

// Etrata, Deadly Fugitive: "cloak the top card of that player's library" - the player the damage went to.
TEST(T8_387ActingPlayerReaderDefinedP2, CloakTakesTheTopCardOfTheTriggeredTargetsLibrary)
{
    expectRead(check(
        cardWithTrigger(QStringLiteral("Mode$ DamageDone | ValidSource$ Assassin.YouCtrl | ValidTarget$ Opponent | "
                                       "CombatDamage$ True | TriggerZones$ Battlefield | Execute$ TrigCloak"),
                        QStringLiteral("SVar:TrigCloak:DB$ Cloak | Defined$ ValidLibrary Card.TopLibrary+OwnedBy "
                                       "TriggeredTarget\n"))));
}

// Phyrexian Portal: "target opponent looks at the top ten cards of your library" - Defined$ You names the
// library looked at, the target is who looks.
TEST(T8_387ActingPlayerReaderDefinedP2, PeekAndRevealReadsYourLibraryBesideItsTarget)
{
    expectRead(check(card(QStringLiteral("PeekAndReveal | Cost$ 3 | ValidTgts$ Opponent | Defined$ You | "
                                         "PeekAmount$ 10 | RememberPeeked$ True | NoPeek$ True | "
                                         "NoReveal$ True"))));
}

// Keen Duelist: "you and target opponent each reveal the top card of your library" - the target and the caster.
TEST(T8_387ActingPlayerReaderDefinedP2, PeekAndRevealReadsTheTargetAndYou)
{
    expectRead(check(cardWithTrigger(
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | "
                       "Execute$ TrigReveal"),
        QStringLiteral("SVar:TrigReveal:DB$ PeekAndReveal | NoPeek$ True | ValidTgts$ Opponent | Defined$ "
                       "TargetedAndYou | RememberRevealed$ True\n"))));
}

// Chaos Dragon: "each player rolls a d20" - the dice resolver only rolls for the caster and has no
// RememberHighestPlayer yet, so this form stays manual (carried to the next part).
TEST(T8_387ActingPlayerReaderDefinedP2, RollDiceForEachPlayerStaysManual)
{
    expectRefused(check(cardWithTrigger(QStringLiteral("Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | "
                                                       "TriggerZones$ Battlefield | Execute$ TrigRoll"),
                                        QStringLiteral("SVar:TrigRoll:DB$ RollDice | Defined$ Player | Sides$ 20 | "
                                                       "RememberHighestPlayer$ True\n"))),
                  "param:RollDice.Defined");
}
