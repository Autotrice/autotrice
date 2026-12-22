// T8-049: trigger event objects (scope table), the smaller keys. The Triggered* card and player words are
// answered from one table (triggerScopeForEvent): each trigger mode says which TriggerEventRecord field it fills.
// These tests read the table directly and then the API forms that depend on it. Scripts are made-up cards.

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

bool refusedWith(const AbilitySupport &s, const char *reason)
{
    return s.reasons.contains(QString::fromLatin1(reason));
}

const char *kAttacks = "Mode$ Attacks | ValidCard$ Card.Self | Execute$ Trig";
const char *kCounterAdded = "Mode$ CounterAddedOnce | ValidCard$ Card.Self | CounterType$ P1P1 | Execute$ Trig";
const char *kCounterTypeAddedAll = "Mode$ CounterTypeAddedAll | ValidObject$ Card.Self | Execute$ Trig";
const char *kUnattached = "Mode$ Unattached | ValidAttachment$ Card.Self | Execute$ Trig";
const char *kSearchedLibrary = "Mode$ SearchedLibrary | ValidPlayer$ Player.Opponent | Execute$ Trig";
const char *kAbilityCast = "Mode$ AbilityCast | ValidCard$ Card.Self | Execute$ Trig";
const char *kSpellCast = "Mode$ SpellCast | ValidCard$ Card | Execute$ Trig";
const char *kDamageCard = "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Creature | Execute$ Trig";
const char *kDamagePlayer = "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ Trig";
const char *kDies = "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                    "Execute$ Trig";

} // namespace

// -------------------------------------------------------------------------------------------------- the scope table

TEST(TriggerEventScopeTable, AttackAndCounterEventsFillTheEventCard)
{
    // The subject of an Attacks offer is the attacking creature: the record keeps it as the event card.
    const TriggerScope attacks = triggerScopeFor(TriggerSpec::Event::Attacks);
    EXPECT_TRUE(attacks.readsTriggeredCard());
    EXPECT_TRUE(attacks.hasTriggeredAttacker);
    // A counter change's subject is the permanent the counters went on.
    for (const TriggerSpec::Event event :
         {TriggerSpec::Event::CounterAddedOnce, TriggerSpec::Event::CounterAdded,
          TriggerSpec::Event::CounterRemovedOnce, TriggerSpec::Event::CounterRemoved}) {
        EXPECT_TRUE(triggerScopeFor(event).readsTriggeredCard());
    }
    // An unattached attachment is the subject too (it may have stayed on the battlefield).
    EXPECT_TRUE(triggerScopeFor(TriggerSpec::Event::Unattached).readsTriggeredCard());
    // A library search is about the searching player, so TriggeredPlayer names them.
    EXPECT_TRUE(triggerScopeFor(TriggerSpec::Event::SearchedLibrary).hasTriggeredPlayer);
}

TEST(TriggerEventScopeTable, EachModeStillSaysWhatItDoesNotFill)
{
    // The table is per mode: a counter change names no player and a search names no card.
    EXPECT_FALSE(triggerScopeFor(TriggerSpec::Event::CounterAddedOnce).hasTriggeredPlayer);
    EXPECT_FALSE(triggerScopeFor(TriggerSpec::Event::SearchedLibrary).hasTriggeredCard);
    // A damage trigger keeps its own objects.
    const TriggerScope damage = triggerScopeFor(TriggerSpec::Event::DamageDone);
    EXPECT_TRUE(damage.hasTriggeredTargetCard);
    EXPECT_TRUE(damage.hasTriggeredTarget);
}

// --------------------------------------------------------------------------------------- the forms they answer

TEST(TriggerEventObjects, TheUnattachedCardIsReadByTheSmallerKeys)
{
    // Tap / Pump / PutCounter read the event card through the offer's record.
    EXPECT_TRUE(joined(check(kUnattached, "DB$ Tap | Defined$ TriggeredObjectLKICopy")).isEmpty())
        << joined(check(kUnattached, "DB$ Tap | Defined$ TriggeredObjectLKICopy")).toStdString();
    EXPECT_TRUE(check(kUnattached, "DB$ Pump | Defined$ TriggeredObjectLKICopy | NumDef$ 1").supported);
    EXPECT_TRUE(check(kUnattached, "DB$ PutCounter | Defined$ TriggeredObjectLKICopy | CounterType$ P1P1 | "
                                   "CounterNum$ 1")
                    .supported);
    // Destroy and SacrificeAll read the same record.
    EXPECT_TRUE(check(kUnattached, "DB$ Destroy | Defined$ TriggeredObjectLKICopy").supported);
    EXPECT_TRUE(check(kUnattached, "DB$ SacrificeAll | Defined$ TriggeredObjectLKICopy").supported);
}

TEST(TriggerEventObjects, TheCounteredPermanentIsReadBySacrificeAll)
{
    // CounterAddedOnce / CounterTypeAddedAll share the same event: its subject is the permanent.
    EXPECT_TRUE(check(kCounterAdded, "DB$ SacrificeAll | Defined$ TriggeredObjectLKICopy").supported);
    EXPECT_TRUE(check(kCounterTypeAddedAll, "DB$ Tap | Defined$ TriggeredObjectLKICopy").supported);
    EXPECT_TRUE(check(kCounterAdded, "DB$ PutCounter | Defined$ TriggeredObjectLKICopy | CounterType$ P1P1 | "
                                     "CounterNum$ 1")
                    .supported);
}

TEST(TriggerEventObjects, TheAttackingCreatureIsReadByDestroy)
{
    EXPECT_TRUE(check(kAttacks, "DB$ Destroy | Defined$ TriggeredObjectLKICopy").supported);
    EXPECT_TRUE(check(kAttacks, "DB$ Tap | Defined$ TriggeredObjectLKICopy").supported);
}

TEST(TriggerEventObjects, TheSearchingPlayerIsReadByThePlayerKeys)
{
    // Ob Nixilis, Unshackled / River Song: whenever a player searches, that player loses life and sacrifices.
    EXPECT_TRUE(check(kSearchedLibrary, "DB$ LoseLife | Defined$ TriggeredPlayer | LifeAmount$ 1").supported);
    EXPECT_TRUE(check(kSearchedLibrary, "DB$ Sacrifice | Defined$ TriggeredPlayer | SacValid$ Creature").supported);
    EXPECT_TRUE(check(kSearchedLibrary, "DB$ DealDamage | Defined$ TriggeredPlayer | NumDmg$ 1").supported);
    // The search fills no card: TriggeredCard stays manual.
    EXPECT_FALSE(check(kSearchedLibrary, "DB$ Tap | Defined$ TriggeredObjectLKICopy").supported);
}

TEST(TriggerEventObjects, AnActivatedAbilityTokenCanBeCountered)
{
    // Imprison: when an ability is activated, counter it. The offer's record.spell is the ability token.
    EXPECT_TRUE(check(kAbilityCast, "DB$ Counter | Defined$ TriggeredSpellAbility").supported);
    // A trigger that puts no ability on the stack keeps it manual.
    EXPECT_FALSE(check(kDies, "DB$ Counter | Defined$ TriggeredSpellAbility").supported);
}

// -------------------------------------------------------------------------------------------- the larger keys

TEST(TriggerEventObjects, TheLargerKeysKeepTheirOwnGates)
{
    // TriggeredSpellAbilityTargets is filled by a spell cast, not by a permanent's counter trigger.
    EXPECT_TRUE(check(kSpellCast, "DB$ Untap | Defined$ TriggeredSpellAbilityTargets").supported);
    EXPECT_FALSE(check(kCounterAdded, "DB$ Untap | Defined$ TriggeredSpellAbilityTargets").supported);
    // A spell's targets are read by Dig through the player reader.
    EXPECT_TRUE(check(kDamagePlayer, "DB$ Dig | Defined$ TriggeredTarget | DigNum$ 2").supported);
}

TEST(TriggerEventObjects, KnownManualKeysArePinned)
{
    // PutCounter reads the damaged permanent of a damage trigger.
    EXPECT_TRUE(
        check(kDamageCard, "DB$ PutCounter | Defined$ TriggeredTarget | CounterType$ P1P1 | CounterNum$ 1").supported);
    // The spell's targets reach Pump through the same record.
    EXPECT_TRUE(check(kSpellCast, "DB$ Pump | Defined$ TriggeredSpellAbilityTargets | NumDef$ 1").supported);
    // A spell-cast trigger also names the spell itself.
    EXPECT_TRUE(check(kSpellCast, "DB$ ChangeTargets | Defined$ TriggeredSpellAbility").supported);
    // TwoPiles reads its player words through the shared reader: an attack trigger names the defending player,
    // not a plain TriggeredPlayer, so the first form stays manual and the second is read.
    EXPECT_FALSE(check(kAttacks, "DB$ TwoPiles | Defined$ TriggeredPlayer | Separator$ You | Chooser$ TriggeredPlayer")
                     .supported);
    EXPECT_TRUE(check(kAttacks, "DB$ TwoPiles | Defined$ You | Separator$ TriggeredDefendingPlayer").supported);
    // #2397 made Bookkeeping a card-Defined$ reader gated on the trigger record: the damage source is in it, an
    // attacker is not.
    EXPECT_TRUE(check(kDamageCard, "DB$ Bookkeeping | Defined$ TriggeredSourceLKICopy").supported);
    EXPECT_FALSE(check(kDamageCard, "DB$ Bookkeeping | Defined$ TriggeredAttackerLKICopy").supported);
}
