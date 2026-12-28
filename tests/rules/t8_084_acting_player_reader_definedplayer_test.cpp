// t8-084: ChangeZone's acting-player word. `DefinedPlayer$ Targeted` beside a `Chooser$` only names the library's
// owner (the player the link targets); the caster's own search of a targeted library may remember what it found; and
// `Chooser$ Targeted` on a hand pick names the same player as `DefinedPlayer$ Targeted`, so its imprint is kept.
// Scripts are made-up cards.

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const char *ability, const char *types = "Sorcery")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:%1\nA:%2\n")
                             .arg(QString::fromLatin1(types), QString::fromLatin1(ability));
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString reasons(const char *ability)
{
    const FaceSupport s = check(ability);
    return s.abilities.isEmpty() ? QStringLiteral("none") : s.abilities[0].reasons.join(QLatin1Char(','));
}

bool supported(const char *ability)
{
    const FaceSupport s = check(ability);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(T8084ActingPlayerReaderDefinedPlayer, TargetedOwnerBesideCasterChooserSearchesTheTargetsLibrary)
{
    // Earwig Squad: "search target opponent's library for three cards and exile them".
    EXPECT_TRUE(supported("SP$ ChangeZone | ValidTgts$ Opponent | DefinedPlayer$ Targeted | Chooser$ You | "
                          "ChangeType$ Card | ChangeNum$ 3 | Mandatory$ True | Origin$ Library | Destination$ Exile"))
        << reasons("SP$ ChangeZone | ValidTgts$ Opponent | DefinedPlayer$ Targeted | Chooser$ You | ChangeType$ Card "
                   "| ChangeNum$ 3 | Mandatory$ True | Origin$ Library | Destination$ Exile")
               .toStdString();
    EXPECT_TRUE(supported("SP$ ChangeZone | ValidTgts$ Opponent | DefinedPlayer$ TargetedPlayer | Chooser$ You | "
                          "ChangeType$ Card | ChangeNum$ 1 | Origin$ Library | Destination$ Exile"));
}

TEST(T8084ActingPlayerReaderDefinedPlayer, CasterSearchRemembersWhatItFound)
{
    // Grinning Totem / Praetor's Grasp: the caster searches the target's library and exiles a card, remembered.
    EXPECT_TRUE(
        supported("SP$ ChangeZone | ValidTgts$ Opponent | Chooser$ You | Origin$ Library | Destination$ Exile | "
                  "ChangeType$ Card | ChangeNum$ 1 | RememberChanged$ True"));
    EXPECT_TRUE(supported("SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Library | Destination$ Exile | "
                          "ChangeType$ Card | ChangeNum$ 1 | ExileFaceDown$ True | RememberChanged$ True"));
}

TEST(T8084ActingPlayerReaderDefinedPlayer, TargetsOwnPickIsStillNotRemembered)
{
    // The target's own pick from their library stays manual (their choice is not the caster's to remember), as does
    // a remembered pick that must forget the others or is put back in order.
    EXPECT_FALSE(supported("SP$ ChangeZone | ValidTgts$ Opponent | Chooser$ Targeted | Origin$ Library | "
                           "Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | RememberChanged$ True"));
    EXPECT_FALSE(supported("SP$ ChangeZone | ValidTgts$ Opponent | Chooser$ You | Origin$ Library | "
                           "Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | RememberChanged$ True | "
                           "ForgetOtherRemembered$ True"));
}

TEST(T8084ActingPlayerReaderDefinedPlayer, ChooserTargetedHandPickIsImprinted)
{
    // Parallax Nexus: "target opponent exiles a card from their hand", kept on the source.
    EXPECT_TRUE(supported("SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | Destination$ Exile | "
                          "ChangeType$ Card | ChangeNum$ 1 | Imprint$ True | Chooser$ Targeted | Mandatory$ True | "
                          "Hidden$ True"))
        << reasons("SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                   "ChangeNum$ 1 | Imprint$ True | Chooser$ Targeted | Mandatory$ True | Hidden$ True")
               .toStdString();
}

TEST(T8084ActingPlayerReaderDefinedPlayer, OtherChoosersStayManualWithImprint)
{
    // Chooser$ You on a targeted player's hand with no DefinedPlayer$ is the caster looking at the hand: not read.
    EXPECT_FALSE(supported("SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | Destination$ Exile | "
                           "ChangeType$ Card | ChangeNum$ 1 | Imprint$ True | Chooser$ Opponent | Mandatory$ True"));
}

namespace
{
QString cardReasons(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all += a.reasons;
    }
    return all.join(QLatin1Char(','));
}
} // namespace

TEST(T8084ActingPlayerReaderDefinedPlayer, CloakByTheRememberedPermanentsController)
{
    // Unexplained Absence: each exiled permanent's controller cloaks the top card of their library.
    EXPECT_EQ(cardReasons("Name:T\nManaCost:1\nTypes:Instant\nA:SP$ ChangeZone | Origin$ Battlefield | Destination$ "
                          "Exile | ValidTgts$ Permanent.nonLand | TargetMin$ 0 | TargetMax$ OneEach | "
                          "TargetsForEachPlayer$ True | RememberLKI$ True | SubAbility$ CloakEach\nSVar:CloakEach:DB$ "
                          "Cloak | Amount$ 1 | Defined$ TopOfLibrary | DefinedPlayer$ RememberedController | "
                          "SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:OneEach:"
                          "PlayerCountPlayers$Amount\n")
                  .toStdString(),
              "");
    // With nothing remembered earlier in the chain there is nobody to name.
    EXPECT_NE(cardReasons("Name:T\nManaCost:1\nTypes:Instant\nA:SP$ Cloak | Amount$ 1 | DefinedPlayer$ "
                          "RememberedController\n")
                  .toStdString(),
              "");
}

TEST(T8084ActingPlayerReaderDefinedPlayer, ChangeZoneAllDefinedPlayerRestatingDefined)
{
    // Teferi's Puzzle Box: `DefinedPlayer$` repeats the `Defined$` player whose hand goes to the library.
    EXPECT_EQ(cardReasons("Name:T\nManaCost:1\nTypes:Artifact\nT:Mode$ Phase | Phase$ Draw | ValidPlayer$ Player | "
                          "TriggerZones$ Battlefield | Execute$ TrigChangeAll | TriggerDescription$ x\nSVar:"
                          "TrigChangeAll:DB$ ChangeZoneAll | DefinedPlayer$ TriggeredPlayer | Defined$ "
                          "TriggeredPlayer | Origin$ Hand | Destination$ Library | LibraryPosition$ -1 | "
                          "RememberChanged$ True | ForgetOtherRemembered$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ "
                          "Draw | NumCards$ X | Defined$ TriggeredPlayer | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ "
                          "Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\n")
                  .toStdString(),
              "");
    // A DefinedPlayer$ that differs from Defined$ stays refused.
    EXPECT_FALSE(supported("SP$ ChangeZoneAll | DefinedPlayer$ Opponent | Defined$ You | Origin$ Hand | "
                           "Destination$ Library"));
}
