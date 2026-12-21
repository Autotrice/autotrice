// T5B-TRIG-COMBAT-PARAMS (damage_done.cpp part): DamageAmount$ on DamageDone (a number, or TargetToughness) and on
// DamageDoneOnce (the batch's total). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

/// The DamageDone event rule the server offers damage triggers with.
const TriggerEventRule &damageRule()
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::DamageDone);
    EXPECT_NE(rule, nullptr);
    return *rule;
}

CardFacts creature(bool youControl = true, bool isSource = false)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    facts.youControl = youControl;
    facts.isSource = isSource;
    return facts;
}

/// A creature whose (current) power and toughness the server could read.
CardFacts creatureWithToughness(int toughness)
{
    CardFacts facts = creature();
    facts.powerKnown = true;
    facts.power = toughness;
    facts.toughness = toughness;
    return facts;
}

} // namespace

TEST(TrainT5bTrigCombatParamsDamageDone, EveryDamageAmountFormTheCorpusUsesParses)
{
    // Dragonborn Champion: DamageAmount$ GE5 on DamageDone.
    const TriggerSpec atLeast = specOf("Mode$ DamageDone | ValidSource$ Card.YouCtrl | ValidTarget$ Player | "
                                       "DamageAmount$ GE5 | Execute$ X");
    EXPECT_TRUE(atLeast.unsupported.isEmpty());
    EXPECT_EQ(atLeast.damageDone.amountCompare, QStringLiteral("GE"));
    EXPECT_EQ(atLeast.damageDone.amountOperand, 5);
    EXPECT_FALSE(atLeast.damageDone.amountTargetToughness);

    // Innocent Bystander and Spinneret and Spiderling: DamageDoneOnce with a DamageAmount.
    const TriggerSpec once = specOf("Mode$ DamageDoneOnce | ValidTarget$ Card.Self | DamageAmount$ GE3 | Execute$ X");
    EXPECT_TRUE(once.unsupported.isEmpty());
    EXPECT_TRUE(once.damageDone.once);
    EXPECT_TRUE(once.damageDone.amountJudgedOnTotal());
    EXPECT_FALSE(once.damageDone.amountMatches(2));
    EXPECT_TRUE(once.damageDone.amountMatches(3));
    EXPECT_TRUE(once.damageDone.amountMatches(4));

    // Taii Wakeen, Perfect Shot: DamageAmount$ EQTargetToughness on DamageDone.
    const TriggerSpec toughness = specOf("Mode$ DamageDone | ValidSource$ Card.YouCtrl | ValidTarget$ Creature | "
                                         "DamageAmount$ EQTargetToughness | CombatDamage$ False | Execute$ X");
    EXPECT_TRUE(toughness.unsupported.isEmpty());
    EXPECT_TRUE(toughness.damageDone.amountTargetToughness);
    EXPECT_FALSE(toughness.damageDone.amountJudgedOnTotal());
}

TEST(TrainT5bTrigCombatParamsDamageDone, UnreadableValuesStayManual)
{
    EXPECT_EQ(specOf("Mode$ DamageDone | ValidTarget$ Player | DamageAmount$ X | Execute$ X").unsupported,
              QStringList{"trigger-param:DamageDone.DamageAmount"});
    // No compare prefix is not an amount.
    EXPECT_EQ(specOf("Mode$ DamageDone | ValidTarget$ Player | DamageAmount$ 3 | Execute$ X").unsupported,
              QStringList{"trigger-param:DamageDone.DamageAmount"});
    // DamageDealtOnce and DamageAll judge totals of their own and stay manual.
    EXPECT_EQ(specOf("Mode$ DamageDealtOnce | ValidSource$ Card.Self | DamageAmount$ GE3 | Execute$ X").unsupported,
              QStringList{"trigger-param:DamageDealtOnce.DamageAmount"});
    EXPECT_EQ(specOf("Mode$ DamageAll | ValidSource$ Card | DamageAmount$ GE3 | Execute$ X").unsupported,
              QStringList{"trigger-param:DamageAll.DamageAmount"});
    // A target's toughness is one card's, not a batch's.
    EXPECT_EQ(specOf("Mode$ DamageDoneOnce | ValidTarget$ Card.Self | DamageAmount$ EQTargetToughness | Execute$ X")
                  .unsupported,
              QStringList{"trigger-param:DamageDoneOnce.DamageAmount"});
}

TEST(TrainT5bTrigCombatParamsDamageDone, TheCorpusTriggerLinesPassCheckSupport)
{
    for (const char *line :
         {"T:Mode$ DamageDoneOnce | ValidTarget$ Card.Self | DamageAmount$ GE3 | Execute$ TrigLife | "
          "TriggerZones$ Battlefield",
          "T:Mode$ DamageDone | ValidSource$ Card.YouCtrl | ValidTarget$ Creature | DamageAmount$ EQTargetToughness | "
          "CombatDamage$ False | Execute$ TrigLife | TriggerZones$ Battlefield"}) {
        const QString text = QStringLiteral("Name:Test Watcher\nManaCost:1\nTypes:Creature Human\nPT:1/1\n%1\n"
                                            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n")
                                 .arg(QLatin1String(line));
        const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
        ASSERT_EQ(support.abilities.size(), 1) << line;
        EXPECT_TRUE(support.abilities[0].supported)
            << line << ": " << support.abilities[0].reasons.join(", ").toStdString();
    }
}

TEST(TrainT5bTrigCombatParamsDamageDone, APlainDamageEventIsJudgedHitByHit)
{
    const TriggerSpec spec = specOf("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                                    "DamageAmount$ GE3 | Execute$ X");
    TriggerContext context;
    context.facts = creature(true, true);
    context.damageToPlayer = true;
    context.damageAmount = 2;
    EXPECT_FALSE(damageRule().matches(spec, context));
    context.damageAmount = 3;
    EXPECT_TRUE(damageRule().matches(spec, context));
}

TEST(TrainT5bTrigCombatParamsDamageDone, DamageDoneOnceLeavesTheTotalToTheOffer)
{
    const TriggerSpec spec = specOf("Mode$ DamageDoneOnce | ValidTarget$ Card.Self | DamageAmount$ GE3 | Execute$ X");
    TriggerContext context;
    context.facts = creature(false, false);
    context.damageTarget = creature(true, true);
    // One hit of a batch that may add up to 3: the offer checks the total once every hit is in.
    context.damageAmount = 2;
    EXPECT_TRUE(damageRule().matches(spec, context));
    // The other parameters still judge each hit.
    context.damageTarget.isSource = false;
    EXPECT_FALSE(damageRule().matches(spec, context));
}

TEST(TrainT5bTrigCombatParamsDamageDone, TargetToughnessComparesTheDamagedCardsToughness)
{
    const TriggerSpec spec = specOf("Mode$ DamageDone | ValidSource$ Card.YouCtrl | ValidTarget$ Creature | "
                                    "DamageAmount$ EQTargetToughness | Execute$ X");
    TriggerContext context;
    context.facts = creature(true, false);
    context.damageTarget = creatureWithToughness(3);
    context.damageAmount = 3;
    EXPECT_TRUE(damageRule().matches(spec, context));
    context.damageAmount = 2;
    EXPECT_FALSE(damageRule().matches(spec, context));

    // Unknown toughness (a `*/*` creature) or no card at all (a player) never matches.
    context.damageAmount = 3;
    context.damageTarget.powerKnown = false;
    EXPECT_FALSE(damageRule().matches(spec, context));
    context.damageTarget = creatureWithToughness(3);
    context.damageToPlayer = true;
    EXPECT_FALSE(damageRule().matches(spec, context));
}
