// Manifest for other players and RememberManifested: Manifest for other players and RememberManifested
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ManifestPlayersSpecTest, OpponentAndPlayerAreSupported)
{
    EXPECT_TRUE(supported("Manifest | DefinedPlayer$ Opponent"));
    EXPECT_TRUE(supported("Manifest | DefinedPlayer$ Player.Opponent"));
    EXPECT_TRUE(supported("Manifest | DefinedPlayer$ Player.Other"));
    EXPECT_TRUE(supported("Manifest | DefinedPlayer$ Player | Amount$ 2"));
    EXPECT_TRUE(supported("ManifestDread | DefinedPlayer$ Opponent"));
    EXPECT_TRUE(supported("ManifestDread | DefinedPlayer$ Player.Opponent"));
    EXPECT_TRUE(supported("ManifestDread | DefinedPlayer$ Player.Other"));
    EXPECT_TRUE(supported("ManifestDread | DefinedPlayer$ Player"));
}

TEST(ManifestPlayersSpecTest, OtherPlayerFormsStayManual)
{
    EXPECT_FALSE(supported("Manifest | DefinedPlayer$ ChosenPlayer"));
    EXPECT_FALSE(supported("Manifest | DefinedPlayer$ TriggeredPlayer"));
    EXPECT_FALSE(supported("Manifest | DefinedPlayer$ Opponent.withMoreLandsThanYou"));
    EXPECT_FALSE(supported("Incubate | Amount$ 2 | DefinedPlayer$ Opponent"));
}

TEST(ManifestPlayersSpecTest, RememberManifestedFeedsALaterLink)
{
    EXPECT_TRUE(supported("Manifest | RememberManifested$ True | SubAbility$ DBPut",
                          "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"));
    EXPECT_TRUE(supported("Manifest | DefinedPlayer$ Opponent | RememberManifested$ True | SubAbility$ DBPut",
                          "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"));
    EXPECT_TRUE(supported("ManifestDread | DefinedPlayer$ Opponent | RememberManifested$ True | SubAbility$ DBPut",
                          "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"));
}

TEST(ManifestPlayersSpecTest, RememberedWithoutManifestProducerIsRefused)
{
    EXPECT_FALSE(supported("Manifest | SubAbility$ DBPut",
                           "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"));
}

TEST(ManifestPlayersSpecTest, IncubateCannotRememberManifested)
{
    EXPECT_FALSE(supported("Incubate | Amount$ 2 | RememberManifested$ True"));
}

TEST(ManifestPlayersSpecTest, DefinedRememberedAfterAProducerIsSupported)
{
    // The cards an earlier link remembered are manifested instead of the top of the library.
    EXPECT_TRUE(supported("Manifest | Amount$ 2 | RememberManifested$ True | SubAbility$ DBMan",
                          "SVar:DBMan:DB$ Manifest | Defined$ Remembered\n"));
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | "
                          "RememberChanged$ True | SubAbility$ DBMan",
                          "SVar:DBMan:DB$ Manifest | Defined$ Remembered | Amount$ 2\n"));
    // Remembering the manifested cards again feeds the links after it.
    EXPECT_TRUE(supported("Manifest | RememberManifested$ True | SubAbility$ DBMan",
                          "SVar:DBMan:DB$ Manifest | Defined$ Remembered | RememberManifested$ True | "
                          "SubAbility$ DBPut\n"
                          "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"));
}

TEST(ManifestPlayersSpecTest, DefinedRememberedWithoutAProducerIsRefused)
{
    EXPECT_FALSE(supported("Manifest | Defined$ Remembered"));
}

TEST(ManifestPlayersSpecTest, OtherDefinedFormsAndShuffleStayManual)
{
    EXPECT_FALSE(supported("Manifest | Defined$ Self"));
    EXPECT_FALSE(supported("Manifest | RememberManifested$ True | SubAbility$ DBMan",
                           "SVar:DBMan:DB$ Manifest | Defined$ Remembered.Creature\n"));
    // #2236 made Shuffle$ True on a remembered pile a no-op (supported); shuffling the library after taking its top
    // card still needs the shuffle-undo slice, and Choices$ is a card pick.
    EXPECT_TRUE(supported("Manifest | RememberManifested$ True | SubAbility$ DBMan",
                          "SVar:DBMan:DB$ Manifest | Defined$ Remembered | Shuffle$ True\n"));
    EXPECT_FALSE(supported("Manifest | Shuffle$ True"));
    EXPECT_FALSE(supported("Manifest | Choices$ Card.Creature"));
    // The caster manifests the one top card of that player's library (#2984); any other amount stays manual.
    EXPECT_TRUE(supported("Manifest | Defined$ ValidLibrary Card.TopLibrary+ControlledBy TriggeredTarget"));
    EXPECT_FALSE(supported("Manifest | Amount$ 2 | Defined$ ValidLibrary Card.TopLibrary+ControlledBy TriggeredTarget"));
}

TEST(ManifestPlayersSpecTest, IncubateReadsOnePlayerAndDreadCannotManifestRemembered)
{
    // #2924: Defined$ names the player who incubates; a word for several players stays manual.
    EXPECT_TRUE(supported("Destroy | ValidTgts$ Creature | SubAbility$ DBInc",
                          "SVar:DBInc:DB$ Incubate | Amount$ 2 | Defined$ TargetedController\n"));
    EXPECT_FALSE(supported("Incubate | Amount$ 2 | Defined$ Player"));
    EXPECT_FALSE(supported("ManifestDread | Defined$ Remembered"));
}
