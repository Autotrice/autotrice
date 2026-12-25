// Focused rules-level tests for the ChooseCard shapes of t5a-api-choosecard: a lone card target that IS the choice,
// a remembered DefinedCards pool, ForgetChosen, the ChooseEach amount shape and a targeted chooser reading the
// caster's remembered library. Scripts are made-up cards written in Forge's syntax.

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

TEST(ChooseCardTargetShape, ALoneCardTargetIsTheChoice)
{
    const ChooseCardSpec spec = specOf("DB$ ChooseCard | ValidTgts$ Creature");
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_EQ(spec.definedCards, QStringLiteral("Targeted"));
    EXPECT_TRUE(spec.ownTargets);
    EXPECT_TRUE(spec.mandatory) << "one target, taken without asking again";
    EXPECT_TRUE(supported("ChooseCard | ValidTgts$ Creature"));
    EXPECT_TRUE(supported("ChooseCard | ValidTgts$ Artifact.Creature+YouCtrl+Other | SubAbility$ DBTrig",
                          "SVar:DBTrig:DB$ GainLife | LifeAmount$ 1\n"));
}

TEST(ChooseCardTargetShape, ATargetThatIsNotTheWholeChoiceStaysManual)
{
    // a lone target of any count is the choice now
    EXPECT_TRUE(supported("ChooseCard | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1"));
    EXPECT_TRUE(supported("ChooseCard | ValidTgts$ Creature | TargetMax$ 2"));
    EXPECT_TRUE(supported("ChooseCard | ValidTgts$ Creature | Defined$ You"));
    EXPECT_FALSE(supported("ChooseCard | ValidTgts$ Creature | Choices$ Creature"));
    EXPECT_FALSE(supported("ChooseCard | ValidTgts$ Creature | ChoiceZone$ Graveyard"));
    EXPECT_FALSE(supported("ChooseCard | ValidTgts$ Creature | Amount$ 2"));
    // a player target is still the chooser, not the choice
    EXPECT_TRUE(specOf("DB$ ChooseCard | ValidTgts$ Opponent | Choices$ Creature.TargetedPlayerCtrl").targetedChooser);
}

TEST(ChooseCardParams, ForgetChosenTrueMatchesTheServersReplace)
{
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Creature | ForgetChosen$ True").isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Creature | ForgetChosen$ False")
                    .contains(QStringLiteral("param:ChooseCard.ForgetChosen")));
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | Choices$ Creature | ForgetChosen$ True")).isEmpty());
}

TEST(ChooseCardParams, ChooseEachTakesOnePerCategoryWithTheDefaultAmount)
{
    EXPECT_TRUE(
        reasonsOf("DB$ ChooseCard | Choices$ Permanent | ChooseEach$ Artifact & Creature | Mandatory$ True").isEmpty());
    // the shape of a graveyard pick: up to one permanent of each type
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Card.Permanent+YouOwn | ChoiceZone$ Graveyard | "
                          "ChooseEach$ Artifact & Battle & Creature & Enchantment & Land & Planeswalker | "
                          "ControlledByPlayer$ Chooser | MinAmount$ 0 | Amount$ 1")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Permanent | ChooseEach$ Artifact & Creature | Amount$ 2")
                    .contains(QStringLiteral("choosecard:each")));
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Permanent | ChooseEach$ Artifact & Creature | MinAmount$ 1")
                    .contains(QStringLiteral("choosecard:each")));
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Permanent | ChooseEach$ Artifact & Creature | MinAmount$ 0 | "
                          "Mandatory$ True")
                    .contains(QStringLiteral("choosecard:each")));
}

TEST(ChooseCardParams, EachBasicTypeAsksForOneLandOfEachBasicType)
{
    const ChooseCardSpec spec = specOf("DB$ ChooseCard | Defined$ You | Choices$ Land | EachBasicType$ True");
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_EQ(spec.each, (QStringList{"Plains", "Island", "Swamp", "Mountain", "Forest"}));
    EXPECT_TRUE(spec.mandatory) << "one of each type is taken, not offered";
    EXPECT_TRUE(supported("ChooseCard | Defined$ Player | EachBasicType$ True | ControlledByPlayer$ Chooser"));
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Land | EachBasicType$ True | ChooseEach$ Creature")
                    .contains(QStringLiteral("param:ChooseCard.EachBasicType")));
}

TEST(ChooseCardLibrary, ATargetedOpponentPicksFromTheCastersRememberedLibrary)
{
    const ChooseCardSpec spec = specOf("DB$ ChooseCard | ValidTgts$ Opponent | Choices$ Card.IsRemembered | "
                                       "ChoiceZone$ Library | Amount$ 1 | Mandatory$ True");
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_TRUE(spec.targetedChooser);
    EXPECT_TRUE(spec.library);
    EXPECT_TRUE(spec.fromRemembered);
    EXPECT_TRUE(supported("ChooseCard | ValidTgts$ Opponent | Choices$ Card.IsRemembered | "
                          "ChoiceZone$ Library | Amount$ 1 | Mandatory$ True"));
    // a chooser the line names picks from the same remembered cards; the whole library stays manual
    EXPECT_FALSE(supported("ChooseCard | ValidTgts$ Opponent | Choices$ Creature | ChoiceZone$ Library"));
    EXPECT_FALSE(supported("ChooseCard | Defined$ Opponent | Choices$ Creature | ChoiceZone$ Library"));
    EXPECT_TRUE(supported("ChooseCard | Defined$ Opponent | Choices$ Card.IsRemembered | ChoiceZone$ Library"));
}

TEST(ChooseCardDefinedCards, RememberedReadsTheResolvesRememberedPool)
{
    const ChooseCardSpec spec = specOf("DB$ ChooseCard | DefinedCards$ Remembered | Mandatory$ True");
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_TRUE(spec.definedCards.isEmpty()) << "the pool is remembered cards, not the link's arrows";
    EXPECT_TRUE(spec.fromRemembered);
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | DefinedCards$ Remembered | Mandatory$ True"))
                    .isEmpty());
    // other DefinedCards$ pools still stay manual, and keep the parameter reason
    const ScriptAbility ab = ScriptAbility::parse("DB$ ChooseCard | DefinedCards$ RememberedLKI | Mandatory$ True");
    EXPECT_TRUE(checkAbilityLink(ab).contains(QStringLiteral("param:ChooseCard.DefinedCards")));
    EXPECT_TRUE(checkAbilityLink(ab).contains(QStringLiteral("choosecard:definedcards.RememberedLKI")));
    // Targeted still reads the link's own arrows
    EXPECT_EQ(specOf("DB$ ChooseCard | DefinedCards$ Targeted").definedCards, QStringLiteral("Targeted"));
}
