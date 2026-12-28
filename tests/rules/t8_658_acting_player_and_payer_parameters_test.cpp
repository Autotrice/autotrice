// t8-658: acting player and payer parameters. Scripts are copies of card shapes; checks go through checkSupport only.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *text)
{
    QStringList all;
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    for (const AbilitySupport &a : s.abilities) {
        all += a.reasons;
    }
    return all;
}
} // namespace

TEST(ActingPlayerPayer, TapAllByTheLinksControllerIsRead)
{
    // Power Sink: the controller of the link taps the lands of the named player.
    const QStringList r =
        reasonsOf("Name:T\nManaCost:X U\nTypes:Instant\n"
                  "A:SP$ Counter | UnlessCost$ X | TargetType$ Spell | ValidTgts$ Card | SubAbility$ TapLands | "
                  "UnlessResolveSubs$ WhenNotPaid\n"
                  "SVar:TapLands:DB$ TapAll | ValidCards$ Land.hasManaAbility | Defined$ TargetedController | "
                  "TapperController$ True | SubAbility$ ManaLose\n"
                  "SVar:ManaLose:DB$ DrainMana | Defined$ TargetedController\n"
                  "SVar:X:Count$xPaid\n");
    EXPECT_EQ(r, QStringList{}) << r.join(";").toStdString();
}

TEST(ActingPlayerPayer, TapAllInATriggerByTheLinksControllerIsRead)
{
    const QStringList r = reasonsOf(
        "Name:T\nManaCost:4\nTypes:Artifact\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigSands\n"
        "SVar:TrigSands:DB$ UntapAll | Defined$ TriggeredPlayer | ValidCards$ Artifact.tapped | "
        "RememberUntapped$ True | SubAbility$ DBTap\n"
        "SVar:DBTap:DB$ TapAll | Defined$ TriggeredPlayer | ValidCards$ Artifact.untapped+!IsRemembered | "
        "TapperController$ True | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_EQ(r, QStringList{}) << r.join(";").toStdString();
}

TEST(ActingPlayerPayer, TapperControllerOtherThanTrueStaysManual)
{
    const QStringList r = reasonsOf("Name:T\nManaCost:2\nTypes:Sorcery\n"
                                    "A:SP$ TapAll | ValidCards$ Creature | TapperController$ False\n");
    EXPECT_TRUE(r.contains(QStringLiteral("param:TapAll.TapperController"))) << r.join(";").toStdString();
}

TEST(ActingPlayerPayer, PutCounterPlacedByTheIterationPlayerIsRead)
{
    // Oversimplify
    const QStringList r = reasonsOf(
        "Name:T\nManaCost:3 G U\nTypes:Sorcery\n"
        "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | RememberLKI$ True | "
        "SubAbility$ DBRepeatEach\n"
        "SVar:DBRepeatEach:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBToken | SubAbility$ DBCleanup\n"
        "SVar:DBToken:DB$ Token | TokenScript$ gu_0_0_fractal | TokenOwner$ Player.IsRemembered | ImprintTokens$ "
        "True | SubAbility$ DBPutCounter\n"
        "SVar:DBPutCounter:DB$ PutCounter | Defined$ Imprinted | CounterType$ P1P1 | CounterNum$ X | Placer$ "
        "Player.IsRemembered | SubAbility$ DBCleanImprinted\n"
        "SVar:DBCleanImprinted:DB$ Cleanup | ClearImprinted$ True\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:X:RememberedLKI$Valid Card.RememberedPlayerCtrl$CardPower\n");
    EXPECT_EQ(r, QStringList{}) << r.join(";").toStdString();
}

TEST(ActingPlayerPayer, PromiseOfLoyaltyShape)
{
    const QStringList r = reasonsOf(
        "Name:T\nManaCost:4 W\nTypes:Sorcery\n"
        "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBPutCounter | SubAbility$ DBCleanup\n"
        "SVar:DBPutCounter:DB$ PutCounter | Choices$ Creature.ControlledBy Player.IsRemembered | ChoiceTitle$ Choose a "
        "creature you control | Chooser$ Player.IsRemembered | Placer$ Player.IsRemembered | CounterType$ VOW | "
        "CounterNum$ 1 | RememberCards$ True | SubAbility$ SacAllOthers\n"
        "SVar:SacAllOthers:DB$ SacrificeAll | ValidCards$ Creature.!IsRemembered+ControlledBy Player.IsRemembered\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_EQ(r, QStringList{}) << r.join(";").toStdString();
}

TEST(ActingPlayerPayer, RaidingPartyShape)
{
    const QStringList r = reasonsOf(
        "Name:T\nManaCost:2 R\nTypes:Enchantment\n"
        "A:AB$ RepeatEach | Cost$ Sac<1/Orc> | RepeatPlayers$ Player | RepeatSubAbility$ DBTap | SubAbility$ "
        "DBCleanup\n"
        "SVar:DBTap:DB$ Tap | CardChoices$ Creature.untapped+White+RememberedPlayerCtrl | Tapper$ RememberedPlayer | "
        "AnyNumber$ True | ChoiceAmount$ Count$Valid Creature.untapped+White+RememberedPlayerCtrl | RememberTapped$ "
        "True\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_EQ(r, QStringList{}) << r.join(";").toStdString();
}

TEST(ActingPlayerPayer, HovershipShape)
{
    const QStringList r = reasonsOf(
        "Name:T\nManaCost:1 W W\nTypes:Artifact Vehicle\nPT:2/2\nK:Flying\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
        "TrigChangeZone\n"
        "SVar:TrigChangeZone:DB$ ChangeZone | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ Creature.toughnessLE5 | "
        "Origin$ Battlefield | Destination$ Exile | RememberChanged$ True\n"
        "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigDread\n"
        "SVar:TrigDread:DB$ ManifestDread | DefinedPlayer$ RememberedOwner | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_EQ(r, QStringList{}) << r.join(";").toStdString();
}

TEST(ActingPlayerPayer, TapperNamingAnotherPlayerStaysManual)
{
    const QStringList tap =
        reasonsOf("Name:T\nManaCost:2 R\nTypes:Enchantment\n"
                  "A:AB$ Tap | Cost$ T | CardChoices$ Creature.untapped | Tapper$ Opponent | AnyNumber$ True\n");
    EXPECT_TRUE(tap.contains(QStringLiteral("param:Tap.Tapper"))) << tap.join(";").toStdString();
}
