// T8-369 (part 3): the ChooseCard pools read from a trigger's record (TriggeredAttackers / TriggeredBlockers /
// TriggeredCards with a selector), the reveal of a card picked from a hidden zone, and a library pool whose
// alternatives are each visible to the chooser (the top card beside their own hand). Scripts are made-up cards
// written in Forge's syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/defined_spec.h>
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

bool supportedLink(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line))).isEmpty();
}

ChooseCardSpec specOf(const char *line)
{
    return ChooseCardSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

QStringList reasonsOf(const char *line)
{
    return specOf(line).reasons;
}

bool has(const char *line, const char *reason)
{
    return reasonsOf(line).contains(QString::fromLatin1(reason));
}

} // namespace

// Godsend: "you may exile one of those creatures" - the attackers/blockers of the trigger are the pool.
TEST(T8_369ChooseCardFormsP3, TriggeredAttackersAndBlockersAreAPool)
{
    const ChooseCardSpec attackers = specOf("DB$ ChooseCard | DefinedCards$ TriggeredAttackers");
    EXPECT_TRUE(attackers.reasons.isEmpty()) << attackers.reasons.join(',').toStdString();
    EXPECT_EQ(attackers.definedCards, QStringLiteral("TriggeredAttackers"));
    EXPECT_TRUE(supportedLink("DB$ ChooseCard | DefinedCards$ TriggeredAttackers | SubAbility$ DBExile"));
    const ChooseCardSpec blockers = specOf("DB$ ChooseCard | DefinedCards$ TriggeredBlockers");
    EXPECT_TRUE(blockers.reasons.isEmpty()) << blockers.reasons.join(',').toStdString();
    EXPECT_EQ(blockers.definedCards, QStringLiteral("TriggeredBlockers"));
    EXPECT_TRUE(supportedLink("DB$ ChooseCard | DefinedCards$ TriggeredBlockers | SubAbility$ DBExile"));
}

// Frantic Scapegoat: "you may suspect one of the other creatures" - a ChangesZoneAll trigger's batch is the pool.
TEST(T8_369ChooseCardFormsP3, TriggeredCardsOfABatchAreAPool)
{
    const ChooseCardSpec spec = specOf("DB$ ChooseCard | DefinedCards$ TriggeredCards");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_EQ(spec.definedCards, QStringLiteral("TriggeredCards"));
    EXPECT_TRUE(supportedLink("DB$ ChooseCard | DefinedCards$ TriggeredCards | SubAbility$ SuspectOther"));
}

// Spirit of Resilience: only an artifact or creature card of the cards that left the graveyard is offered.
TEST(T8_369ChooseCardFormsP3, TriggeredCardsWithASelectorKeepsTheSelector)
{
    const ChooseCardSpec spec =
        specOf("DB$ ChooseCard | DefinedCards$ TriggeredCards.Artifact,Creature | Optional$ True");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_EQ(spec.definedCards, QStringLiteral("TriggeredCards.Artifact,Creature"));
    EXPECT_TRUE(supportedLink("DB$ ChooseCard | DefinedCards$ TriggeredCards.Artifact,Creature | Optional$ True"));
    // The shared reader names the batch, with the filter kept as its selector.
    const DefinedSpec defined = DefinedSpec::parse(QStringLiteral("TriggeredCards.Artifact,Creature"));
    EXPECT_EQ(defined.kind, DefinedSpec::TriggeredCards);
    EXPECT_FALSE(defined.selector.source.isEmpty());
}

// Other event objects stay manual: only the attacker, blocker and batch forms are pooled here.
TEST(T8_369ChooseCardFormsP3, OtherTriggeredObjectsStayManual)
{
    EXPECT_FALSE(has("DB$ ChooseCard | DefinedCards$ TriggeredSource", "choosecard:definedcards.TriggeredSource"));
    EXPECT_TRUE(has("DB$ ChooseCard | DefinedCards$ TriggeredCard", "choosecard:definedcards.TriggeredCard"));
}

// Backdraft: the LKI pool is kept, but a control filter on it needs what the LKI record lost; the card also needs
// count:ImprintedLKI and the Bookkeeping TriggeredSourceLKICopy that produces it.
TEST(T8_369ChooseCardFormsP3, RememberedLKIWithAControlFilterStaysManual)
{
    EXPECT_TRUE(has("DB$ ChooseCard | DefinedCards$ RememberedLKI.ControlledBy ChosenPlayer | Mandatory$ True | "
                    "ImprintChosen$ True",
                    "choosecard:definedcards.RememberedLKI.ControlledBy ChosenPlayer"));
}

// Nick Fury / Break Out / Whiskervale Forerunner: the pool is the cards a PeekAndReveal remembered, and the pick
// is revealed.
TEST(T8_369ChooseCardFormsP3, APickFromAHiddenZoneIsRevealed)
{
    const ChooseCardSpec spec = specOf("DB$ ChooseCard | Defined$ You | Amount$ 1 | "
                                       "Choices$ Card.Creature+IsRemembered | ChoiceZone$ Library | Reveal$ True");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.library);
    EXPECT_TRUE(spec.fromRemembered);
    EXPECT_TRUE(supportedLink("DB$ ChooseCard | Defined$ You | Amount$ 1 | Choices$ Card.Creature+IsRemembered | "
                              "ChoiceZone$ Library | Reveal$ True"));
}

TEST(T8_369ChooseCardFormsP3, APickFromTheChosenHandIsRevealedToo)
{
    const ChooseCardSpec spec = specOf("DB$ ChooseCard | Defined$ You | Amount$ 1 | Choices$ Card.YouOwn | "
                                       "ChoiceZone$ Hand | Reveal$ True");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.hand);
    EXPECT_TRUE(supportedLink("DB$ ChooseCard | Defined$ You | Amount$ 1 | Choices$ Card.YouOwn | "
                              "ChoiceZone$ Hand | Reveal$ True"));
}

// Eladamri, Korvecdal: reveal a card from your hand or the top card of your library.
TEST(T8_369ChooseCardFormsP3, ATopCardBesideYourOwnHandIsAVisibleLibraryPool)
{
    const ChooseCardSpec spec = specOf("AB$ ChooseCard | Mandatory$ True | ChoiceZone$ Hand,Library | Reveal$ True | "
                                       "Choices$ Card.TopLibrary+YouOwn,Card.YouOwn+inZoneHand");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.library);
    EXPECT_TRUE(spec.hand);
    EXPECT_TRUE(supportedLink("AB$ ChooseCard | Mandatory$ True | ChoiceZone$ Hand,Library | Reveal$ True | "
                              "Choices$ Card.TopLibrary+YouOwn,Card.YouOwn+inZoneHand"));
}

TEST(T8_369ChooseCardFormsP3, APlainHiddenLibraryAlternativeStaysManual)
{
    EXPECT_TRUE(
        has("DB$ ChooseCard | Choices$ Creature | ChoiceZone$ Library | Mandatory$ True", "choosecard:zone.Library"));
    // one hidden alternative is enough to refuse the whole pool
    EXPECT_TRUE(
        has("DB$ ChooseCard | Choices$ Card.TopLibrary+YouOwn,Land | ChoiceZone$ Library", "choosecard:zone.Library"));
}
