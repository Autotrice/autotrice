/** @file cast_restriction_forms_test.cpp
 *  @brief W23-1: the CantBeCast / CantBeActivated / ReduceCost forms read since this slice. Lines are `S:` values as
 *         they appear in Forge scripts (CR 101.2, 601.3, 602.5, 601.2f).
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CastRestrictionStatic parse(const char *line)
{
    return CastRestrictionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
QStringList coverageReasons(const char *line)
{
    CardFace face;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}
CostModifier mod(const char *line)
{
    return CostModifier::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(CastRestrictionForms, CastLimitWithASpellSelectorIsRead)
{
    const CastRestrictionStatic s =
        parse("Mode$ CantBeCast | ValidCard$ Card.nonCreature | Caster$ Player | NumLimitEachTurn$ 1");
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.numLimit, 1);
    EXPECT_TRUE(s.hasCard);
    EXPECT_TRUE(coverageReasons("Mode$ CantBeCast | ValidCard$ Card.nonArtifact | Caster$ Player | NumLimitEachTurn$ 1").isEmpty());
    // Still manual: a limit on activations, a zero limit, a selector the parser can't read.
    EXPECT_FALSE(coverageReasons("Mode$ CantBeActivated | ValidCard$ Card | NumLimitEachTurn$ 1").isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ CantBeCast | ValidCard$ Card | NumLimitEachTurn$ 0").isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ CantBeCast | ValidCard$ Card.NamedCardFoo | NumLimitEachTurn$ 1").isEmpty());
}

TEST(CastRestrictionForms, OpponentWithMorePermanentsQualifierIsRead)
{
    using Q = CastRestrictionStatic::CasterQualifier;
    const CastRestrictionStatic s = parse("Mode$ CantBeCast | ValidCard$ Creature | Caster$ Opponent.withMoreCreaturesThanYou");
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.qualifier, Q::MoreCreatures);
    EXPECT_EQ(s.who, ValidSelector::PlayerWord::Opponent);
    EXPECT_EQ(parse("Mode$ CantBeCast | ValidCard$ Artifact | Caster$ Opponent.withMoreArtifactsThanYou").qualifier, Q::MoreArtifacts);
    EXPECT_EQ(parse("Mode$ CantBeCast | ValidCard$ Enchantment | Caster$ Opponent.withMoreEnchantmentsThanYou").qualifier,
              Q::MoreEnchantments);
    // Only the opponent form is read; the others stay manual.
    EXPECT_FALSE(coverageReasons("Mode$ CantBeCast | ValidCard$ Card | Caster$ You.withMoreCreaturesThanYou").isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ CantBeCast | ValidCard$ Card | Caster$ Opponent.withMoreLandsThanYou").isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ CantBeActivated | Activator$ Opponent.withMoreCreaturesThanYou").isEmpty());
}

TEST(CastRestrictionForms, ActivationActiveFilterAndCombatWindowAreRead)
{
    const CastRestrictionStatic active = parse("Mode$ CantBeActivated | ValidCard$ Card | Activator$ Player.!Active");
    EXPECT_TRUE(active.isSupported());
    EXPECT_EQ(active.activeFilter, CastRestrictionStatic::ActiveFilter::NotActive);
    EXPECT_TRUE(active.affectsCaster(true, false));
    EXPECT_TRUE(active.affectsCaster(false, false));
    EXPECT_FALSE(active.affectsCaster(false, true));
    const CastRestrictionStatic combat = parse(
        "Mode$ CantBeActivated | ValidCard$ Card | Phases$ BeginCombat->EndCombat | ValidSA$ Activated.!ManaAbility");
    EXPECT_TRUE(combat.isSupported());
    EXPECT_TRUE(combat.combatOnly);
    // Overwhelming Splendor: the enchanted player, read since #3031.
    const CastRestrictionStatic enchanted =
        parse("Mode$ CantBeActivated | Activator$ Player.EnchantedBy | ValidSA$ Activated");
    EXPECT_TRUE(enchanted.isSupported());
    EXPECT_EQ(enchanted.casterSuffix, CastRestrictionStatic::CasterSuffix::EnchantedBy);
    // Still manual.
    EXPECT_FALSE(coverageReasons("Mode$ CantBeActivated | ValidCard$ Card | Phases$ Upkeep->Draw").isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ CantBeActivated | Activator$ Player.EnchantedController | ValidSA$ Activated")
                     .isEmpty());
}

TEST(CostModifierForms, AnyActivatorIsReadButASpellFilterIsNotIgnored)
{
    const CostModifier anyone = mod("Mode$ ReduceCost | ValidTarget$ Card.Self | Activator$ Player | Type$ Spell | Amount$ 2");
    EXPECT_EQ(anyone.activator, CostModifier::Activator::Any);
    EXPECT_TRUE(anyone.isSupported());
    // `ValidSpell$ Spell.Buyback` names how the spell is cast: the shared selector reads it and the pricing seam
    // judges it against the buyback the payer chose.
    const CostModifier buyback =
        mod("Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.Buyback | Activator$ Player | Amount$ 2");
    EXPECT_TRUE(buyback.isSupported());
    EXPECT_EQ(buyback.applies, CostModifier::Applies::Spell);
    EXPECT_TRUE(coverageReasons(
                    "Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.Buyback | Activator$ Player | Amount$ 2")
                    .isEmpty());
    EXPECT_TRUE(
        coverageReasons("Mode$ ReduceCost | ValidCard$ Card | Activator$ Player.EnchantedBy | Amount$ 2").isEmpty());
    EXPECT_FALSE(
        coverageReasons("Mode$ ReduceCost | ValidCard$ Card | Activator$ Player.Chosen | Amount$ 2").isEmpty());
}
