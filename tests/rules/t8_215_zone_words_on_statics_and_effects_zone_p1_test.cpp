// t8-215 (part 1): zone words on ChangeZone effects. A move names the zones its card may come from; this reads the
// defined-card origin lists the server can find the card in, and pins the shapes that stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const char *line, const QMap<QString, QString> *svars = nullptr)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, svars);
}

/// Every reason a whole face raises: its static/replacement vetoes and each ability's own.
QStringList faceReasons(const QString &script)
{
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}

} // namespace

// ---------------------------------------------------------------- Origin$ Exile

TEST(T8_215ZoneWordsP1, TriggerCardLeavesExileIntoLibrary)
{
    // Malfegor Avatar: the unearthed creature was exiled, and the trigger shuffles that card into its owner's library.
    const QString script = QStringLiteral(
        "Name:Test Malfegor\nManaCost:1\nTypes:Creature\n"
        "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield | Destination$ Exile | Execute$ TrigMove\n"
        "SVar:TrigMove:DB$ ChangeZone | Origin$ Exile | Destination$ Library | Defined$ TriggeredCardLKICopy | "
        "Shuffle$ True\n");
    const QStringList reasons = faceReasons(script);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

// ---------------------------------------------------------------- Origin$ Graveyard

TEST(T8_215ZoneWordsP1, TriggerNewCardLeavesGraveyardOrExile)
{
    // Ashnod's Intervention: the card dies or is exiled from the battlefield, so it is in either zone.
    const QString script =
        QStringLiteral("Name:Test Ashnod\nManaCost:1\nTypes:Instant\n"
                       "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield | Destination$ Graveyard | "
                       "Execute$ TrigReturn\n"
                       "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard,Exile | "
                       "Destination$ Hand\n");
    const QStringList reasons = faceReasons(script);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

// ---------------------------------------------------------------- Origin$ Hand

TEST(T8_215ZoneWordsP1, ChosenCardLeavesHand)
{
    // Specter's Shriek: the nonland card chosen from the revealed hand is exiled.
    const QStringList reasons =
        reasonsOf("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Defined$ ChosenCard | Mandatory$ True");
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

TEST(T8_215ZoneWordsP1, RememberedCardLeavesGraveyardOrHand)
{
    // Dreams of Steel and Oil: one card chosen from a hand and one from a graveyard are exiled together.
    const QStringList reasons =
        reasonsOf("DB$ ChangeZone | Defined$ RememberedCard | Origin$ Graveyard,Hand | Destination$ Exile");
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

// ---------------------------------------------------------------- Origin$ Library

TEST(T8_215ZoneWordsP1, RememberedCardLeavesLibrary)
{
    // Protection Racket: the revealed top card goes to the hand when the opponent doesn't pay.
    const QStringList reasons = reasonsOf("DB$ ChangeZone | Defined$ Remembered | Origin$ Library | "
                                          "Destination$ Hand | ForgetChanged$ True");
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

// ---------------------------------------------------------------- Still manual
// Each pins the exact reason a card below still raises. The PR names what is missing for each.

TEST(T8_215ZoneWordsP1, RememberedExiledWithSourceFromExileStaysManual)
{
    // Wormfang Crab: the return reads `Remembered.ExiledWithSource`, a Remembered selector the resolver does not
    // know, so it can't find the card. Missing: the exiled-with record read for that selector.
    const QStringList reasons =
        reasonsOf("DB$ ChangeZone | Defined$ Remembered.ExiledWithSource | Origin$ Exile | Destination$ Battlefield");
    EXPECT_TRUE(has(reasons, "zone:ChangeZone.Origin.Exile")) << joined(reasons);
}

TEST(T8_215ZoneWordsP1, ImprintedPickFromGraveyardOrExileStaysManual)
{
    // Blanchwood Prowler / Fallaji Archaeologist: the milled cards are imprinted and one comes back, but the two-zone
    // pick only reads an all-`IsRemembered` type. Missing: a pick filtered by `IsImprinted`.
    const QStringList reasons =
        reasonsOf("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand | "
                  "ChangeType$ Land.YouOwn+IsImprinted | RememberChanged$ True | Hidden$ True | Optional$ True");
    EXPECT_TRUE(has(reasons, "zone:ChangeZone.Origin.Graveyard")) << joined(reasons);
    EXPECT_TRUE(has(reasons, "zone:ChangeZone.Origin.Exile")) << joined(reasons);
}

TEST(T8_215ZoneWordsP1, TargetedStackBattlefieldOrGraveyardCardStaysManual)
{
    // Endless Detour: a targeted spell, permanent or graveyard card is put into its owner's library. The server picks
    // the move by the first origin (battlefield), so a graveyard card would be planned as a battlefield one. Missing:
    // a per-card origin for the targeted move.
    const QStringList reasons =
        reasonsOf("SP$ ChangeZone | ValidTgts$ Card.inZoneStack,Permanent.nonLand,Card.inZoneGraveyard | "
                  "TgtZone$ Battlefield,Stack,Graveyard | Origin$ Battlefield,Stack,Graveyard | Destination$ Library | "
                  "AlternativeDecider$ TargetedOwner | DestinationAlternative$ Library | "
                  "LibraryPositionAlternative$ -1");
    EXPECT_TRUE(has(reasons, "zone:ChangeZone.Origin.Graveyard")) << joined(reasons);
}

TEST(T8_215ZoneWordsP1, CommandZoneExileStaysManual)
{
    // An Effect's own end-of-life exile (`Advanced Floral Invocations` and 8 more). Missing: the ChangeZone handler
    // does not move a card out of the command zone to exile; only `Defined$ Self` onto the battlefield is read.
    const QStringList reasons = reasonsOf("DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile");
    EXPECT_TRUE(has(reasons, "zone:ChangeZone.Origin.Command")) << joined(reasons);
}

TEST(T8_215ZoneWordsP1, ChangeZoneAllExchangeIsAutomated)
{
    // Mordenkainen's ultimate: hand to library, library to hand, then shuffle. The library-to-hand move takes the
    // cards that were already there while planning, and the later shuffle makes the order the first move left
    // irrelevant (t8-518: shuffleChainSafe reads that exchange).
    const QMap<QString, QString> svars{
        {QStringLiteral("DBChangeZoneAll"),
         QStringLiteral("DB$ ChangeZoneAll | ChangeType$ Card.YouCtrl+!IsRemembered | Origin$ Library | "
                        "Destination$ Hand | SubAbility$ DBShuffle")},
        {QStringLiteral("DBShuffle"), QStringLiteral("DB$ Shuffle | Defined$ You")}};
    const QStringList reasons =
        reasonsOf("AB$ ChangeZoneAll | ChangeType$ Card.YouCtrl | Origin$ Hand | Destination$ Library | "
                  "RememberChanged$ True | SubAbility$ DBChangeZoneAll",
                  &svars);
    EXPECT_FALSE(has(reasons, "zone:ChangeZoneAll.Destination.Library")) << joined(reasons);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}
