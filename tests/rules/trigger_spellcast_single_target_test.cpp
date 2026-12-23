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

TEST(TriggerSpellCastSingleTarget, TargetsValidIsOptionalAndOnlyTrueIsRead)
{
    // Without TargetsValid$ the trigger still waits for the target event, which says whether the spell can take
    // another target (#2687).
    const TriggerSpec bare = specOf("Mode$ SpellCast | ValidCard$ Card | IsSingleTarget$ True | Execute$ X");
    EXPECT_TRUE(bare.singleTarget);
    EXPECT_FALSE(bare.hasTargetsValid);
    EXPECT_EQ(bare.unsupported, QStringList{});
    EXPECT_EQ(specOf("Mode$ SpellCast | TargetsValid$ Creature | IsSingleTarget$ False | Execute$ X").unsupported,
              (QStringList{"trigger-param:SpellCast.IsSingleTarget"}));
}

TEST(TriggerSpellCastSingleTarget, MatchesOnlyWhenNoOtherTargetIsPossible)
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
    EXPECT_FALSE(rule->matches(s, ctx)) << "the spell may still take another target";
    ctx.spellOnlyTarget = true;
    EXPECT_TRUE(rule->matches(s, ctx));
}

TEST(TriggerSpellCastSingleTarget, SpellTakesOneTarget)
{
    const auto one = [](const char *lines) {
        return spellTakesOneTarget(CardScript::parse(QStringLiteral("Name:T\nTypes:Instant\n") + lines).faces.value(0));
    };
    EXPECT_TRUE(one("A:SP$ Destroy | ValidTgts$ Creature\n"));
    EXPECT_TRUE(one("A:SP$ Pump | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1 | SubAbility$ D\nSVar:D:DB$ Draw\n"));
    EXPECT_FALSE(one("A:SP$ Draw | NumCards$ 1\n"));
    EXPECT_FALSE(one("A:SP$ Destroy | ValidTgts$ Creature | TargetMax$ 2\n"));
    EXPECT_FALSE(one("A:SP$ Destroy | ValidTgts$ Creature | TargetMax$ X\nSVar:X:Count$xPaid\n"));
    EXPECT_FALSE(one("A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ D\nSVar:D:DB$ Tap | ValidTgts$ Land\n"));
    EXPECT_FALSE(one("A:SP$ Charm | Choices$ D,E\nSVar:D:DB$ Tap | ValidTgts$ Land\nSVar:E:DB$ Draw\n"));
    EXPECT_TRUE(spellTakesOneTarget(
        CardScript::parse("Name:T\nTypes:Enchantment Aura\nK:Enchant:Creature\n").faces.value(0)));
}
