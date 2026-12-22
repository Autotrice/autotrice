// T8-059: trigger event objects (scope table), the smaller keys, part 1. Each trigger mode says in one table
// (triggerScopeForEvent) which TriggerEventRecord fields it fills; these tests read that table for the modes this
// slice adds and then the API forms that depend on it. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

AbilitySupport check(const char *trigger, const char *link)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(QString::fromLatin1(trigger)));
    face.svars.insert("Trig", QString::fromLatin1(link));
    return checkSupport(face).abilities[0];
}

QString joined(const AbilitySupport &s)
{
    return s.reasons.join(QStringLiteral(", "));
}

const char *kMutates = "Mode$ Mutates | ValidCard$ Card.Self | Execute$ Trig";
const char *kSaddled = "Mode$ Saddled | ValidCrew$ Card.Self | Execute$ Trig";
const char *kBecomesSaddled = "Mode$ BecomesSaddled | ValidSaddled$ Card.Self | Execute$ Trig";
const char *kCrewed = "Mode$ Crewed | ValidCrew$ Card.Self | Execute$ Trig";
const char *kSpellCast = "Mode$ SpellCast | ValidCard$ Card | Execute$ Trig";
const char *kLandPlayed = "Mode$ LandPlayed | ValidCard$ Land | Execute$ Trig";
const char *kDrawn = "Mode$ Drawn | ValidCard$ Card | Execute$ Trig";
const char *kEntered = "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card | Execute$ Trig";
const char *kBlockedBy =
    "Mode$ AttackerBlockedByCreature | ValidCard$ Creature | ValidBlocker$ Card.Self | Execute$ Trig";
const char *kAttacks = "Mode$ Attacks | ValidCard$ Card.Self | Execute$ Trig";

} // namespace

// -------------------------------------------------------------------------------------------------- the scope table

TEST(TriggerEventScopeTableSmallerKeys, MutatesAndSaddleFillTheEventCard)
{
    // Mutates: the merged permanent is the subject, so its record card and last-known facts are there.
    const TriggerScope mutates = triggerScopeFor(TriggerSpec::Event::Mutates);
    EXPECT_TRUE(mutates.readsTriggeredCard());
    EXPECT_TRUE(mutates.hasTriggeredCardFacts);
    EXPECT_TRUE(mutates.hasTriggeredCardController);
    // Saddled: the Mount is the subject (the saddling creature is judged by ValidCrew$).
    for (const TriggerSpec::Event event : {TriggerSpec::Event::Saddled, TriggerSpec::Event::BecomesSaddled}) {
        const TriggerScope saddle = triggerScopeFor(event);
        EXPECT_TRUE(saddle.readsTriggeredCard());
        EXPECT_TRUE(saddle.hasTriggeredCardFacts);
    }
    // Crewed already answers the same way (the Vehicle is the subject).
    EXPECT_TRUE(triggerScopeFor(TriggerSpec::Event::Crewed).readsTriggeredCard());
}

TEST(TriggerEventScopeTableSmallerKeys, OwnerIsFilledWhereTheEventKnowsIt)
{
    // The events whose offer record carries the card's owner.
    for (const TriggerSpec::Event event : {TriggerSpec::Event::SpellCast, TriggerSpec::Event::LandPlayed,
                                           TriggerSpec::Event::Drawn, TriggerSpec::Event::Entered}) {
        EXPECT_TRUE(triggerScopeFor(event).hasTriggeredCardOwner);
    }
    // An attack trigger names no owner (the record has the attacker's controller, not its owner).
    EXPECT_FALSE(triggerScopeFor(TriggerSpec::Event::Attacks).hasTriggeredCardOwner);
}

// --------------------------------------------------------------------------------------- the forms they answer

TEST(TriggerEventObjectsSmallerKeys, TheMutatedPermanentIsReadByTheCounterKeys)
{
    for (const char *form : {"DB$ PutCounter | Defined$ TriggeredCardLKICopy | CounterType$ P1P1 | CounterNum$ 1",
                             "DB$ PutCounter | Defined$ TriggeredCard | CounterType$ P1P1 | CounterNum$ 1"}) {
        const AbilitySupport s = check(kMutates, form);
        EXPECT_TRUE(s.supported) << joined(s).toStdString();
    }
    // The stats of the merged card are kept as last-known facts.
    const AbilitySupport pump = check(kMutates, "DB$ Pump | Defined$ TriggeredCardLKICopy | NumAtt$ +1");
    EXPECT_TRUE(pump.supported) << joined(pump).toStdString();
}

TEST(TriggerEventObjectsSmallerKeys, TheSaddledMountIsReadByThePump)
{
    for (const char *trigger : {kSaddled, kBecomesSaddled}) {
        const AbilitySupport s = check(trigger, "DB$ Pump | Defined$ TriggeredCardLKICopy | KW$ Flying");
        EXPECT_TRUE(s.supported) << joined(s).toStdString();
    }
    // Crewed names the Vehicle the same way.
    const AbilitySupport crewed = check(kCrewed, "DB$ Pump | Defined$ TriggeredCardLKICopy | KW$ Flying");
    EXPECT_TRUE(crewed.supported) << joined(crewed).toStdString();
}

TEST(TriggerEventObjectsSmallerKeys, TheCardOwnerIsReadByThePlayerKeys)
{
    // Apple of Eden / Spiteful Visions / Brainstealer Dragon: the owner of the event card, as a player.
    EXPECT_TRUE(check(kSpellCast, "DB$ Draw | Defined$ TriggeredCardOwner | NumCards$ 1").supported);
    EXPECT_TRUE(check(kLandPlayed, "DB$ Draw | Defined$ TriggeredCardOwner | NumCards$ 1").supported);
    EXPECT_TRUE(check(kDrawn, "DB$ DealDamage | Defined$ TriggeredCardOwner | NumDmg$ 1").supported);
    EXPECT_TRUE(check(kEntered, "DB$ LoseLife | Defined$ TriggeredCardOwner | LifeAmount$ 1").supported);
    // A mode whose record names no owner keeps the form manual.
    EXPECT_FALSE(check(kAttacks, "DB$ DealDamage | Defined$ TriggeredCardOwner | NumDmg$ 1").supported);
}

TEST(TriggerEventObjectsSmallerKeys, BookkeepingResolvesTheTriggeredObjects)
{
    // Treefolk Mystic: destroy the Auras attached to the creature that blocked or was blocked.
    for (const char *link : {"DB$ Bookkeeping | Defined$ TriggeredAttacker | RememberObjects$ TriggeredAttacker",
                             "DB$ Bookkeeping | Defined$ TriggeredBlocker | RememberObjects$ TriggeredBlocker"}) {
        const AbilitySupport s = check(kBlockedBy, link);
        EXPECT_TRUE(s.supported) << joined(s).toStdString();
    }
}

// -------------------------------------------------------------------------------------------- negative pins

TEST(TriggerEventObjectsSmallerKeys, ModesThatDoNotFillTheRecordStayManual)
{
    // A player-only event names no card: the counter keys stay manual on it.
    EXPECT_FALSE(check("Mode$ LosesGame | ValidPlayer$ Player | Execute$ Trig",
                       "DB$ PutCounter | Defined$ TriggeredCardLKICopy | CounterType$ P1P1 | CounterNum$ 1")
                     .supported);
}
