// T5B-TRIG-SPELL-PARAMS: the spell-shape parameters SpellCast, SpellAbilityCast and BecomesTarget read, and the ones
// they leave manual. `HasXManaCost$` is the printed {X}; `NoColoredMana$` / `SnowSpentForCardsColor$` read the mana
// paid; `ActivatorThisTurnCastEach$` counts every ValidCard$ alternative on its own; a BecomesTarget `ValidSource$
// Ability[.YouCtrl|.OppCtrl]` is judged by what the offer knows of the targeting stack object. Scripts are made-up
// cards in Forge's syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_provenance.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/trigger_spellcast.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

const TriggerEventRule *spellRule()
{
    return TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::SpellCast);
}

const TriggerEventRule *activationRule()
{
    return TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::AbilityActivated);
}

const TriggerEventRule *becomesTargetRule()
{
    return TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::BecomesTarget);
}

/// A BecomesTarget offer: a creature still on the battlefield is targeted by a spell (@p sourceIsSpell) or an
/// ability, controlled by the watcher's controller (@p sourceIsYou) or not.
TriggerContext targetingContext(bool sourceIsSpell, bool sourceIsYou)
{
    TriggerContext ctx;
    ctx.facts.typesKnown = true;
    ctx.facts.types = {QStringLiteral("Creature")};
    ctx.facts.isSource = true;
    ctx.facts.youControl = true;
    ctx.sourceKnown = true;
    ctx.sourceIsController = sourceIsYou;
    ctx.sourceIsSpell = sourceIsSpell;
    return ctx;
}

SpellFacts spell(const QStringList &types, const QStringList &colors = {}, bool youControl = true)
{
    SpellFacts facts;
    facts.card.typesKnown = true;
    facts.card.types = types;
    facts.card.youControl = youControl;
    facts.colorsKnown = true;
    facts.colors = colors;
    return facts;
}

QStringList reasonsOf(const QString &params)
{
    return specOf(params).unsupported;
}

} // namespace

TEST(TrigSpellParams, HasXManaCostReadsThePrintedX)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Permanent | HasXManaCost$ True | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.requiresXCost);

    const TriggerEventRule *rule = spellRule();
    ASSERT_NE(rule, nullptr);
    TriggerContext ctx;
    ctx.casterIsController = true;
    ctx.spell = spell({"Creature"});
    ctx.spell.xKnown = true;
    ctx.spell.hasXInCost = true;
    EXPECT_TRUE(rule->matches(s, ctx));
    ctx.spell.hasXInCost = false;
    EXPECT_FALSE(rule->matches(s, ctx)) << "no {X} in the cost";
    ctx.spell.hasXInCost = true;
    ctx.spell.xKnown = false;
    EXPECT_FALSE(rule->matches(s, ctx)) << "cost unreadable: stays manual";

    EXPECT_EQ(reasonsOf("Mode$ SpellCast | ValidCard$ Card | HasXManaCost$ False | Execute$ X"),
              (QStringList{"trigger-param:SpellCast.HasXManaCost"}));
}

TEST(TrigSpellParams, NoColoredManaIsJudgedOnThePaidEvent)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | NoColoredMana$ True | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.noColoredMana);
    EXPECT_TRUE(s.needsCostFacts) << "the spent mana is only known once the cost is paid";

    const TriggerEventRule *rule = spellRule();
    ASSERT_NE(rule, nullptr);
    TriggerContext ctx;
    ctx.casterIsController = true;
    ctx.spellPaidEvent = true;
    ctx.spell = spell({"Artifact"});
    ctx.spell.manaTypesKnown = true;
    EXPECT_TRUE(rule->matches(s, ctx)) << "no colored mana spent";
    ctx.spell.coloredManaSpent = 1;
    EXPECT_FALSE(rule->matches(s, ctx));
    ctx.spell.coloredManaSpent = 0;
    ctx.spell.manaTypesKnown = false;
    EXPECT_FALSE(rule->matches(s, ctx)) << "a manual cast records nothing: stays manual";
    ctx.spell.manaTypesKnown = true;
    ctx.spellPaidEvent = false;
    EXPECT_FALSE(rule->matches(s, ctx)) << "the cast event fires before mana is spent";

    EXPECT_EQ(reasonsOf("Mode$ SpellCast | ValidCard$ Card | NoColoredMana$ False | Execute$ X"),
              (QStringList{"trigger-param:SpellCast.NoColoredMana"}));
}

TEST(TrigSpellParams, SnowSpentForCardsColorAsksTheSpellsColors)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Creature | SnowSpentForCardsColor$ True | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.snowSpentForCardsColor);
    EXPECT_TRUE(s.needsCostFacts);

    const TriggerEventRule *rule = spellRule();
    ASSERT_NE(rule, nullptr);
    TriggerContext ctx;
    ctx.casterIsController = true;
    ctx.spellPaidEvent = true;
    ctx.spell = spell({"Creature"}, {"Green"});
    ctx.spell.spentFrom.known = true;
    ctx.spell.spentFrom.snowLow[4] = 1; // green snow mana
    ctx.spell.spentFrom.snowHigh[4] = 1;
    EXPECT_TRUE(rule->matches(s, ctx));
    ctx.spell.colors = {"Red"};
    EXPECT_FALSE(rule->matches(s, ctx)) << "snow mana of a color the spell is not";
    ctx.spell.colors = {"Green"};
    ctx.spell.spentFrom.snowLow[4] = 0;
    ctx.spell.spentFrom.snowHigh[4] = 1;
    EXPECT_FALSE(rule->matches(s, ctx)) << "may have been snow: stays manual";
    ctx.spell.spentFrom.snowHigh[4] = 0;
    EXPECT_FALSE(rule->matches(s, ctx)) << "no snow mana spent";
    ctx.spell.spentFrom.snowLow[4] = 1;
    ctx.spell.spentFrom.snowHigh[4] = 1;
    ctx.spell.colors.clear();
    EXPECT_FALSE(rule->matches(s, ctx)) << "a colorless spell has no color for {S}";
    ctx.spell.colors = {"Green"};
    ctx.spell.colorsKnown = false;
    EXPECT_FALSE(rule->matches(s, ctx)) << "colors unreadable: stays manual";

    EXPECT_EQ(reasonsOf("Mode$ SpellCast | ValidCard$ Card | SnowSpentForCardsColor$ False | Execute$ X"),
              (QStringList{"trigger-param:SpellCast.SnowSpentForCardsColor"}));
}

TEST(TrigSpellParams, ActivatorThisTurnCastEachCountsAlternativesSeparately)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Instant,Sorcery | ActivatorThisTurnCastEach$ EQ1 | "
                                 "ValidActivatingPlayer$ You | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.hasCastCount);
    EXPECT_TRUE(s.castCountEach);

    const TriggerEventRule *rule = spellRule();
    ASSERT_NE(rule, nullptr);
    const SpellFacts bolt = spell({"Instant"}, {"Red"});
    const SpellFacts rite = spell({"Sorcery"}, {"Black"});
    TriggerContext ctx;
    ctx.casterIsController = true;
    ctx.spell = bolt;
    ctx.castHistory = {rite, bolt};
    EXPECT_TRUE(rule->matches(s, ctx)) << "first instant and first sorcery";
    ctx.castHistory = {bolt, bolt};
    EXPECT_FALSE(rule->matches(s, ctx)) << "the second instant is not the first";
    ctx.castHistory = {rite, bolt, bolt};
    EXPECT_FALSE(rule->matches(s, ctx)) << "the second instant is not a sorcery: its count does not apply";
    ctx.spell = rite;
    ctx.castHistory = {bolt, bolt, rite};
    EXPECT_TRUE(rule->matches(s, ctx)) << "the first sorcery, after two instants";
    ctx.spell = bolt;
    SpellFacts unreadable;
    ctx.castHistory = {unreadable, bolt};
    EXPECT_FALSE(rule->matches(s, ctx)) << "an earlier spell may have been an instant: stays manual";

    // Both count forms name different counts: manual.
    EXPECT_EQ(reasonsOf("Mode$ SpellCast | ValidCard$ Card | ActivatorThisTurnCast$ EQ2 | "
                        "ActivatorThisTurnCastEach$ EQ1 | Execute$ X"),
              (QStringList{"trigger-param:SpellCast.ActivatorThisTurnCastEach"}));
    EXPECT_EQ(reasonsOf("Mode$ SpellCast | ValidCard$ Card | ActivatorThisTurnCastEach$ EQX | Execute$ X"),
              (QStringList{"trigger-param:SpellCast.ActivatorThisTurnCastEach"}));
}

TEST(TrigSpellParams, AbilityCastValidSAonCardJudgesTheCardsController)
{
    // Avalanche of Sector 7: the ability's activator is an opponent of the watcher, but controls the artifact the
    // ability is on. `You` in ValidSAonCard$ is that card's controller, not the watcher's.
    const TriggerSpec s = specOf("Mode$ AbilityCast | ValidSA$ SpellAbility.!ManaAbility+OppCtrl | "
                                 "ValidSAonCard$ Activated.YouCtrl | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_EQ(s.activationSourceController, 1);
    const TriggerEventRule *rule = activationRule();
    ASSERT_NE(rule, nullptr);
    TriggerContext ctx;
    ctx.facts.youControl = false; // the activator is not the watcher's controller
    ctx.activatorIsSourceController = true;
    EXPECT_TRUE(rule->matches(s, ctx));
    ctx.activatorIsSourceController = false;
    EXPECT_FALSE(rule->matches(s, ctx)) << "the activator does not control the card";

    const TriggerSpec opp = specOf("Mode$ AbilityCast | ValidSA$ SpellAbility.!ManaAbility+YouCtrl | "
                                   "ValidSAonCard$ Activated.OppCtrl | Execute$ X");
    EXPECT_EQ(opp.unsupported, QStringList{});
    EXPECT_EQ(opp.activationSourceController, -1);
    ctx.facts.youControl = true;
    ctx.activatorIsSourceController = false;
    EXPECT_TRUE(rule->matches(opp, ctx));
    ctx.activatorIsSourceController = true;
    EXPECT_FALSE(rule->matches(opp, ctx));

    // Only the Activated shape with a control word is read.
    EXPECT_EQ(reasonsOf("Mode$ AbilityCast | ValidSA$ SpellAbility.!ManaAbility | ValidSAonCard$ Spell | Execute$ X"),
              (QStringList{"trigger-param:AbilityCast.ValidSAonCard"}));
}

TEST(TrigSpellParams, AbilityCastXCostAndTargetsWaitForATargetEvent)
{
    const TriggerSpec s = specOf("Mode$ AbilityCast | ValidSA$ SpellAbility.!ManaAbility | HasXManaCost$ True | "
                                 "TargetsValid$ Card.Self | IsSingleTarget$ True | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.requiresXCost);
    EXPECT_TRUE(s.hasTargetsValid);
    EXPECT_TRUE(s.singleTarget);
    const TriggerEventRule *rule = activationRule();
    ASSERT_NE(rule, nullptr);
    TriggerContext ctx;
    ctx.facts.youControl = true;
    ctx.activationKinds = {QStringLiteral("XCost")};
    EXPECT_FALSE(rule->matches(s, ctx)) << "activating the ability is not a target event";
    ctx.spellTargetEvent = true;
    ctx.spellOnlyTarget = true;
    ctx.spellTarget.card.isSource = true;
    EXPECT_TRUE(rule->matches(s, ctx));
    ctx.activationKinds.clear();
    EXPECT_FALSE(rule->matches(s, ctx)) << "no {X} in the cost";
    ctx.activationKinds = {QStringLiteral("XCost")};
    ctx.priorTargets = {ctx.spellTarget};
    EXPECT_FALSE(rule->matches(s, ctx)) << "an earlier target already matched";
    ctx.priorTargets.clear();
    ctx.spellOnlyTarget = false;
    EXPECT_FALSE(rule->matches(s, ctx)) << "the ability may take another target";
    ctx.spellOnlyTarget = true;
    ctx.spellTarget.card.isSource = false;
    EXPECT_FALSE(rule->matches(s, ctx)) << "not the watcher itself";

    EXPECT_EQ(reasonsOf("Mode$ AbilityCast | ValidSA$ SpellAbility.!ManaAbility | HasXManaCost$ False | Execute$ X"),
              (QStringList{"trigger-param:AbilityCast.HasXManaCost"}));
    EXPECT_EQ(reasonsOf("Mode$ AbilityCast | ValidSA$ SpellAbility.!ManaAbility | IsSingleTarget$ False | Execute$ X"),
              (QStringList{"trigger-param:AbilityCast.IsSingleTarget"}));
}

TEST(TrigSpellParams, SpellAbilityCastReadsTheSpellAndAbilityShape)
{
    const TriggerSpec good = specOf("Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | "
                                    "HasXManaCost$ True | Execute$ X");
    EXPECT_EQ(good.unsupported, QStringList{});
    EXPECT_TRUE(good.requiresXCost);
    EXPECT_TRUE(good.matches(TriggerSpec::Event::AbilityActivated));

    // HasXManaCost$ is optional: without it the trigger listens for any matching spell or ability, and the copy
    // chain decides whether it can run.
    EXPECT_FALSE(reasonsOf("Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | "
                           "Execute$ X")
                     .contains(QStringLiteral("trigger-param:SpellAbilityCast.HasXManaCost")));

    // TargetsValid$ / IsSingleTarget$ read the same target event for a spell and for an activated ability.
    const QStringList targets =
        reasonsOf("Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | "
                  "TargetsValid$ Card.Self | Execute$ X");
    EXPECT_FALSE(targets.contains(QStringLiteral("trigger-param:SpellAbilityCast.TargetsValid")));
    const QStringList single =
        reasonsOf("Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | "
                  "IsSingleTarget$ True | TargetsValid$ Card.Self | Execute$ X");
    EXPECT_FALSE(single.contains(QStringLiteral("trigger-param:SpellAbilityCast.IsSingleTarget")));
}

TEST(TrigSpellParams, CanTargetOtherConditionStaysManual)
{
    // Judging "could the spell target something else" needs the spell's target options, which the server does not
    // enumerate: the reason stays.
    EXPECT_EQ(reasonsOf("Mode$ SpellCast | ValidCard$ Instant,Sorcery | TargetsValid$ Card.Self | "
                        "CanTargetOtherCondition$ Creature.YouCtrl | Execute$ X"),
              (QStringList{"trigger-param:SpellCast.CanTargetOtherCondition"}));
}

TEST(TrigSpellParams, BecomesTargetReadsAbilitySourceControl)
{
    const TriggerEventRule *rule = becomesTargetRule();
    ASSERT_NE(rule, nullptr);
    // Loki, God of Mischief: "the target of an ability you control".
    const TriggerSpec you =
        specOf("Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ Ability.YouCtrl | Execute$ X");
    EXPECT_EQ(you.unsupported, QStringList{});
    EXPECT_TRUE(rule->matches(you, targetingContext(false, true)));
    EXPECT_FALSE(rule->matches(you, targetingContext(false, false))) << "an opponent's ability is not yours";
    EXPECT_FALSE(rule->matches(you, targetingContext(true, true))) << "a spell is not an ability";

    const TriggerSpec any = specOf("Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ Ability | Execute$ X");
    EXPECT_EQ(any.unsupported, QStringList{});
    EXPECT_TRUE(rule->matches(any, targetingContext(false, true)));
    EXPECT_TRUE(rule->matches(any, targetingContext(false, false)));
    EXPECT_FALSE(rule->matches(any, targetingContext(true, true)));

    const TriggerSpec opp =
        specOf("Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ Ability.OppCtrl | Execute$ X");
    EXPECT_EQ(opp.unsupported, QStringList{});
    EXPECT_TRUE(rule->matches(opp, targetingContext(false, false)));
    EXPECT_FALSE(rule->matches(opp, targetingContext(false, true)));
}

TEST(TrigSpellParams, BecomesTargetKeepsUnreadableSourceShapesManual)
{
    // A spell's own types are read since #3171.
    for (const char *source : {"Spell.Aura", "Instant,Sorcery"}) {
        const TriggerSpec s = specOf(QStringLiteral("Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ ") +
                                     QString::fromLatin1(source) + QStringLiteral(" | Execute$ X"));
        EXPECT_EQ(s.unsupported, QStringList{}) << source;
    }
    // An ability's host card is in the offer since #3757.
    EXPECT_EQ(specOf("Mode$ BecomesTarget | ValidTarget$ Card.Self | "
                     "ValidSource$ Ability.Land+namedLabyrinth of Skophos | Execute$ X")
                  .unsupported,
              QStringList{});
    // An ability's target count and keyword identity are not, so these ValidSource$ forms keep the trigger manual.
    for (const char *source : {"Ability.numTargets EQ1", "Ability.Backup"}) {
        const TriggerSpec s = specOf(QStringLiteral("Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ ") +
                                     QString::fromLatin1(source) + QStringLiteral(" | Execute$ X"));
        EXPECT_TRUE(s.unsupported.contains(QStringLiteral("trigger-valid:ValidSource.") + QString::fromLatin1(source)))
            << source;
    }
}
