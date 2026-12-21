// T6U-TRIGGER-A: trigger parameters and trigger selectors no earlier slice owned.
// Scripts are made-up cards written in Forge's script syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const char *mode)
{
    return TriggerSpec::parse(ScriptAbility::parse(QStringLiteral("Mode$ ") + QString::fromLatin1(mode)));
}

const TriggerEventRule *ruleFor(TriggerSpec::Event event)
{
    return TriggerModeRegistry::instance().ruleFor(event);
}
} // namespace

TEST(T6uTriggerA, ExcludedOriginsComplementsOrigin)
{
    // ExcludedOrigins$: the card must not move from these zones, the mirror of Origin$. Destination$ Battlefield makes
    // it an Enters trigger, whose origin is usually not written at all.
    const TriggerSpec spec = specOf(
        "ChangesZone | ExcludedOrigins$ Graveyard,Exile | Destination$ Battlefield | ValidCard$ Card | Execute$ X");
    EXPECT_EQ(spec.unsupported, QStringList{});
    EXPECT_EQ(spec.excludedOrigins, (QStringList{"grave", "rfg"}));
    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::Entered);
    ASSERT_NE(rule, nullptr);
    TriggerContext ctx;
    ctx.originZone = QStringLiteral("hand");
    ctx.destinationZone = QStringLiteral("table");
    EXPECT_TRUE(rule->matches(spec, ctx));
    ctx.originZone = QStringLiteral("grave");
    EXPECT_FALSE(rule->matches(spec, ctx));
    ctx.originZone = QStringLiteral("rfg");
    EXPECT_FALSE(rule->matches(spec, ctx));
    // A zone the server has no name for keeps the trigger manual.
    const TriggerSpec bad = specOf("ChangesZone | ExcludedOrigins$ Nowhere | Destination$ Battlefield | "
                                   "ValidCard$ Card | Execute$ X");
    EXPECT_TRUE(bad.unsupported.contains(QStringLiteral("trigger-zone:ExcludedOrigins.Nowhere")));
}

TEST(T6uTriggerA, FirstCombatLimitsAttacksAndDeclared)
{
    // FirstCombat$ True: only the turn's first combat phase, read from the offer's combat count.
    const TriggerSpec attacks = specOf("Attacks | ValidCard$ Creature.YouCtrl | FirstCombat$ True | Execute$ X");
    EXPECT_EQ(attacks.unsupported, QStringList{});
    EXPECT_TRUE(attacks.attacks.firstCombat);
    const TriggerEventRule *attackRule = ruleFor(TriggerSpec::Event::Attacks);
    ASSERT_NE(attackRule, nullptr);
    TriggerContext ctx;
    ctx.facts.typesKnown = true;
    ctx.facts.types = {QStringLiteral("Creature")};
    ctx.facts.youControl = true;
    ctx.firstCombat = true;
    EXPECT_TRUE(attackRule->matches(attacks, ctx));
    ctx.firstCombat = false;
    EXPECT_FALSE(attackRule->matches(attacks, ctx));

    // The batch mode reads it too.
    const TriggerSpec declared = specOf("AttackersDeclared | FirstCombat$ True | Execute$ X");
    EXPECT_EQ(declared.unsupported, QStringList{});
    const TriggerEventRule *declaredRule = ruleFor(TriggerSpec::Event::AttackersDeclared);
    ASSERT_NE(declaredRule, nullptr);
    ctx.firstCombat = true;
    EXPECT_TRUE(declaredRule->matches(declared, ctx));
    ctx.firstCombat = false;
    EXPECT_FALSE(declaredRule->matches(declared, ctx));

    // False is no restriction; any other word stays manual.
    EXPECT_TRUE(specOf("Attacks | ValidCard$ Card | FirstCombat$ False | Execute$ X").unsupported.isEmpty());
    EXPECT_TRUE(specOf("Attacks | ValidCard$ Card | FirstCombat$ Sometimes | Execute$ X")
                    .unsupported.contains(QStringLiteral("trigger-param:Attacks.FirstCombat")));
}

TEST(T6uTriggerA, AbilityCastReadsBareSpellAndActivatedForms)
{
    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::AbilityActivated);
    ASSERT_NE(rule, nullptr);
    TriggerContext ctx;
    ctx.facts.youControl = true;

    // `SpellAbility` alone: a spell ability is never a mana ability.
    const TriggerSpec spell = specOf("AbilityCast | ValidActivatingPlayer$ You | ValidSA$ SpellAbility | Execute$ X");
    EXPECT_EQ(spell.unsupported, QStringList{});
    ctx.activationKinds = {QStringLiteral("ManaAbility")};
    EXPECT_FALSE(rule->matches(spell, ctx));
    ctx.activationKinds = {QStringLiteral("TapCost")};
    EXPECT_TRUE(rule->matches(spell, ctx));

    // `Activated` alone: any activated ability, mana abilities included (like no ValidSA$).
    const TriggerSpec any = specOf("AbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated | Execute$ X");
    EXPECT_EQ(any.unsupported, QStringList{});
    ctx.activationKinds = {QStringLiteral("ManaAbility")};
    EXPECT_TRUE(rule->matches(any, ctx));

    // `Activated.OppCtrl`: the activating player is the ability's controller, not the watcher's.
    const TriggerSpec opponent =
        specOf("AbilityCast | ValidActivatingPlayer$ Opponent | ValidSA$ Activated.OppCtrl | Execute$ X");
    EXPECT_EQ(opponent.unsupported, QStringList{});
    ctx.facts.youControl = false;
    ctx.activationKinds = {};
    EXPECT_TRUE(rule->matches(opponent, ctx));
    ctx.facts.youControl = true;
    EXPECT_FALSE(rule->matches(opponent, ctx));

    // A named activated kind the server does not track stays manual.
    EXPECT_TRUE(specOf("AbilityCast | ValidCard$ Card.Self | ValidSA$ Activated.Outlast | Execute$ X")
                    .unsupported.contains(QStringLiteral("trigger-param:AbilityCast.ValidSA")));
}
