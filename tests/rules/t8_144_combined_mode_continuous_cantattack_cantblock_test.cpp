// t8-144: a combined mode line led by Continuous (`Mode$ Continuous,CantAttack,CantBlock,CantBeActivated`) is one
// Continuous static plus one static per extra mode, all sharing the parameters. The server reads each part on its
// own path (combat, cast/activation, land play), so the line stands only when every part is read. The optional
// `IgnoreEffectCost$` payment ("may pay to ignore this effect until end of turn") is read but not offered by the
// server. Scripts are made-up cards; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n") +
                         QString::fromUtf8(body);
    const CardFace face = CardScript::parse(text).faces.value(0);
    QStringList reasons;
    for (const ScriptAbility &line : face.statics) {
        reasons += checkStaticLine(face, line);
    }
    return reasons;
}
} // namespace

// Lost in Thought: the enchanted creature can't attack, block, or activate its abilities. The whole line is read;
// the ignore-cost payment is the players' option.
TEST(T8144CombinedModeContinuous, EnchantedCreatureCantAttackBlockOrActivate)
{
    const QStringList reasons = reasonsOf(
        "S:Mode$ Continuous,CantAttack,CantBlock,CantBeActivated | AffectedDefined$ Enchanted | Affected$ Creature | "
        "ValidCard$ Card.EnchantedBy | IgnoreEffectCost$ ExileFromGrave<3/Card> | Description$ Enchanted creature "
        "can't attack or block, and its activated abilities can't be activated.\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

// Volrath's Curse: the same line with a sacrifice ignore-cost; the cost shape does not change the reading.
TEST(T8144CombinedModeContinuous, SacrificeIgnoreCostIsRead)
{
    const QStringList reasons = reasonsOf(
        "S:Mode$ Continuous,CantAttack,CantBlock,CantBeActivated | AffectedDefined$ Enchanted | Affected$ Creature | "
        "ValidCard$ Card.EnchantedBy | IgnoreEffectCost$ Sac<1/Permanent> | Description$ x\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

// Without the ignore-cost rider the modes alone are read.
TEST(T8144CombinedModeContinuous, ModesAloneAreRead)
{
    const QStringList reasons =
        reasonsOf("S:Mode$ Continuous,CantAttack,CantBlock,CantBeActivated | AffectedDefined$ Enchanted | "
                  "Affected$ Creature | ValidCard$ Card.EnchantedBy | Description$ x\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

// The Continuous host's affected set is still judged: an AffectedDefined$ the selector reader can't name is a
// reason, not something the mode list hides.
TEST(T8144CombinedModeContinuous, UnreadableAffectedDefinedIsNamed)
{
    const CombatRestriction restriction =
        CombatRestriction::parse(ScriptAbility::parse("Mode$ Continuous,CantAttack,CantBlock | AffectedDefined$ "
                                                      "Nonsense | Affected$ Creature | ValidCard$ Creature"));
    EXPECT_FALSE(restriction.isSupported());
    EXPECT_TRUE(restriction.reasons.contains(QStringLiteral("affected:Nonsense")))
        << restriction.reasons.join(", ").toStdString();
}

// A mode no reader handles keeps its name, so the line is never marked supported with that part dropped.
TEST(T8144CombinedModeContinuous, UnknownModeIsNamed)
{
    const CombatRestriction restriction =
        CombatRestriction::parse(ScriptAbility::parse("Mode$ Continuous,CantAttack,Nonsense | ValidCard$ Creature"));
    EXPECT_FALSE(restriction.isSupported());
    EXPECT_TRUE(restriction.reasons.contains(QStringLiteral("mode:Nonsense")))
        << restriction.reasons.join(", ").toStdString();
}

// An ignore-cost the cost reader can't name is a reason; it is not silently dropped.
TEST(T8144CombinedModeContinuous, UnreadableIgnoreCostIsNamed)
{
    const CombatRestriction restriction = CombatRestriction::parse(
        ScriptAbility::parse("Mode$ Continuous,CantAttack | ValidCard$ Creature | IgnoreEffectCost$ Bogus"));
    EXPECT_FALSE(restriction.isSupported());
    EXPECT_TRUE(restriction.reasons.contains(QStringLiteral("param:Continuous.IgnoreEffectCost")))
        << restriction.reasons.join(", ").toStdString();
}

// The whole card is accepted, not just the static line in isolation: an Aura with this static is not vetoed.
TEST(T8144CombinedModeContinuous, EnchantedAuraCardIsNotVetoed)
{
    const CardScript script = CardScript::parse(
        "Name:Test Curiosity\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
        "A:SP$ Attach | Cost$ 1 U | ValidTgts$ Creature | AILogic$ Curse\n"
        "S:Mode$ Continuous,CantAttack,CantBlock,CantBeActivated | AffectedDefined$ Enchanted | Affected$ Creature | "
        "ValidCard$ Card.EnchantedBy | IgnoreEffectCost$ ExileFromGrave<3/Card> | Description$ x\n");
    ASSERT_EQ(script.faces.size(), 1);
    const FaceSupport support = checkSupport(script.faces[0]);
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(", ").toStdString();
}

// The gate on a Continuous-led combined line is the Continuous static's gate too: StaticCondition::parse reads it
// from the combined api instead of giving up because the api is not exactly `Continuous`.
TEST(T8144CombinedModeContinuous, GateOnCombinedLineIsParsed)
{
    const StaticCondition condition = StaticCondition::parse(
        ScriptAbility::parse("Mode$ Continuous,CantAttack | ValidCard$ Creature | CheckSVar$ X | SVarCompare$ GE2"));
    EXPECT_TRUE(condition.conditional);
    EXPECT_EQ(condition.svarName, QStringLiteral("X"));
    EXPECT_TRUE(condition.isSupported()) << condition.reasons.join(", ").toStdString();
}
