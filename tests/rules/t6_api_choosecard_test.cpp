// Focused rules-level tests for the ChooseCard shapes of t6-api-choosecard: the chooser forms the shared player
// resolver names, `ChoiceZone$` lists that pool several zones (hand, graveyard, exile, command, battlefield), the
// graveyard of a chooser that is not the caster, and a secretly made choice. Scripts are made-up cards written in
// Forge's syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/effect_registry.h>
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

ChooseCardSpec specOf(const char *line)
{
    return ChooseCardSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

QStringList reasonsOf(const char *line)
{
    return specOf(line).reasons;
}
} // namespace

TEST(ChooseCardChooser, TheSharedPlayerFormsAreRead)
{
    for (const char *line : {"DB$ ChooseCard | Defined$ Player.IsRemembered | Choices$ Creature",
                             "DB$ ChooseCard | Defined$ TriggeredAttackingPlayer | Choices$ Creature",
                             "DB$ ChooseCard | Defined$ TriggeredTarget | Choices$ Creature",
                             "DB$ ChooseCard | Defined$ TargetedAndYou | Choices$ Creature",
                             "DB$ ChooseCard | Defined$ TargetedOrController | Choices$ Creature"}) {
        const ChooseCardSpec spec = specOf(line);
        EXPECT_FALSE(spec.reasons.contains(QStringLiteral("choosecard:defined"))) << line;
        EXPECT_FALSE(spec.chooserDefined.isEmpty()) << line;
    }
}

TEST(ChooseCardChooser, APlayerFormNothingNamesStaysManual)
{
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Defined$ Imprinted | Choices$ Creature")
                    .contains(QStringLiteral("choosecard:defined")));
}

TEST(ChooseCardZones, AnyChooserMayReadAPublicGraveyard)
{
    const ChooseCardSpec spec = specOf(
        "DB$ ChooseCard | Defined$ Player | Choices$ Creature | ChoiceZone$ Graveyard | Mandatory$ True");
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_TRUE(spec.graveyard);
    EXPECT_TRUE(supported("ChooseCard | Defined$ Player | Choices$ Creature.YouOwn | ControlledByPlayer$ Chooser | "
                          "ChoiceZone$ Graveyard | Mandatory$ True"));
}

TEST(ChooseCardZones, AZoneListPoolsEveryZone)
{
    const ChooseCardSpec handYard =
        specOf("DB$ ChooseCard | Choices$ Card.YouOwn | ChoiceZone$ Hand,Graveyard | Mandatory$ True");
    EXPECT_TRUE(handYard.reasons.isEmpty());
    EXPECT_EQ(handYard.zones, (QStringList{"Hand", "Graveyard"}));
    EXPECT_TRUE(handYard.hand);
    EXPECT_TRUE(handYard.graveyard);
    EXPECT_FALSE(handYard.library);
    EXPECT_TRUE(supported("ChooseCard | Choices$ Card.YouOwn | ChoiceZone$ Hand,Graveyard | Mandatory$ True"));

    const ChooseCardSpec command =
        specOf("DB$ ChooseCard | Choices$ Card.YouOwn | ChoiceZone$ Command,Battlefield | Mandatory$ True");
    EXPECT_TRUE(command.reasons.isEmpty());
    EXPECT_TRUE(command.command);
    EXPECT_EQ(command.zones, (QStringList{"Command", "Battlefield"}));
}

TEST(ChooseCardZones, AnUnknownZoneIsRefusedByName)
{
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Card | ChoiceZone$ Sideboard")
                    .contains(QStringLiteral("choosecard:zone.Sideboard")));
    const ChooseCardSpec mixed =
        specOf("DB$ ChooseCard | Choices$ Card | ChoiceZone$ Graveyard,Sideboard");
    EXPECT_TRUE(mixed.graveyard) << "the known half is still read";
    EXPECT_TRUE(mixed.reasons.contains(QStringLiteral("choosecard:zone.Sideboard")));
}

TEST(ChooseCardZones, TheLibraryStillNeedsARememberedPool)
{
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Creature | ChoiceZone$ Library")
                    .contains(QStringLiteral("choosecard:zone.Library")));
    const ChooseCardSpec remembered =
        specOf("DB$ ChooseCard | Choices$ Card.IsRemembered | ChoiceZone$ Hand,Library | Mandatory$ True");
    EXPECT_TRUE(remembered.reasons.isEmpty());
    EXPECT_TRUE(remembered.library);
    EXPECT_TRUE(remembered.fromRemembered);
}

TEST(ChooseCardParams, ASecretChoiceMatchesThePrivatePrompt)
{
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Defined$ Player | Choices$ Creature | Secretly$ True | Mandatory$ True")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Creature | Secretly$ False")
                    .contains(QStringLiteral("param:ChooseCard.Secretly")));
}

TEST(ChooseCardShapes, TheFirstPassShapesStillRead)
{
    const ChooseCardSpec lone = specOf("DB$ ChooseCard | ValidTgts$ Creature");
    EXPECT_TRUE(lone.reasons.isEmpty());
    EXPECT_EQ(lone.definedCards, QStringLiteral("Targeted"));
    EXPECT_TRUE(lone.mandatory);

    const ChooseCardSpec remembered = specOf("DB$ ChooseCard | DefinedCards$ Remembered | Mandatory$ True");
    EXPECT_TRUE(remembered.reasons.isEmpty());
    EXPECT_TRUE(remembered.fromRemembered);

    const ChooseCardSpec targetPool = specOf("DB$ ChooseCard | DefinedCards$ Targeted | ValidTgts$ Creature | "
                                             "TargetMin$ 2 | TargetMax$ 2 | Amount$ 2");
    EXPECT_TRUE(targetPool.reasons.isEmpty());
    EXPECT_TRUE(targetPool.ownTargets);
}
