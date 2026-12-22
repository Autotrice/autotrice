// t8-138: trigger player or card predicates tied to an enchanting Curse or a player's counters/lands.
// Uses made-up scripts only: the shared player reader now answers Player.EnchantedBy, Player.IsRemembered,
// Player.withMoreLandsThanYou and Player.counters_<compare>_<type> for event triggers that can supply the fact.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

const TriggerMode *modeOf(const char *name)
{
    return TriggerModeRegistry::instance().find(QString::fromLatin1(name));
}

bool damageRuleMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    const TriggerMode *mode = modeOf("DamageDone");
    return mode && !mode->events.isEmpty() && mode->events[0].matches(spec, context);
}

bool drawnRuleMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    const TriggerMode *mode = modeOf("Drawn");
    return mode && !mode->events.isEmpty() && mode->events[0].matches(spec, context);
}

CardFacts creatureFacts()
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    return facts;
}

TriggerContext damageContext()
{
    TriggerContext context;
    context.facts = creatureFacts();
    context.damageToPlayer = true;
    return context;
}

} // namespace

// A Curse's damage trigger names the player it enchants: the damaged player is that one.
TEST(T8_138TriggerPlayerPredicate, EnchantedByDamageTarget)
{
    const TriggerSpec spec =
        specOf("Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Player.EnchantedBy | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
    EXPECT_TRUE(spec.damageDone.target.enchantedBy);

    TriggerContext context = damageContext();
    EXPECT_FALSE(damageRuleMatches(spec, context));
    context.damageTargetEnchantedBy = true;
    EXPECT_TRUE(damageRuleMatches(spec, context));

    // A card target is not the enchanted player: the player alternative only judges player damage.
    context.damageToPlayer = false;
    EXPECT_FALSE(damageRuleMatches(spec, context));
}

// The damaged player controls more lands than the trigger's controller.
TEST(T8_138TriggerPlayerPredicate, MoreLandsThanYouDamageTarget)
{
    const TriggerSpec spec =
        specOf("Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Player.withMoreLandsThanYou | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
    EXPECT_TRUE(spec.damageDone.target.moreLandsThanYou);

    TriggerContext context = damageContext();
    EXPECT_FALSE(damageRuleMatches(spec, context));
    context.damageTargetMoreLandsThanYou = true;
    EXPECT_TRUE(damageRuleMatches(spec, context));

    // The Opponent spelling is the same property (the comparison already excludes you).
    const TriggerSpec opponent =
        specOf("Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Opponent.withMoreLandsThanYou | Execute$ X");
    EXPECT_TRUE(opponent.unsupported.isEmpty()) << opponent.unsupported.join(',').toStdString();
    EXPECT_TRUE(opponent.damageDone.target.moreLandsThanYou);
}

// A player counter comparison: counters_EQ0_Contract is "no contract counters", counters_GE1_Contract "at least one".
TEST(T8_138TriggerPlayerPredicate, CounterCompareDamageTarget)
{
    const TriggerSpec none =
        specOf("Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Player.counters_EQ0_Contract | Execute$ X");
    EXPECT_TRUE(none.unsupported.isEmpty()) << none.unsupported.join(',').toStdString();
    EXPECT_TRUE(none.damageDone.target.hasCounterCompare);
    EXPECT_EQ(none.damageDone.target.counterType, QStringLiteral("Contract"));

    TriggerContext context = damageContext();
    EXPECT_FALSE(damageRuleMatches(none, context)) << "an unknown counter count never matches";
    context.damageTargetCountersKnown = true;
    context.damageTargetCounters.insert(QStringLiteral("Contract"), 1);
    EXPECT_FALSE(damageRuleMatches(none, context));
    context.damageTargetCounters[QStringLiteral("Contract")] = 0;
    EXPECT_TRUE(damageRuleMatches(none, context));

    const TriggerSpec some =
        specOf("Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Player.counters_GE1_Contract | Execute$ X");
    EXPECT_TRUE(some.unsupported.isEmpty()) << some.unsupported.join(',').toStdString();
    EXPECT_TRUE(damageRuleMatches(some, context) == false);
    context.damageTargetCounters[QStringLiteral("Contract")] = 2;
    EXPECT_TRUE(damageRuleMatches(some, context));

    // Another counter kind does not count: a missing entry is zero.
    context.damageTargetCounters.clear();
    context.damageTargetCounters.insert(QStringLiteral("Poison"), 3);
    EXPECT_FALSE(damageRuleMatches(some, context));
    EXPECT_TRUE(damageRuleMatches(none, context));
}

// A delayed trigger of an Effect: the damaged player is one the effect remembered.
TEST(T8_138TriggerPlayerPredicate, RememberedDamageTarget)
{
    const TriggerSpec spec =
        specOf("Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Player.IsRemembered | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
    EXPECT_TRUE(spec.damageDone.target.isRemembered);

    TriggerContext context = damageContext();
    EXPECT_FALSE(damageRuleMatches(spec, context));
    context.damageTargetIsRemembered = true;
    EXPECT_TRUE(damageRuleMatches(spec, context));
}

// The Curse's draw trigger reads whose card was drawn: Card.OwnedBy Player.EnchantedBy.
TEST(T8_138TriggerPlayerPredicate, DrawnCardOwnedByEnchantedPlayer)
{
    const TriggerSpec spec =
        specOf("Mode$ Drawn | ValidCard$ Card.OwnedBy Player.EnchantedBy | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();

    TriggerContext context;
    EXPECT_FALSE(drawnRuleMatches(spec, context));
    context.subjectIsEnchantedPlayer = true;
    EXPECT_TRUE(drawnRuleMatches(spec, context));
}

// A player property no fact answers still keeps the trigger manual, with its reason.
TEST(T8_138TriggerPlayerPredicate, UnreadPlayerPropertyStaysManual)
{
    const TriggerSpec spec =
        specOf("Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Player.SomeUnreadProperty | Execute$ X");
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-valid:ValidTarget.Player.SomeUnreadProperty")))
        << spec.unsupported.join(',').toStdString();
}
