// T8-054: granted abilities, small single-effect pieces. A named count SVar as a combat-restriction cost,
// and a once-per-game limit on a granted activated ability. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const QString &text)
{
    return CardScript::parse(text).faces[0];
}

AnimateSpec parseAnimate(const QString &line, const QString &extra = {})
{
    const CardFace face =
        faceOf(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + line + QLatin1Char('\n') + extra);
    return AnimateSpec::parse(face.abilities.value(0), face.svars);
}

QStringList animateReasons(const QString &line, const QString &extra = {})
{
    return parseAnimate(line, extra).unsupported;
}
} // namespace

TEST(T8_054GrantedAbilities, CombatRestrictionReadsANamedCountSVarAsItsCost)
{
    const CardFace face =
        faceOf(QStringLiteral("Name:Test\nTypes:Creature\n"
                              "S:Mode$ CantAttackUnless | ValidCard$ Card.Self | Cost$ ClericNum | Description$ x\n"
                              "SVar:ClericNum:Count$Valid Cleric.YouCtrl\n"));
    const CombatRestriction restriction = CombatRestriction::parse(face.statics.value(0), face.svars);
    EXPECT_EQ(restriction.kind, CombatRestriction::AttackCost);
    EXPECT_EQ(restriction.costVar, QStringLiteral("ClericNum"));
    EXPECT_TRUE(restriction.isSupported()) << restriction.reasons.join(",").toStdString();
    EXPECT_TRUE(checkStaticLine(face, face.statics.value(0)).isEmpty());
}

TEST(T8_054GrantedAbilities, CombatRestrictionNamedCostWorksForBlockCostToo)
{
    const CardFace face = faceOf(
        QStringLiteral("Name:Test\nTypes:Creature\n"
                       "S:Mode$ CantBlockUnless | ValidCard$ Card.Self | Attacker$ Creature | Cost$ AttackerNum\n"
                       "SVar:AttackerNum:Count$Valid Creature.YouCtrl\n"));
    const CombatRestriction restriction = CombatRestriction::parse(face.statics.value(0), face.svars);
    EXPECT_EQ(restriction.kind, CombatRestriction::BlockCost);
    EXPECT_EQ(restriction.costVar, QStringLiteral("AttackerNum"));
    EXPECT_TRUE(restriction.isSupported()) << restriction.reasons.join(",").toStdString();
}

TEST(T8_054GrantedAbilities, CombatRestrictionNamedCostMustBeDefined)
{
    const CardFace face =
        faceOf(QStringLiteral("Name:Test\nTypes:Creature\n"
                              "S:Mode$ CantAttackUnless | ValidCard$ Card.Self | Cost$ Missing | Description$ x\n"));
    const CombatRestriction restriction = CombatRestriction::parse(face.statics.value(0), face.svars);
    EXPECT_TRUE(restriction.costVar.isEmpty());
    EXPECT_FALSE(restriction.isSupported());
}

TEST(T8_054GrantedAbilities, AnimateCombatStaticCostSVarIsReadFromTheAnimatingFace)
{
    const AnimateSpec spec =
        parseAnimate(QStringLiteral("Animate | ValidTgts$ Creature | staticAbilities$ St"),
                     QStringLiteral("SVar:St:Mode$ CantAttackUnless | ValidCard$ Card.Self | Cost$ ClericNum\n"
                                    "SVar:ClericNum:Count$Valid Cleric.YouCtrl"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.statics.contains(QStringLiteral("St")));
}

TEST(T8_054GrantedAbilities, AnimateGrantsAOncePerGameAbility)
{
    const AnimateSpec spec =
        parseAnimate(QStringLiteral("Animate | Defined$ Self | Types$ Creature | Abilities$ A"),
                     QStringLiteral("SVar:A:AB$ Untap | Cost$ 0 | Defined$ Self | GameActivationLimit$ 1"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.abilities, QStringList{"A"});
}

TEST(T8_054GrantedAbilities, AnimateKeepsARepeatedGameActivationLimitManual)
{
    EXPECT_TRUE(animateReasons(QStringLiteral("Animate | Defined$ Self | Types$ Creature | Abilities$ A"),
                               QStringLiteral("SVar:A:AB$ Untap | Cost$ 0 | Defined$ Self | GameActivationLimit$ 2"))
                    .contains(QStringLiteral("grants:Abilities.restricted")));
}

TEST(T8_054GrantedAbilities, StaticGrantOfAOncePerGameAbilityRuns)
{
    const CardFace face =
        faceOf(QStringLiteral("Name:Test\nTypes:Enchantment\n"
                              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ A | Description$ x\n"
                              "SVar:A:AB$ Untap | Cost$ 0 | Defined$ Self | GameActivationLimit$ 1\n"));
    const AbilityGrant grant = AbilityGrant::parse(face.statics.value(0), face);
    EXPECT_TRUE(grant.activatedAbilities.contains(QStringLiteral("A"))) << grant.unsupported.join(",").toStdString();
    EXPECT_TRUE(checkStaticLine(face, face.statics.value(0)).isEmpty());
}
