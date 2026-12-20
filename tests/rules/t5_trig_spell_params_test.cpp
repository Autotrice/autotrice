// T5B-TRIG-SPELL-PARAMS: the spell-shape parameters SpellCast and SpellAbilityCast read, and the ones they leave
// manual. `HasXManaCost$` is the printed {X}; `NoColoredMana$` / `SnowSpentForCardsColor$` read the mana paid;
// `ActivatorThisTurnCastEach$` counts every ValidCard$ alternative on its own. Scripts are made-up cards in Forge's
// syntax.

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

TEST(TrigSpellParams, SpellAbilityCastKeepsTheXCostShape)
{
    const TriggerSpec good = specOf("Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | "
                                    "HasXManaCost$ True | Execute$ X");
    EXPECT_EQ(good.unsupported, QStringList{});
    EXPECT_TRUE(good.requiresXCost);
    EXPECT_TRUE(good.matches(TriggerSpec::Event::AbilityActivated));

    EXPECT_TRUE(reasonsOf("Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | "
                          "Execute$ X")
                    .contains(QStringLiteral("trigger-param:SpellAbilityCast.HasXManaCost")));

    // The ability half has no target event yet: these are listed under Unfinished, not cleared.
    const QStringList targets =
        reasonsOf("Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | "
                  "TargetsValid$ Card.Self | Execute$ X");
    EXPECT_TRUE(targets.contains(QStringLiteral("trigger-param:SpellAbilityCast.TargetsValid")));
    const QStringList single =
        reasonsOf("Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | "
                  "IsSingleTarget$ True | TargetsValid$ Card.Self | Execute$ X");
    EXPECT_TRUE(single.contains(QStringLiteral("trigger-param:SpellAbilityCast.IsSingleTarget")));
}

TEST(TrigSpellParams, CanTargetOtherConditionStaysManual)
{
    // Judging "could the spell target something else" needs the spell's target options, which the server does not
    // enumerate: the reason stays.
    EXPECT_EQ(reasonsOf("Mode$ SpellCast | ValidCard$ Instant,Sorcery | TargetsValid$ Card.Self | "
                        "CanTargetOtherCondition$ Creature.YouCtrl | Execute$ X"),
              (QStringList{"trigger-param:SpellCast.CanTargetOtherCondition"}));
}
