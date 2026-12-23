// t8-248: trigger parameters, smaller keys (part 3 of 5): Taps reads `Attacker$` (whether the tap was the declaration
// of an attacker) and the `+Active` / `+!Active` qualifier of `ValidPlayer$`; TapsForMana reads `Activator$`'s turn
// relation; SpellCast reads `IsSingleTarget$` from the target event even without `TargetsValid$`; and
// `ConditionCheckSVar$` on a trigger is not read as the intervening-if gate. The keys this part cannot judge
// (Shuffled's ShuffleFromEffect$, SpellCast's CanTargetOtherCondition$) keep their reasons. Scripts are made-up cards
// in Forge syntax; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec parseTrigger(const char *line)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

bool hasModeReason(const TriggerSpec &spec, const QString &key)
{
    return spec.unsupported.contains(QStringLiteral("trigger-param:") + spec.mode + QLatin1Char('.') + key);
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

const TriggerEventRule *ruleFor(TriggerSpec::Event event)
{
    return TriggerModeRegistry::instance().ruleFor(event);
}

} // namespace

// Rhoda, Geist Avenger / Verity Circle: `Attacker$ False` on a Taps trigger is "if it isn't being declared as an
// attacker". The tap the attacker declaration raises is marked as such; any other tap is not.
TEST(T8248TriggerParameters, TapsReadsAttacker)
{
    const TriggerSpec notAttacker = parseTrigger("Mode$ Taps | ValidCard$ Creature | Attacker$ False | Execute$ X");
    EXPECT_TRUE(notAttacker.supported()) << joined(notAttacker.unsupported).toStdString();
    EXPECT_EQ(notAttacker.tapAttacker, -1);

    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::Taps);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {QStringLiteral("Creature")};
    context.tappedAsAttacker = false;
    EXPECT_TRUE(rule->matches(notAttacker, context));
    context.tappedAsAttacker = true;
    EXPECT_FALSE(rule->matches(notAttacker, context));

    const TriggerSpec attacker = parseTrigger("Mode$ Taps | ValidCard$ Creature | Attacker$ True | Execute$ X");
    EXPECT_TRUE(attacker.supported()) << joined(attacker.unsupported).toStdString();
    EXPECT_EQ(attacker.tapAttacker, 1);
    context.tappedAsAttacker = true;
    EXPECT_TRUE(rule->matches(attacker, context));
    context.tappedAsAttacker = false;
    EXPECT_FALSE(rule->matches(attacker, context));

    // No Attacker$: either tap.
    const TriggerSpec any = parseTrigger("Mode$ Taps | ValidCard$ Creature | Execute$ X");
    EXPECT_EQ(any.tapAttacker, 0);
    EXPECT_TRUE(rule->matches(any, context));

    // A word the event cannot answer keeps its reason.
    const TriggerSpec bad = parseTrigger("Mode$ Taps | ValidCard$ Creature | Attacker$ Maybe | Execute$ X");
    EXPECT_TRUE(hasModeReason(bad, QStringLiteral("Attacker"))) << joined(bad.unsupported).toStdString();
}

// Price of Glory: `Activator$ Player.!Active` is the player who tapped, when it is not their turn. The event knows
// who tapped and whose turn it is.
TEST(T8248TriggerParameters, TapsForManaReadsActivatorTurnRelation)
{
    const TriggerSpec notActive =
        parseTrigger("Mode$ TapsForMana | ValidCard$ Land | Activator$ Player.!Active | Execute$ X");
    EXPECT_TRUE(notActive.supported()) << joined(notActive.unsupported).toStdString();
    EXPECT_EQ(notActive.playerActive, -1);

    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::TapsForMana);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {QStringLiteral("Land")};
    context.sourceTurnKnown = true;
    context.sourceIsTurnPlayer = false;
    EXPECT_TRUE(rule->matches(notActive, context));
    context.sourceIsTurnPlayer = true;
    EXPECT_FALSE(rule->matches(notActive, context));
    // An unknown turn relation never matches.
    context.sourceTurnKnown = false;
    EXPECT_FALSE(rule->matches(notActive, context));

    const TriggerSpec active =
        parseTrigger("Mode$ TapsForMana | ValidCard$ Land | Activator$ Player.Active | Execute$ X");
    EXPECT_TRUE(active.supported()) << joined(active.unsupported).toStdString();
    EXPECT_EQ(active.playerActive, 1);
    context.sourceTurnKnown = true;
    context.sourceIsTurnPlayer = true;
    EXPECT_TRUE(rule->matches(active, context));
    context.sourceIsTurnPlayer = false;
    EXPECT_FALSE(rule->matches(active, context));

    // The plain words still narrow by controller.
    const TriggerSpec you = parseTrigger("Mode$ TapsForMana | ValidCard$ Land | Activator$ You | Execute$ X");
    EXPECT_TRUE(you.supported()) << joined(you.unsupported).toStdString();
    context.facts.youControl = true;
    EXPECT_TRUE(rule->matches(you, context));
    context.facts.youControl = false;
    EXPECT_FALSE(rule->matches(you, context));
}

// Grip of Chaos: `IsSingleTarget$ True` without `TargetsValid$` waits for the target event, which says the spell
// could take no other target.
TEST(T8248TriggerParameters, SpellCastReadsIsSingleTargetWithoutTargetsValid)
{
    const TriggerSpec spec = parseTrigger("Mode$ SpellCast | IsSingleTarget$ True | Execute$ X");
    EXPECT_TRUE(spec.supported()) << joined(spec.unsupported).toStdString();
    EXPECT_TRUE(spec.singleTarget);
    EXPECT_FALSE(spec.hasTargetsValid);

    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.spellTargetEvent = true;
    context.spellOnlyTarget = true;
    EXPECT_TRUE(rule->matches(spec, context));
    // A spell that could still take another target stays manual.
    context.spellOnlyTarget = false;
    EXPECT_FALSE(rule->matches(spec, context));
    // The cast event itself is not a target event.
    context.spellOnlyTarget = true;
    context.spellTargetEvent = false;
    EXPECT_FALSE(rule->matches(spec, context));
    // Once per spell: an earlier target means the trigger was already offered.
    context.spellTargetEvent = true;
    context.priorTargets.append(SpellTargetFacts{});
    EXPECT_FALSE(rule->matches(spec, context));

    // Only `True` is read.
    const TriggerSpec bad = parseTrigger("Mode$ SpellCast | IsSingleTarget$ False | Execute$ X");
    EXPECT_TRUE(hasModeReason(bad, QStringLiteral("IsSingleTarget"))) << joined(bad.unsupported).toStdString();
}

// `ConditionCheckSVar$` is judged when the trigger resolves. Read as the gate, a count that fails at first but would
// hold by then would stop the offer, so the trigger stays manual, with or without a compare (#2697).
TEST(T8248TriggerParameters, ConditionCheckSVarIsNotReadAsTheGate)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | ConditionCheckSVar$ RaidTest | "
        "Execute$ X");
    EXPECT_FALSE(spec.gate.conditional);
    EXPECT_FALSE(spec.gate.hasSVarCheck);
    EXPECT_TRUE(hasModeReason(spec, QStringLiteral("ConditionCheckSVar"))) << joined(spec.unsupported).toStdString();

    const TriggerSpec ge2 = parseTrigger("Mode$ SpellCast | ConditionCheckSVar$ RaidTest | "
                                         "ConditionSVarCompare$ GE2 | Execute$ X");
    EXPECT_FALSE(ge2.gate.hasSVarCheck);
    EXPECT_TRUE(hasModeReason(ge2, QStringLiteral("ConditionCheckSVar"))) << joined(ge2.unsupported).toStdString();
    EXPECT_TRUE(hasModeReason(ge2, QStringLiteral("ConditionSVarCompare"))) << joined(ge2.unsupported).toStdString();

    // The trigger's own intervening-if is still the gate, and the condition beside it keeps its reason.
    const TriggerSpec both =
        parseTrigger("Mode$ SpellCast | CheckSVar$ Other | ConditionCheckSVar$ RaidTest | Execute$ X");
    EXPECT_TRUE(both.gate.hasSVarCheck);
    EXPECT_EQ(both.gate.svarName, QStringLiteral("Other"));
    EXPECT_TRUE(hasModeReason(both, QStringLiteral("ConditionCheckSVar"))) << joined(both.unsupported).toStdString();
}

// Psychogenic Probe: `ShuffleFromEffect$ True` needs the Shuffled event to say whether a spell or ability caused the
// shuffle, which it does not record.
TEST(T8248TriggerParameters, ShuffledShuffleFromEffectStaysManual)
{
    const TriggerSpec spec =
        parseTrigger("Mode$ Shuffled | ValidPlayer$ Player | ShuffleFromEffect$ True | Execute$ X");
    EXPECT_TRUE(hasModeReason(spec, QStringLiteral("ShuffleFromEffect"))) << joined(spec.unsupported).toStdString();
    // The bare trigger is read.
    const TriggerSpec plain = parseTrigger("Mode$ Shuffled | ValidPlayer$ Player | Execute$ X");
    EXPECT_TRUE(plain.supported()) << joined(plain.unsupported).toStdString();
}

// Beamsplitter Mage: `CanTargetOtherCondition$` asks whether the spell could target something else, a legal-target
// query the cast event does not answer.
TEST(T8248TriggerParameters, SpellCastCanTargetOtherConditionStaysManual)
{
    const TriggerSpec spec = parseTrigger("Mode$ SpellCast | CanTargetOtherCondition$ Creature.YouCtrl | Execute$ X");
    EXPECT_TRUE(hasModeReason(spec, QStringLiteral("CanTargetOtherCondition")))
        << joined(spec.unsupported).toStdString();
}
