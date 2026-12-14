// W23-6: RememberDiscardingPlayers, Draw.Remembered, and Destroy.RememberDestroyed
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport faceOf(const char *abilities)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromLatin1(abilities);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *abilities)
{
    const FaceSupport s = faceOf(abilities);
    return !s.abilities.isEmpty() && s.abilities[0].supported;
}

const char *kDiscardDraw =
    "A:SP$ Discard | Defined$ Player | Mode$ TgtChoose | NumCards$ 1 | RememberDiscardingPlayers$ True | "
    "SubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n";
} // namespace

TEST(RememberDiscardDrawSpecTest, RememberDiscardingPlayersThenDrawRememberedIsSupported)
{
    EXPECT_TRUE(supported(kDiscardDraw));
}

TEST(RememberDiscardDrawSpecTest, DrawRememberedWithoutProducerStaysManual)
{
    const FaceSupport s = faceOf("A:SP$ Draw | Defined$ Remembered | NumCards$ 1\n");
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_FALSE(s.abilities[0].supported);
}

TEST(RememberDiscardDrawSpecTest, RememberedCardsAreNoProducerOfRememberedPlayers)
{
    EXPECT_FALSE(supported("A:SP$ Discard | Defined$ Player | Mode$ TgtChoose | NumCards$ 1 | RememberDiscarded$ True | "
                           "SubAbility$ DBDraw\n"
                           "SVar:DBDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"));
}

TEST(RememberDiscardDrawSpecTest, RememberDiscardingPlayersOnlyTrueIsRead)
{
    EXPECT_FALSE(supported("A:SP$ Discard | Defined$ Player | Mode$ TgtChoose | NumCards$ 1 | "
                           "RememberDiscardingPlayers$ Bananas\n"));
    EXPECT_TRUE(supported("A:SP$ Discard | Defined$ Player | Mode$ TgtChoose | NumCards$ 1 | "
                          "RememberDiscardingPlayers$ True\n"));
}

TEST(RememberDiscardDrawSpecTest, RememberedPlayersFormParses)
{
    EXPECT_EQ(PlayerSpec::parse("Remembered").kind, PlayerSpec::Kind::RememberedPlayers);
}

TEST(RememberDiscardDrawSpecTest, DestroyRememberDestroyedIsSupportedOnTargetedAndDefined)
{
    EXPECT_TRUE(supported("A:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ x | RememberDestroyed$ True | "
                          "SubAbility$ DBDraw\n"
                          "SVar:DBDraw:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"));
    EXPECT_TRUE(supported("A:SP$ Destroy | Defined$ Self | RememberDestroyed$ True\n"));
}

TEST(RememberDiscardDrawSpecTest, DestroyRememberDestroyedOnlyTrueIsRead)
{
    EXPECT_FALSE(supported("A:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ x | RememberDestroyed$ Bananas\n"));
}
