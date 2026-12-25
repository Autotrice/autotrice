// ZONE-MOVE-OPTIONS: `GainControl$` is carried by the shared ZoneMoveSpec and judged once by the shared
// GainControl reader. Only a move onto the battlefield can change controllers. The caster (`True` / `You`) is
// always read; a targeted or Defined$ card leaving a graveyard also reads the single-player forms the server's
// defined resolver names, because that move is planned through its named-taker path.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;

namespace
{

ZoneMoveSpec specOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return ZoneMoveSpec::parse(CardScript::parse(text).faces[0].abilities[0]);
}

QStringList linkReasons(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkAbilityLink(CardScript::parse(text).faces[0].abilities[0]);
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

} // namespace

TEST(T8ZoneMoveOptionsGainControl, SpecReadsTrue)
{
    const ZoneMoveSpec spec =
        specOf("ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True");
    EXPECT_TRUE(spec.gainControl);
    EXPECT_EQ(spec.gainControlWho, QStringLiteral("True"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsGainControl, SpecCarriesAPlayerWordInsteadOfRefusingIt)
{
    // Plague Reaver: the delayed trigger's remembered player takes the card.
    const ZoneMoveSpec spec = specOf("ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard | "
                                     "Destination$ Battlefield | GainControl$ DelayTriggerRemembered");
    EXPECT_EQ(spec.gainControlWho, QStringLiteral("DelayTriggerRemembered"));
    EXPECT_FALSE(spec.unsupported.contains(QStringLiteral("zone-param:GainControl")))
        << spec.unsupported.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsGainControl, TargetedGraveyardReturnUnderAChosenPlayerIsRead)
{
    // The targeted graveyard return goes through the server's named-taker path.
    const QStringList reasons = linkReasons("ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ "
                                            "Battlefield | GainControl$ ChosenPlayer");
    EXPECT_FALSE(has(reasons, "param:ChangeZone.GainControl")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsGainControl, DefinedGraveyardReturnUnderATargetedPlayerIsRead)
{
    const QStringList reasons = linkReasons("ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ "
                                            "Battlefield | GainControl$ Targeted");
    EXPECT_FALSE(has(reasons, "param:ChangeZone.GainControl")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsGainControl, LibrarySearchUnderTheCasterIsRead)
{
    // Lonis, Cryptozoologist: the chosen card enters the caster's battlefield from a library.
    const QStringList reasons = linkReasons("ChangeZone | Origin$ Library | Destination$ Battlefield | Defined$ "
                                            "ChosenCard | GainControl$ True");
    EXPECT_FALSE(has(reasons, "param:ChangeZone.GainControl")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsGainControl, HandPickUnderATriggeredPlayerStaysManual)
{
    // The hand pick is not planned through the named-taker path: only the caster is read there.
    const QStringList reasons = linkReasons("ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ "
                                            "Creature | Hidden$ True | GainControl$ TriggeredPlayer");
    EXPECT_TRUE(has(reasons, "param:ChangeZone.GainControl")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsGainControl, OffTheBattlefieldStaysManual)
{
    // Only the battlefield can change controllers.
    const QStringList reasons = linkReasons("ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ "
                                            "Hand | GainControl$ True");
    EXPECT_TRUE(has(reasons, "param:ChangeZone.GainControl")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsGainControl, DelayTriggerRememberedIsReadForAGraveyardReturn)
{
    // t8-684, Plague Reaver: the delayed trigger carries the returned card and the player it returns under; the server
    // reads that player from the trigger's remembered objects (zone_handler.cpp `delayedTaker`).
    const QStringList reasons = linkReasons("ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard | "
                                            "Destination$ Battlefield | GainControl$ DelayTriggerRemembered");
    EXPECT_FALSE(has(reasons, "param:ChangeZone.GainControl")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsGainControl, DelayTriggerRememberedFromElsewhereStaysManual)
{
    const QStringList reasons = linkReasons("ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Exile | "
                                            "Destination$ Battlefield | GainControl$ DelayTriggerRemembered");
    EXPECT_TRUE(has(reasons, "param:ChangeZone.GainControl")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsGainControl, DigUntilOntoTheBattlefieldIsRead)
{
    const QStringList reasons =
        linkReasons("DigUntil | Valid$ Land | FoundDestination$ Battlefield | GainControl$ True");
    EXPECT_FALSE(has(reasons, "param:DigUntil.GainControl")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsGainControl, DigUntilOffTheBattlefieldStaysManual)
{
    const QStringList reasons = linkReasons("DigUntil | Valid$ Land | FoundDestination$ Hand | GainControl$ True");
    EXPECT_TRUE(has(reasons, "param:DigUntil.GainControl")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsGainControl, DigGainControlOntoTheBattlefieldIsSupportedElsewhereStaysManual)
{
    // t8-654: the Dig handler puts the picked cards on the caster's battlefield; no other destination is read.
    const QStringList onto =
        linkReasons("Dig | DigNum$ 2 | ChangeNum$ All | DestinationZone$ Battlefield | GainControl$ True");
    EXPECT_FALSE(has(onto, "param:Dig.GainControl")) << onto.join(',').toStdString();
    const QStringList toHand =
        linkReasons("Dig | DigNum$ 2 | ChangeNum$ All | DestinationZone$ Hand | GainControl$ True");
    EXPECT_TRUE(has(toHand, "param:Dig.GainControl")) << toHand.join(',').toStdString();
}
