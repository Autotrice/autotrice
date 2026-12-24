// M3-1: ChooseCard AtRandom and TgtZone (40 cards): M3-1: ChooseCard AtRandom and TgtZone (40 cards)
// Scripts are made-up cards.

#include <algorithm>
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
} // namespace

TEST(ChooseCardRandomSpecTest, RandomPickFromEachReadableZoneIsSupported)
{
    EXPECT_TRUE(supported("ChooseCard | Choices$ Creature.OppCtrl | AtRandom$ True"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Card.YouOwn | ChoiceZone$ Graveyard | AtRandom$ True | Amount$ 1"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Creature.YouOwn | ChoiceZone$ Hand | AtRandom$ True"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Card | ChoiceZone$ Exile | AtRandom$ True | Amount$ 2"));
}

TEST(ChooseCardRandomSpecTest, RandomSpecFlagIsSet)
{
    const ChooseCardSpec on =
        ChooseCardSpec::parse(ScriptAbility::parse("DB$ ChooseCard | Choices$ Creature | AtRandom$ True"));
    EXPECT_TRUE(on.random);
    EXPECT_TRUE(on.reasons.isEmpty());
    EXPECT_FALSE(ChooseCardSpec::parse(ScriptAbility::parse("DB$ ChooseCard | Choices$ Creature")).random);
}

TEST(ChooseCardRandomSpecTest, OtherRandomFormsStayManual)
{
    EXPECT_FALSE(supported("ChooseCard | Choices$ Creature | AtRandom$ False"));
    EXPECT_FALSE(supported("ChooseCard | Choices$ Creature | AtRandom$ True | Amount$ Random"));
    EXPECT_FALSE(supported("ChooseCard | Choices$ Permanent | AtRandom$ True | IncludeSpellsOnStack$ True"));
    EXPECT_FALSE(supported("ChooseCard | ChooseEach$ Creature & Land | Choices$ Permanent | AtRandom$ True"));
}

TEST(ChooseCardRandomSpecTest, ARandomPickReadsAnyLibrary)
{
    // Nobody is shown the pool: the server draws it, so the library and the selector's controller words are read.
    EXPECT_TRUE(supported("ChooseCard | Choices$ Creature | AtRandom$ True | ChoiceZone$ Library"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Creature.OppCtrl | AtRandom$ True | ChoiceZone$ Library"));
}

TEST(ChooseCardRandomSpecTest, TgtZoneReadsTheGraveyardOnly)
{
    // #2552: the handler takes a graveyard target as the choice (resolved in a game by TgtZoneStackTest's
    // ChooseCardTakesEachGraveyardTargetAndUndoes); a zone it doesn't read stays manual.
    EXPECT_TRUE(supported("ChooseCard | ValidTgts$ Permanent.YouOwn | TgtZone$ Graveyard | DefinedCards$ Targeted"));
    EXPECT_FALSE(supported("ChooseCard | ValidTgts$ Permanent.YouOwn | TgtZone$ Hand | DefinedCards$ Targeted"));
}

// Q3b1: ChooseCard from the chooser's library or graveyard.
TEST(ChooseCardRandomSpecTest, LibraryPoolIsTheCardsAnEarlierLinkRemembered)
{
    EXPECT_TRUE(supported("ChooseCard | Defined$ You | Amount$ 1 | Choices$ Card.IsRemembered | Mandatory$ True | "
                          "ChoiceZone$ Library"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Creature.IsRemembered,Land.IsRemembered | Amount$ 2 | "
                          "ChoiceZone$ Library"));
    // a remembered pick the server draws, and a random land of the caster's own library
    EXPECT_TRUE(supported("ChooseCard | Defined$ You | Amount$ 1 | AtRandom$ True | Choices$ Card.IsRemembered | "
                          "ChoiceZone$ Library"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Land.YouOwn | ChoiceZone$ Library | AtRandom$ True | Amount$ 1"));
    const ChooseCardSpec spec = ChooseCardSpec::parse(
        ScriptAbility::parse("DB$ ChooseCard | Choices$ Card.IsRemembered | ChoiceZone$ Library | Mandatory$ True"));
    EXPECT_TRUE(spec.library);
    EXPECT_TRUE(spec.fromRemembered);
    EXPECT_TRUE(spec.reasons.isEmpty());
}

TEST(ChooseCardRandomSpecTest, LibraryChoiceOutsideThatPoolStaysManual)
{
    const QString zone = QStringLiteral("choosecard:zone.Library");
    const auto reasonsOf = [](const char *text) {
        return ChooseCardSpec::parse(ScriptAbility::parse(QString::fromLatin1(text))).reasons;
    };
    // the whole library, an alternative that is not remembered, a negated remembered
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Creature | ChoiceZone$ Library").contains(zone));
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Creature.IsRemembered,Land | ChoiceZone$ Library").contains(zone));
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Card.YouOwn+!IsRemembered | ChoiceZone$ Library").contains(zone));
    // a random pick reveals nothing: any library is read
    EXPECT_FALSE(reasonsOf("DB$ ChooseCard | Choices$ Land | ChoiceZone$ Library | AtRandom$ True").contains(zone));
    // an opponent, named or targeted, chooses from the caster's remembered cards (Thran Tome), so that shape is read
    EXPECT_FALSE(reasonsOf("DB$ ChooseCard | Defined$ Opponent | Choices$ Card.IsRemembered | ChoiceZone$ Library")
                     .contains(zone));
    EXPECT_FALSE(reasonsOf("DB$ ChooseCard | ValidTgts$ Opponent | Choices$ Card.IsRemembered | ChoiceZone$ Library")
                     .contains(zone));
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Card.IsRemembered | ChoiceZone$ Library | ChoiceController$ "
                          "Remembered")
                    .contains(zone));
    // another chooser is offered every remembered card, so a line that keeps one player's cards is refused
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Defined$ Opponent | Choices$ Card.IsRemembered | ChoiceZone$ Library | "
                          "ControlledByPlayer$ Chooser")
                    .contains(zone));
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | ValidTgts$ Opponent | Choices$ Card.IsRemembered | ChoiceZone$ Library | "
                          "ControlledByPlayer$ Chooser")
                    .contains(zone));
    // the pick is revealed since #2989, but a reveal doesn't open the rest of the library
    EXPECT_TRUE(supported("ChooseCard | Choices$ Creature.IsRemembered | ChoiceZone$ Library | Reveal$ True"));
    EXPECT_TRUE(supported("ChooseCard | Defined$ Opponent | Choices$ Creature.IsRemembered | ChoiceZone$ Library | "
                          "Reveal$ True"));
    EXPECT_FALSE(supported("ChooseCard | Choices$ Creature | ChoiceZone$ Library | Reveal$ True"));
    // The sideboard (outside the game) is a readable choice zone now, like the command zone.
    EXPECT_TRUE(supported("ChooseCard | Choices$ Card | ChoiceZone$ Sideboard"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Card | ChoiceZone$ Command"));
}

TEST(ChooseCardRandomSpecTest, CasterPicksFromAGraveyardWithoutAController)
{
    EXPECT_TRUE(supported("ChooseCard | Defined$ You | Choices$ Card.YouOwn | ChoiceZone$ Graveyard | Amount$ 1"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Creature.YouOwn+cmcEQ1 | ChoiceZone$ Graveyard | Mandatory$ True | "
                          "RememberChosen$ True"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Instant.YouCtrl,Sorcery.YouCtrl | ChoiceZone$ Graveyard | "
                          "Mandatory$ True"));
    EXPECT_TRUE(ChooseCardSpec::parse(ScriptAbility::parse("DB$ ChooseCard | Choices$ Card | ChoiceZone$ Graveyard"))
                    .graveyard);
}

TEST(ChooseCardRandomSpecTest, GraveyardChooserForms)
{
    const auto graveyard = [](const char *text) {
        const ChooseCardSpec spec = ChooseCardSpec::parse(ScriptAbility::parse(QString::fromLatin1(text)));
        return spec.graveyard && spec.reasons.isEmpty();
    };
    // A named chooser and a whole-graveyard choice are read now; a multi-zone pool is not.
    EXPECT_TRUE(graveyard("DB$ ChooseCard | Defined$ Player | Choices$ Card | ChoiceZone$ Graveyard"));
    EXPECT_TRUE(graveyard("DB$ ChooseCard | Defined$ Opponent | Choices$ Card | ChoiceZone$ Graveyard"));
    EXPECT_FALSE(supported("ChooseCard | DefinedCards$ Targeted | Choices$ Card | ChoiceZone$ Graveyard"));
    EXPECT_TRUE(supported("ChooseCard | Choices$ Card | ChoiceZone$ Graveyard,Exile"));
}

TEST(ChooseCardRandomSpecTest, DefinedCardsFromTargetsAreSupported)
{
    // Q3b2: the pool is the cards a link (or the parent link) targeted, with no Choices$
    EXPECT_TRUE(supported("ChooseCard | DefinedCards$ Targeted | Mandatory$ True | Amount$ 1"));
    EXPECT_TRUE(supported("ChooseCard | DefinedCards$ ParentTarget | Mandatory$ True"));
    EXPECT_TRUE(supported("ChooseCard | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | DefinedCards$ Targeted | "
                          "Mandatory$ True"));
    // a pool this slice doesn't read, and one that also names Choices$, stay manual
    EXPECT_FALSE(supported("ChooseCard | DefinedCards$ TriggeredSources | Mandatory$ True"));
    EXPECT_FALSE(supported("ChooseCard | DefinedCards$ RememberedLKI.ControlledBy ChosenPlayer"));
    EXPECT_FALSE(supported("ChooseCard | DefinedCards$ Targeted | Choices$ Creature"));
    const ChooseCardSpec spec = ChooseCardSpec::parse(ScriptAbility::parse("DB$ ChooseCard | DefinedCards$ Targeted"));
    EXPECT_EQ(spec.definedCards, QStringLiteral("Targeted"));
    EXPECT_TRUE(spec.reasons.isEmpty());
    // Q8b: without Choices$ every card in the zone is on offer (Forge's fallback), so a bare ChooseCard is read.
    EXPECT_TRUE(ChooseCardSpec::parse(ScriptAbility::parse("DB$ ChooseCard | Mandatory$ True")).reasons.isEmpty());
}

TEST(ChooseCardRandomSpecTest, ATriggersOrTargetsPlayerCanBeTheChooser)
{
    const auto cardSupported = [](const char *text) {
        const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
        return !s.abilities.isEmpty() &&
               std::all_of(s.abilities.begin(), s.abilities.end(), [](const auto &a) { return a.supported; });
    };
    // the controller of the targeted card chooses among the parent's targets
    EXPECT_TRUE(cardSupported("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                              "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBPick\n"
                              "SVar:DBPick:DB$ ChooseCard | Defined$ TargetedController | DefinedCards$ ParentTarget | "
                              "Mandatory$ True\n"));
    // with nothing targeted there is no controller to ask
    EXPECT_FALSE(supported("ChooseCard | Defined$ TargetedController | Choices$ Creature | Mandatory$ True"));
    // a trigger's player chooses where the trigger names one
    const CardScript trig = CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                       "T:Mode$ LifeGained | ValidPlayer$ Opponent | Execute$ TrigPick | "
                       "TriggerZones$ Battlefield\n"
                       "SVar:TrigPick:DB$ ChooseCard | Defined$ TriggeredPlayer | Choices$ Creature.YouCtrl | "
                       "Mandatory$ True\n"));
    ASSERT_FALSE(trig.faces[0].triggers.isEmpty());
    const QStringList reasons = checkTriggerLine(trig.faces[0], trig.faces[0].triggers[0]);
    EXPECT_TRUE(reasons.isEmpty());
    EXPECT_TRUE(supported("ChooseCard | Defined$ Remembered | Choices$ Creature"));
    // the controller or owner of the triggering card chooses too
    for (const char *who : {"TriggeredCardController", "TriggeredCardOwner"}) {
        const CardScript dies = CardScript::parse(
            QStringLiteral(
                "Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                "T:Mode$ ChangesZone | ValidCard$ Creature.Other | Origin$ Battlefield | Destination$ Graveyard | "
                "Execute$ TrigPick | TriggerZones$ Battlefield\n"
                "SVar:TrigPick:DB$ ChooseCard | Defined$ ") +
            QString::fromLatin1(who) + QStringLiteral(" | Choices$ Creature.YouCtrl | Mandatory$ True\n"));
        ASSERT_FALSE(dies.faces[0].triggers.isEmpty());
        EXPECT_TRUE(checkTriggerLine(dies.faces[0], dies.faces[0].triggers[0]).isEmpty()) << who;
        EXPECT_TRUE(ChooseCardSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ ChooseCard | Defined$ ") +
                                                               QString::fromLatin1(who) +
                                                               QStringLiteral(" | Choices$ Creature")))
                        .reasons.isEmpty())
            << who;
    }
    // with no trigger there is no such player to ask
    EXPECT_FALSE(supported("ChooseCard | Defined$ TriggeredCardController | Choices$ Creature"));
    // several players choosing numbers (Secretly$ / Highest$) stays manual: one number per player is not kept
    EXPECT_FALSE(supported("ChooseNumber | Defined$ Player | Secretly$ True | Min$ 1 | Max$ 3"));
    // a player chooser with several targets stays manual
    EXPECT_FALSE(supported("ChooseCard | ValidTgts$ Opponent | TargetMin$ 2 | TargetMax$ 2 | Choices$ Creature"));
}

TEST(ChooseNumberSpecTest, NoBoundsMeansAnyNonNegativeNumber)
{
    const auto spec = [](const char *text) {
        return ChooseNumberSpec::parse(ScriptAbility::parse(QString::fromLatin1(text)));
    };
    EXPECT_TRUE(spec("SP$ ChooseNumber").reasons.isEmpty());
    EXPECT_TRUE(spec("SP$ ChooseNumber").unbounded);
    EXPECT_TRUE(spec("SP$ ChooseNumber | ChooseAnyNumber$ True").unbounded);
    EXPECT_FALSE(spec("SP$ ChooseNumber | Max$ 3").unbounded);
    EXPECT_TRUE(spec("SP$ ChooseNumber | Min$ 2").reasons.isEmpty()) << "a lone Min is bounded below only";
}
