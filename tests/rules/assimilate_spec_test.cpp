// Assimilate effect: Assimilate effect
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

TEST(AssimilateSpecTest, TargetedGraveyardCreatureIsSupported)
{
    EXPECT_TRUE(supported("Assimilate | TgtZone$ Graveyard | ValidTgts$ Creature | ValidTgtsDesc$ creature card in a "
                          "graveyard"));
}

TEST(AssimilateSpecTest, OpponentsGraveyardIsSupported)
{
    EXPECT_TRUE(supported("Assimilate | TgtZone$ Graveyard | ValidTgts$ Creature.OppOwn"));
}

TEST(AssimilateSpecTest, ActivatedAbilityIsSupported)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\n"
                                        "A:AB$ Assimilate | Cost$ T | TgtZone$ Graveyard | ValidTgts$ Creature\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(',').toStdString();
}

TEST(AssimilateSpecTest, DefinedFormsTheMoveReadsAreSupported)
{
    // The rewrite to ChangeZone applies its Borg animation and +1/+1 counter to the card itself or a triggered card.
    EXPECT_TRUE(supported("Assimilate | Defined$ Self"));
    // A chosen or remembered card is moved by hand: the animation and the counter don't apply to it.
    EXPECT_FALSE(supported("Assimilate | Defined$ ChosenCard"));
    EXPECT_FALSE(supported("Assimilate | Defined$ Remembered"));
    // A player is not a card to assimilate.
    EXPECT_FALSE(supported("Assimilate | Defined$ You"));
}

TEST(AssimilateSpecTest, BattlefieldTargetStaysManual)
{
    EXPECT_FALSE(supported("Assimilate | ValidTgts$ Creature.nonArtifact+OppCtrl | RememberTargets$ True"));
}

TEST(AssimilateSpecTest, ForEachPlayerIsReadByTheSharedTargetReader)
{
    // The rewritten ChangeZone allows TargetsForEachPlayer$ and the shared target reader judges it; OneEach is a
    // bound the server can count from its SVar.
    EXPECT_TRUE(supported("Assimilate | TgtZone$ Graveyard | ValidTgts$ Creature.OppOwn | TargetMin$ 0 | "
                          "TargetMax$ OneEach | TargetsForEachPlayer$ True",
                          "SVar:OneEach:PlayerCountOpponents$Amount"));
}

TEST(AssimilateSpecTest, OtherZonesStayManual)
{
    EXPECT_FALSE(supported("Assimilate | TgtZone$ Exile | ValidTgts$ Creature"));
}
