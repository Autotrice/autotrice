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
} // namespace

TEST(TriggerSpellCastSingleTarget, ParsesWithTargetsValid)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | TargetsValid$ Creature | IsSingleTarget$ True | Execute$ X");
    EXPECT_TRUE(s.singleTarget);
    EXPECT_EQ(s.unsupported, QStringList{});
}

TEST(TriggerSpellCastSingleTarget, WithoutTargetsValidOrNotTrueStaysManual)
{
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card | IsSingleTarget$ True | Execute$ X").unsupported,
              (QStringList{"trigger-param:SpellCast.IsSingleTarget"}));
    EXPECT_EQ(specOf("Mode$ SpellCast | TargetsValid$ Creature | IsSingleTarget$ False | Execute$ X").unsupported,
              (QStringList{"trigger-param:SpellCast.IsSingleTarget"}));
}

TEST(TriggerSpellCastSingleTarget, OnlyFirstTargetMatches)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | TargetsValid$ Player | IsSingleTarget$ True | Execute$ X");
    TriggerModeRegistry &reg = TriggerModeRegistry::instance();
    const TriggerEventRule *rule = nullptr;
    for (const TriggerMode &m : reg.modes()) {
        for (const TriggerEventRule &e : m.events) {
            if (e.event == TriggerSpec::Event::SpellCast) {
                rule = &e;
            }
        }
    }
    ASSERT_NE(rule, nullptr);
    TriggerContext ctx;
    ctx.spell.card.typesKnown = true;
    ctx.spell.card.types = {"Instant"};
    ctx.spell.colorsKnown = true;
    ctx.spellTargetEvent = true;
    ctx.spellTarget.isPlayer = true;
    EXPECT_TRUE(rule->matches(s, ctx));
    ctx.priorTargets.append(SpellTargetFacts{});
    EXPECT_FALSE(rule->matches(s, ctx));
}
