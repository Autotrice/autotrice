// t8-085: the acting-player reader for Chooser values. Player-valued keys go through PlayerSpec, so a form that
// names one player is read once instead of per effect. `Opponent` is one player at the table: the only opponent, or
// the one the caster picks (the server asks, as ChangeZone's library search already does). These scripts are made-up
// cards in Forge's syntax, copied from the shape the example cards use; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList faceReasons(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons;
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

} // namespace

// The shared reader: one player is any PlayerSpec form that names one (a property form included), while a set of
// players or a form the parser does not know cannot answer as one. `Opponent` is one at a table: the server asks
// which one when there are several.
TEST(T8085ActingPlayerReaderChooser, OnePlayerFormsAreReadAndSetsAreNot)
{
    EXPECT_TRUE(chooserNamesOnePlayer(QStringLiteral("You")));
    EXPECT_TRUE(chooserNamesOnePlayer(QStringLiteral("Opponent")));
    EXPECT_TRUE(chooserNamesOnePlayer(QStringLiteral("Player.Opponent")));
    EXPECT_TRUE(chooserNamesOnePlayer(QStringLiteral("Player.Chosen")));
    EXPECT_TRUE(chooserNamesOnePlayer(QStringLiteral("ChosenPlayer")));
    EXPECT_TRUE(chooserNamesOnePlayer(QStringLiteral("ImprintedOwner")));
    EXPECT_TRUE(chooserNamesOnePlayer(QStringLiteral("TriggeredSourceController")));
    EXPECT_TRUE(chooserNamesOnePlayer(QStringLiteral("TriggeredDefendingPlayer")));
    EXPECT_TRUE(chooserNamesOnePlayer(QStringLiteral("Remembered")));
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Remembered")).kind, PlayerSpec::Kind::RememberedPlayers);
    EXPECT_FALSE(chooserNamesOnePlayer(QStringLiteral("Player")));
    EXPECT_FALSE(chooserNamesOnePlayer(QStringLiteral("Opponents")));
    EXPECT_FALSE(chooserNamesOnePlayer(QStringLiteral("Each")));
    EXPECT_FALSE(chooserNamesOnePlayer(QStringLiteral("NotAForm")));
    EXPECT_FALSE(chooserNamesOnePlayer(QString()));
}

// Attach: the chooser picks the host. Kudzu's TriggeredCardController and an opponent (asked when several) are read
// through the shared reader; a set of players can't answer as one.
TEST(T8085ActingPlayerReaderChooser, AttachReadsOneChooser)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("A:SP$ Attach | Object$ Self | Choices$ Creature | Chooser$ Opponent\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("attach:chooser"))) << joined(reasons).toStdString();
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Opponent")).kind, PlayerSpec::Kind::Opponents);
}

// ChangeZone from exile: Invasion of Alara's "put one of them into your hand": the caster chooses which exiled card.
TEST(T8085ActingPlayerReaderChooser, ChangeZoneExilePickWithTheCasterAsChooser)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("A:SP$ ChangeZone | ChangeType$ Card.IsImprinted | Mandatory$ True | Hidden$ True | "
                                   "Chooser$ You | ChangeNum$ 1 | Origin$ Exile | Destination$ Hand\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:ChangeZone.Chooser"))) << joined(reasons).toStdString();
}

// ChangeZone out of another player's library: Mimeofacture's "search that player's library ... under your control":
// the targeted permanent's controller owns the library and the caster picks from it.
TEST(T8085ActingPlayerReaderChooser, ChangeZoneSearchesAnotherPlayersLibrary)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Permanent.OppCtrl | SubAbility$ DBChangeZone\n"
                                   "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                                   "DefinedPlayer$ TargetedController | Chooser$ You | ChangeType$ Targeted.sameName | "
                                   "ChangeNum$ 1 | GainControl$ True | Shuffle$ True\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:ChangeZone.Chooser"))) << joined(reasons).toStdString();
}

// PutCounter: Eye of Doom's "each player chooses a nonland permanent and puts a doom counter on it": inside a
// RepeatEach over players the chooser is the iteration's player, and Choices$ is what they pick from.
TEST(T8085ActingPlayerReaderChooser, PutCounterChoosesTheSubjectFromChoices)
{
    const QStringList direct = faceReasons(
        QStringLiteral("A:SP$ PutCounter | Chooser$ Opponent | Choices$ Permanent.nonLand | CounterType$ DOOM | "
                       "CounterNum$ 1\n"));
    EXPECT_FALSE(direct.contains(QStringLiteral("param:PutCounter.Chooser"))) << joined(direct).toStdString();
    EXPECT_FALSE(direct.contains(QStringLiteral("param:PutCounter.Choices"))) << joined(direct).toStdString();
    const QStringList reasons = faceReasons(
        QStringLiteral("T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                       "Execute$ TrigChoose\n"
                       "SVar:TrigChoose:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBPutCounter\n"
                       "SVar:DBPutCounter:DB$ PutCounter | Chooser$ Remembered | Choices$ Permanent.nonLand | "
                       "CounterType$ DOOM | CounterNum$ 1\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:PutCounter.Chooser"))) << joined(reasons).toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:PutCounter.Choices"))) << joined(reasons).toStdString();
}

// PutCounter with an unless cost: Fraying Line's "that player may pay {2}. If they do, they put a rope counter on a
// creature they control": the chooser is the triggered player and the choices are their creatures.
TEST(T8085ActingPlayerReaderChooser, PutCounterChooserWithAnUnlessCost)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | "
                                   "Execute$ TrigRope\n"
                                   "SVar:TrigRope:DB$ PutCounter | UnlessCost$ 2 | UnlessPayer$ TriggeredPlayer | "
                                   "UnlessSwitched$ True | Chooser$ TriggeredPlayer | Choices$ Creature.ControlledBy "
                                   "TriggeredPlayer | CounterType$ ROPE | UnlessResolveSubs$ WhenNotPaid | "
                                   "SubAbility$ CostNotPaid\n"
                                   "SVar:CostNotPaid:DB$ Cleanup | ClearRemembered$ True\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:PutCounter.Chooser"))) << joined(reasons).toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:PutCounter.Choices"))) << joined(reasons).toStdString();
}
