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
    EXPECT_FALSE(
        supported("A:SP$ Discard | Defined$ Player | Mode$ TgtChoose | NumCards$ 1 | RememberDiscarded$ True | "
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

// S4c2: Draw RememberDrawn$ followed by a Discard of the drawn cards.
namespace
{
QStringList reasonsOf(const char *abilities)
{
    QStringList all;
    for (const AbilitySupport &ab : faceOf(abilities).abilities) {
        all += ab.reasons;
    }
    return all;
}

const char *kLootDrawn =
    "A:SP$ Draw | NumCards$ 3 | RememberDrawn$ True | SubAbility$ DBDiscard\n"
    "SVar:DBDiscard:DB$ Discard | Defined$ You | Mode$ TgtChoose | DiscardValid$ Card.IsRemembered "
    "| NumCards$ 1 | SubAbility$ DBClean\n"
    "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n";
const char *kDiscardPerDrawn = "A:SP$ Draw | NumCards$ 2 | RememberDrawn$ AllReplaced | SubAbility$ DBDiscard\n"
                               "SVar:DBDiscard:DB$ Discard | Defined$ You | Mode$ TgtChoose | NumCards$ Y | "
                               "SubAbility$ DBClean\n"
                               "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\nSVar:Y:Remembered$Amount\n";
} // namespace

TEST(RememberDiscardDrawSpecTest, DrawThenDiscardOneOfTheDrawnIsSupported)
{
    EXPECT_EQ(reasonsOf(kLootDrawn), QStringList());
}

TEST(RememberDiscardDrawSpecTest, DrawThenDiscardAsManyAsDrawnIsSupported)
{
    EXPECT_EQ(reasonsOf(kDiscardPerDrawn), QStringList());
}

TEST(RememberDiscardDrawSpecTest, IsRememberedDiscardWithoutProducerStaysManual)
{
    EXPECT_FALSE(supported("A:SP$ Discard | Defined$ You | Mode$ TgtChoose | DiscardValid$ Card.IsRemembered | "
                           "NumCards$ 1\n"));
}

TEST(RememberDiscardDrawSpecTest, OtherDiscardModesAfterRememberedDrawStayManual)
{
    // #2470 resolves a Defined discard of exactly the remembered drawn cards (Fa'adiyah Seer); with a count it stays
    // manual.
    EXPECT_TRUE(supported("A:SP$ Draw | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBD\n"
                          "SVar:DBD:DB$ Discard | Defined$ You | Mode$ Defined | DefinedCards$ Remembered\n"));
    EXPECT_FALSE(supported("A:SP$ Draw | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBD\n"
                           "SVar:DBD:DB$ Discard | Defined$ You | Mode$ Defined | DefinedCards$ Remembered | "
                           "NumCards$ 1\n"));
    EXPECT_FALSE(supported("A:SP$ Draw | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBD\n"
                           "SVar:DBD:DB$ Discard | Defined$ You | Mode$ Random | NumCards$ 1\n"));
}

TEST(RememberDiscardDrawSpecTest, DrawOptionalDeciderTrueAndOpponentAreSupported)
{
    EXPECT_EQ(reasonsOf("A:SP$ Draw | Defined$ Player | OptionalDecider$ True | NumCards$ 1\n"), QStringList());
    EXPECT_EQ(reasonsOf("A:SP$ Draw | ValidTgts$ Player | OptionalDecider$ Opponent | NumCards$ 1\n"), QStringList());
    EXPECT_EQ(reasonsOf("A:SP$ Draw | Defined$ You | OptionalDecider$ You | NumCards$ 1\n"), QStringList());
}

TEST(RememberDiscardDrawSpecTest, OtherDeciderNamesAndApisStayManual)
{
    EXPECT_FALSE(supported("A:SP$ Draw | Defined$ Player | OptionalDecider$ TargetedController | NumCards$ 1\n"));
    EXPECT_FALSE(supported("A:SP$ GainLife | Defined$ Player | OptionalDecider$ True | LifeAmount$ 1\n"));
}

namespace
{
const char *kKwain =
    "A:SP$ Draw | Defined$ Player | OptionalDecider$ True | RememberDrawn$ AllReplaced | SubAbility$ DBGain\n"
    "SVar:DBGain:DB$ GainLife | Defined$ RememberedController | LifeAmount$ 1 | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
} // namespace

TEST(RememberDiscardDrawSpecTest, GainLifeForEachPlayerWhoDrewAfterARememberedDrawIsSupported)
{
    EXPECT_TRUE(supported(kKwain));
}

TEST(RememberDiscardDrawSpecTest, RememberedControllerReadsAnyRememberingLink)
{
    // Without a producer there is no remembered card to take the controller of.
    EXPECT_FALSE(supported("A:SP$ GainLife | Defined$ RememberedController | LifeAmount$ 1\n"));
    // Any link that remembers cards feeds it, not only a remembered Draw.
    EXPECT_TRUE(supported("A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card | "
                          "RememberChanged$ True | SubAbility$ DBGain\n"
                          "SVar:DBGain:DB$ GainLife | Defined$ RememberedController | LifeAmount$ 1\n"));
    // A RememberDrawn draw keeps its own narrower chain: only GainLife may read the drawn cards' controller.
    EXPECT_FALSE(supported("A:SP$ Draw | Defined$ Player | RememberDrawn$ True | SubAbility$ DBLose\n"
                           "SVar:DBLose:DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 1\n"));
}
