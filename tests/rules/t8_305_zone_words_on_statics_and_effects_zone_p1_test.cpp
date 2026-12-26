// t8-305 (part 1): zone words on ChangeZone effects. A link names the zones its card may come from or go to;
// these pin which origin/destination lists the shared reader accepts, and which shapes stay manual.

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

// ---------------------------------------------------------------- Destination$ Graveyard

TEST(T8_305ZoneWordsP1, HandPickToGraveyardIsRead)
{
    // Song of Seasons: seek three lands, put one onto the battlefield and one into the graveyard.
    const QStringList reasons =
        reasonsOf("DB$ ChangeZone | Origin$ Hand | Destination$ Graveyard | ChangeType$ Land.IsRemembered | "
                  "ChangeNum$ 1 | Mandatory$ True | SelectPrompt$ Select a card to put onto the graveyard");
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

// ---------------------------------------------------------------- Origin$ All

TEST(T8_305ZoneWordsP1, TriggeredCardReturnsFromAnyZone)
{
    // Edea, Possessed Sorceress: the creature dies and comes back from wherever the trigger left it.
    const QString script = QStringLiteral(
        "Name:Test Edea\nManaCost:2\nTypes:Legendary Creature Human Warlock\nPT:2/5\n"
        "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | TriggerZones$ Battlefield | "
        "ValidCard$ Creature.YouDontOwn+YouCtrl | Execute$ TrigReturn\n"
        "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ All | Destination$ Battlefield | "
        "SubAbility$ TrigDraw\n"
        "SVar:TrigDraw:DB$ Draw\n");
    const QStringList reasons = faceReasons(script);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

TEST(T8_305ZoneWordsP1, ImprintedCardReturnsFromAnyZone)
{
    // Siren's Ruse: the exiled creature is imprinted, then returned from wherever it is.
    const QString script = QStringLiteral(
        "Name:Test Sirens Ruse\nManaCost:1 U\nTypes:Instant\n"
        "A:SP$ ChangeZone | ValidTgts$ Creature.YouCtrl | Origin$ Battlefield | Destination$ Exile | RememberLKI$ True "
        "| Imprint$ True | SubAbility$ DBReturn\n"
        "SVar:DBReturn:DB$ ChangeZone | Defined$ Imprinted | Origin$ All | Destination$ Battlefield\n");
    const QStringList reasons = faceReasons(script);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

// ---------------------------------------------------------------- LibraryPosition

TEST(T8_305ZoneWordsP1, TargetedSpellOrPermanentGoesSecondFromTop)
{
    // Commit: target spell or nonland permanent into its owner's library second from the top.
    const QStringList reasons =
        reasonsOf("SP$ ChangeZone | TgtZone$ Stack,Battlefield | Origin$ Battlefield,Stack | Destination$ Library | "
                  "ValidTgts$ Permanent.nonLand,Card.inZoneStack | LibraryPosition$ 1");
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

// ---------------------------------------------------------------- Still manual
// Each pins the exact reason a card below still raises.

TEST(T8_305ZoneWordsP1, HandToSideboardExchangeStaysManual)
{
    // Wizened Arbiter: a card from the hand is put into the sideboard. Missing: the sideboard as a pick destination.
    const QStringList reasons =
        reasonsOf("DB$ ChangeZone | Origin$ Hand | Destination$ Sideboard | ChangeType$ Card.YouOwn | "
                  "Mandatory$ True | ChangeNum$ 1 | NoReveal$ True | RememberChanged$ True");
    EXPECT_TRUE(has(reasons, "zone:ChangeZone.Destination.Sideboard")) << joined(reasons);
}

TEST(T8_305ZoneWordsP1, WishFromSideboardOrExileIsRead)
{
    // Coax from the Blind Eternities: an Eldrazi from outside the game or exile into the hand. T8-952: the pick across
    // the sideboard and exile is read; a move option the server does not read for it stays manual.
    const QStringList reasons =
        reasonsOf("SP$ ChangeZone | Origin$ Sideboard,Exile | Destination$ Hand | ChangeType$ Card.Eldrazi+YouOwn | "
                  "ChangeNum$ 1 | Hidden$ True | Reveal$ True");
    EXPECT_FALSE(has(reasons, "zone:ChangeZone.Origin.Sideboard")) << joined(reasons);
    const QStringList tapped =
        reasonsOf("SP$ ChangeZone | Origin$ Sideboard,Exile | Destination$ Hand | ChangeType$ Card.Eldrazi+YouOwn | "
                  "ChangeNum$ 1 | Hidden$ True | Reveal$ True | Shuffle$ True");
    EXPECT_TRUE(has(tapped, "zone:ChangeZone.Origin.Sideboard")) << joined(tapped);
}

TEST(T8_305ZoneWordsP1, NotedNameSearchInHandStaysManual)
{
    // Aether Searcher: search the hand for the card whose name was noted while drafting. Missing: searching for a
    // noted name, and a hand pick whose destination is the hand.
    const QStringList reasons =
        reasonsOf("DB$ ChangeZone | Origin$ Hand | Destination$ Hand | ChangeType$ Card.NotedNameAetherSearcher | "
                  "ChangeNum$ 1 | RememberChanged$ True");
    EXPECT_TRUE(has(reasons, "zone:ChangeZone.Destination.Hand")) << joined(reasons);
}

TEST(T8_305ZoneWordsP1, ARememberedBottomOfLibraryCardStaysManual)
{
    // Grenzo, Dungeon Warden: the bottom card of the library is put into the graveyard. The move is read
    // since #3789; remembering the card for a later link is not.
    const QStringList reasons = reasonsOf("AB$ ChangeZone | Cost$ 2 | Defined$ BottomOfLibrary | Origin$ Library | "
                                          "Destination$ Graveyard | RememberChanged$ True");
    EXPECT_TRUE(has(reasons, "param:ChangeZone.RememberChanged")) << joined(reasons);
}
