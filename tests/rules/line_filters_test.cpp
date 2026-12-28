/** @file line_filters_test.cpp
 *  @brief #4372: what a counter replacement line's own filters say about one placement.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/line_filters.h>

using namespace rules;

namespace
{
LineFilters filtersOf(const char *line)
{
    return LineFilters::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

CardFacts creatureOf(bool yours)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = QStringList{QStringLiteral("Creature")};
    facts.youControl = yours;
    return facts;
}

LineEvent plusCounter()
{
    LineEvent event;
    event.counterType = QStringLiteral("+1/+1");
    event.cause = LineEvent::Cause::NoTrigger;
    event.sourceIsYou = Match::Yes;
    return event;
}

Match onCreature(const LineFilters &filters, bool yours, const LineEvent &event)
{
    return filters.matches(QStringLiteral("Battlefield"), event, [yours]() { return creatureOf(yours); });
}

const char *kYourCreatures = "Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ "
                             "Creature.YouCtrl+inZoneBattlefield | ValidCounterType$ P1P1";
} // namespace

TEST(LineFilters, TheCardItsZoneAndTheCounterTypeDecide)
{
    const LineFilters filters = filtersOf(kYourCreatures);
    LineEvent event = plusCounter();
    EXPECT_EQ(onCreature(filters, true, event), Match::Yes);
    EXPECT_EQ(onCreature(filters, false, event), Match::No);
    event.onBattlefield = false;
    EXPECT_EQ(onCreature(filters, true, event), Match::No); // the same card in exile
    event.onBattlefield = true;
    event.counterType = QStringLiteral("CHARGE");
    EXPECT_EQ(onCreature(filters, true, event), Match::No);
    event.counterType.clear(); // not known yet
    EXPECT_EQ(onCreature(filters, true, event), Match::Unknown);
}

TEST(LineFilters, ACardInAnotherZoneIsOnlyMeantWhenTheZoneIsNamed)
{
    LineEvent event = plusCounter();
    event.onBattlefield = false;
    // CR 109.2: "creature" alone is a creature on the battlefield.
    EXPECT_EQ(onCreature(filtersOf("Event$ AddCounter | ValidCard$ Creature.YouCtrl"), true, event), Match::No);
    const LineFilters exiled = filtersOf("Event$ AddCounter | ValidCard$ Card.inZoneExile");
    EXPECT_EQ(exiled.matches({}, event,
                             []() {
                                 CardFacts facts;
                                 facts.typesKnown = true;
                                 facts.zoneName = QStringLiteral("rfg");
                                 return facts;
                             }),
              Match::Yes);
}

TEST(LineFilters, TheLineOnlyWorksInItsOwnZone)
{
    const LineFilters filters = filtersOf("Event$ AddCounter | ActiveZones$ Command | ValidCard$ Creature");
    const auto card = []() { return creatureOf(true); };
    EXPECT_EQ(filters.matches(QStringLiteral("Battlefield"), plusCounter(), card), Match::No);
    EXPECT_EQ(filters.matches(QStringLiteral("Command"), plusCounter(), card), Match::Yes);
    EXPECT_EQ(filters.matches({}, plusCounter(), card), Match::Yes); // held by an Effect
}

TEST(LineFilters, PlayersAndWhoPutsTheCounters)
{
    const LineFilters mine = filtersOf("Event$ AddCounter | ValidPlayer$ You | ValidCounterType$ POISON");
    LineEvent event;
    event.subject = LineEvent::Subject::Player;
    event.counterType = QStringLiteral("poison");
    event.subjectIsYours = Match::Yes;
    EXPECT_EQ(mine.matches({}, event), Match::Yes);
    event.subjectIsYours = Match::No;
    EXPECT_EQ(mine.matches({}, event), Match::No);
    EXPECT_EQ(onCreature(mine, true, plusCounter()), Match::No); // a line about a player is about no card
    LineEvent rad = event;
    rad.counterType = QStringLiteral("radiation");
    EXPECT_EQ(filtersOf("Event$ AddCounter | ValidPlayer$ Opponent | ValidCounterType$ RAD").matches({}, rad),
              Match::Yes);

    const LineFilters theirs =
        filtersOf("Event$ AddCounter | ValidSource$ Opponent | ValidObject$ Permanent.inZoneBattlefield,Player");
    event.sourceIsYou = Match::No;
    EXPECT_EQ(theirs.matches({}, event), Match::Yes);
    EXPECT_EQ(onCreature(theirs, true, plusCounter()), Match::No); // you put them
    event.sourceIsYou = Match::Unknown;
    EXPECT_EQ(theirs.matches({}, event), Match::Unknown);
}

TEST(LineFilters, OnlyTheNamedTriggerIsTheCause)
{
    const LineFilters filters = filtersOf("Event$ AddCounter | ValidCause$ Triggered.Modular | ValidCard$ Creature");
    LineEvent event = plusCounter();
    EXPECT_EQ(onCreature(filters, true, event), Match::No);
    event.cause = LineEvent::Cause::Trigger;
    EXPECT_EQ(onCreature(filters, true, event), Match::No);
    event.triggerKeyword = QStringLiteral("Modular");
    EXPECT_EQ(onCreature(filters, true, event), Match::Yes);
    event.cause = LineEvent::Cause::Unknown;
    EXPECT_EQ(onCreature(filters, true, event), Match::Unknown);

    // The word is read off the trigger the Modular keyword expands to.
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test Construct\nManaCost:3\nTypes:Artifact Creature\nPT:0/0\nK:Modular:3\n"));
    ASSERT_FALSE(script.faces.isEmpty());
    ASSERT_EQ(script.faces[0].triggers.size(), 1);
    EXPECT_EQ(LineFilters::keywordOfTrigger(script.faces[0].triggers[0]), QStringLiteral("Modular"));
}

TEST(LineFilters, APermanentNotThereYetIsOnlyRuledOutByWhoControlsIt)
{
    const LineFilters filters = filtersOf(kYourCreatures);
    LineEvent event = plusCounter();
    event.subject = LineEvent::Subject::NewPermanent;
    EXPECT_EQ(filters.matches({}, event), Match::Unknown);
    event.subjectIsYours = Match::Yes;
    EXPECT_EQ(filters.matches({}, event), Match::Unknown); // it may not be a creature
    event.subjectIsYours = Match::No;
    EXPECT_EQ(filters.matches({}, event), Match::No);
    event.subjectIsYours = Match::Yes;
    EXPECT_EQ(filtersOf("Event$ AddCounter | ValidCard$ Card.Self").matches({}, event), Match::No);
}

TEST(LineFilters, AWordTheServerDoesNotKnowAnswersUnknown)
{
    const LineEvent event = plusCounter();
    EXPECT_EQ(onCreature(filtersOf("Event$ AddCounter | ValidCard$ Creature.someNewWord"), true, event),
              Match::Unknown);
    EXPECT_EQ(onCreature(filtersOf("Event$ AddCounter | ValidCard$ Creature | ValidSource$ Enchanted"), true, event),
              Match::Unknown);
    EXPECT_EQ(onCreature(filtersOf("Event$ AddCounter | ValidCard$ Creature | ValidCause$ Spell.Red"), true, event),
              Match::Unknown);
    EXPECT_EQ(onCreature(filtersOf("Event$ AddCounter"), true, event), Match::Yes); // no filter: every card
}

TEST(LineFilters, WhereAStaticWorks)
{
    const auto works = [](const char *line, const char *types, const char *zone) {
        return LineFilters::staticWorksIn(ScriptAbility::parse(QString::fromLatin1(line)), QString::fromLatin1(types),
                                          QString::fromLatin1(zone));
    };
    const char *plain = "Mode$ ReduceCost | ValidCard$ Creature";
    EXPECT_TRUE(works(plain, "Artifact", "Battlefield"));
    EXPECT_FALSE(works(plain, "Artifact", "Stack"));
    const char *stack = "Mode$ RaiseCost | ValidTarget$ Spell.Self | EffectZone$ Stack";
    EXPECT_TRUE(works(stack, "Sorcery", "Stack"));
    EXPECT_FALSE(works(stack, "Sorcery", "Command"));
    for (const char *self : {"Mode$ ReduceCost | ValidCard$ Card.Self | EffectZone$ All",
                             "Mode$ RaiseCost | Affected$ Card.Self | EffectZone$ All"}) {
        EXPECT_TRUE(works(self, "Creature", "Stack"));
        EXPECT_TRUE(works(self, "Instant", "Stack"));
        EXPECT_TRUE(works(self, "Creature", "Command"));
    }
    for (const char *others : {"Mode$ ReduceCost | ValidCard$ Instant.YouCtrl | EffectZone$ All",
                               "Mode$ RaiseCost | Type$ Spell | EffectZone$ All",
                               "Mode$ ReduceCost | ValidCard$ Card.Self,Instant | EffectZone$ All"}) {
        EXPECT_TRUE(works(others, "Legendary Creature Wizard", "Battlefield"));
        EXPECT_FALSE(works(others, "Legendary Creature Wizard", "Stack"));
        EXPECT_FALSE(works(others, "Legendary Creature Wizard", "Command"));
        EXPECT_TRUE(works(others, "Kindred Instant", "Stack"));
    }
}

TEST(LineFilters, APhaseLineNamesAPlayerAndAStep)
{
    const LineFilters draw = filtersOf("Event$ BeginPhase | ValidPlayer$ You | Phase$ Draw | Skip$ True");
    const auto asks = [](const LineFilters &filters, Match yours, const QList<int> &phases) {
        LineEvent event;
        event.subject = LineEvent::Subject::Player;
        event.subjectIsYours = yours;
        event.phases = phases;
        return filters.matches(QStringLiteral("Battlefield"), event);
    };
    EXPECT_EQ(asks(draw, Match::Yes, {0, 1, 2}), Match::Yes);
    EXPECT_EQ(asks(draw, Match::No, {0, 1, 2}), Match::No);
    EXPECT_EQ(asks(draw, Match::Yes, {4, 5, 6, 7, 8}), Match::No);
    EXPECT_EQ(asks(draw, Match::Yes, {}), Match::Unknown);
    EXPECT_EQ(asks(draw, Match::Unknown, {2}), Match::Unknown);
    EXPECT_EQ(asks(filtersOf("Event$ BeginPhase | Phase$ Main | Skip$ True"), Match::No, {9}), Match::Yes);
    EXPECT_EQ(asks(filtersOf("Event$ BeginPhase | Phase$ SomeStep | Skip$ True"), Match::No, {4}), Match::Unknown);
    EXPECT_EQ(asks(filtersOf("Event$ GainLife | ValidPlayer$ Player.Opponent"), Match::Yes, {}), Match::No);
}

TEST(LineFilters, AMoveIsAboutTheCardWhateverZoneItIsIn)
{
    LineEvent event;
    event.moves = true;
    EXPECT_EQ(onCreature(filtersOf("Event$ Moved | Destination$ Battlefield | ValidCard$ Creature"), true, event),
              Match::Yes);
    EXPECT_EQ(onCreature(filtersOf("Event$ Moved | Destination$ Battlefield | ValidLKI$ Land"), true, event),
              Match::No);
    // One word of the filter can't be answered: a card the other words reject is still left alone.
    EXPECT_EQ(onCreature(filtersOf("Event$ Moved | ValidCard$ Creature.someUnknownWord"), true, event), Match::Unknown);
    EXPECT_EQ(onCreature(filtersOf("Event$ Moved | ValidCard$ Land.someUnknownWord"), true, event), Match::No);
    const LineFilters self = filtersOf("Event$ Moved | ValidCard$ Card.Self");
    event.subjectIsHolder = Match::No;
    EXPECT_EQ(self.matches(QStringLiteral("Battlefield"), event), Match::No);
    event.subject = LineEvent::Subject::Unnamed;
    EXPECT_EQ(self.matches(QStringLiteral("Battlefield"), event), Match::No);
    EXPECT_EQ(filtersOf("Event$ Moved | ValidCard$ Creature").matches(QStringLiteral("Battlefield"), event),
              Match::Unknown);
}

TEST(LineFilters, DamageIsAskedAboutItsSourceItsVictimAndCombat)
{
    const auto card = [](bool yours, const char *type) {
        return [yours, type]() {
            CardFacts facts = creatureOf(yours);
            facts.types = QStringList{QString::fromLatin1(type)};
            return facts;
        };
    };
    LineEvent toPlayer;
    toPlayer.subject = LineEvent::Subject::Player;
    toPlayer.subjectIsYours = Match::Yes;
    LineEvent toCard;
    const QString here = QStringLiteral("Battlefield");

    const LineFilters mine = filtersOf("Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ "
                                       "Card.YouCtrl,Emblem.YouCtrl | ValidTarget$ Opponent,Permanent.OppCtrl");
    EXPECT_EQ(mine.matches(here, toPlayer, {}, card(true, "Creature")), Match::No); // you are no opponent
    toPlayer.subjectIsYours = Match::No;
    EXPECT_EQ(mine.matches(here, toPlayer, {}, card(true, "Creature")), Match::Yes);
    EXPECT_EQ(mine.matches(here, toPlayer, {}, card(false, "Creature")), Match::No);
    EXPECT_EQ(mine.matches(here, toPlayer), Match::Unknown); // the source isn't known
    EXPECT_EQ(mine.matches(here, toCard, card(false, "Creature"), card(true, "Creature")), Match::Yes);
    EXPECT_EQ(mine.matches(here, toCard, card(true, "Creature"), card(true, "Creature")), Match::No);
    EXPECT_EQ(mine.matches(here, toCard, {}, card(true, "Creature")), Match::Unknown);

    const LineFilters combat = filtersOf("Event$ DamageDone | IsCombat$ True | ValidTarget$ Creature");
    EXPECT_EQ(combat.matches(here, toCard, card(true, "Creature")), Match::No);
    toCard.combat = true;
    EXPECT_EQ(combat.matches(here, toCard, card(true, "Creature")), Match::Yes);
    EXPECT_EQ(combat.matches(here, toPlayer), Match::No);
    EXPECT_EQ(filtersOf("Event$ DamageDone | IsCombat$ False").matches(here, toCard, card(true, "Creature")),
              Match::No);
}

TEST(LineFilters, DamageWordsOnlyAnEffectKnowsAreNotAnswered)
{
    LineEvent toCard;
    const auto creature = []() { return creatureOf(true); };
    for (const char *line :
         {"Event$ DamageDone | ValidSource$ Card.EffectSource", "Event$ DamageDone | ValidTarget$ Card.EffectSource",
          "Event$ DamageDone | ValidSource$ Card.IsRemembered",
          "Event$ DamageDone | ValidTarget$ Creature.IsRemembered",
          "Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard"}) {
        EXPECT_EQ(filtersOf(line).matches({}, toCard, creature, creature), Match::Unknown) << line;
    }
    LineEvent toPlayer;
    toPlayer.subject = LineEvent::Subject::Player;
    toPlayer.subjectIsYours = Match::Yes;
    EXPECT_EQ(filtersOf("Event$ DamageDone | ValidTarget$ Player.IsRemembered").matches({}, toPlayer), Match::Unknown);
    EXPECT_EQ(filtersOf("Event$ DamageDone | ValidTarget$ Creature").matches({}, toPlayer), Match::No);
}

TEST(LineFilters, ARedSourceIsASourceThatIsRed)
{
    EXPECT_EQ(LineFilters::readColorSources(QStringLiteral("Card.RedSource+YouCtrl,Card.Other+BlueSource")),
              QStringLiteral("Card.Red+YouCtrl,Card.Other+Blue"));
}
