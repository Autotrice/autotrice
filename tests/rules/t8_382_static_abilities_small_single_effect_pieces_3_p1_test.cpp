// t8-382 Static abilities: small single-effect pieces 3 (part 1): restrictions (cannot / must).
// The scripts below are made-up Forge syntax shaped like the cards the coverage dump listed
// (Fear, Fire, Foes!: a spell whose Effect stops prevention and whose later links deal and resolve damage;
// Suncleanser: an Effect remembering a player it locks counters on; an Aura that locks its enchanted player's life).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/life_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

ScriptAbility link(const char *text)
{
    return ScriptAbility::parse(text);
}

FaceSupport support(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

/// Whether any ability reason mentions @p reason.
bool hasReason(const FaceSupport &support, const QString &reason)
{
    for (const AbilitySupport &ability : support.abilities) {
        for (const QString &text : ability.reasons) {
            if (text.contains(reason)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

TEST(T8_382StaticAbilitiesSingleEffectPieces3P1, DamageResolveLinkIsNotAnotherDamageSource)
{
    // The damage map's resolve step deals no new damage: the prevention stopper already covers what the
    // spell's own damage links deal, so it must not count as damage "the static is not re-read for".
    const QString text =
        QStringLiteral("Name:Test Foes\nManaCost:X R\nTypes:Sorcery\n"
                       "A:SP$ Effect | StaticAbilities$ STCantPrevent | SubAbility$ DBDealDamage\n"
                       "SVar:DBDealDamage:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ X | DamageMap$ True | "
                       "SubAbility$ DBDamageAll\n"
                       "SVar:DBDamageAll:DB$ DamageAll | ValidCards$ Creature.NotDefinedTargeted+ControlledBy "
                       "TargetedController | NumDmg$ 1 | SubAbility$ DBDamageResolve\n"
                       "SVar:DBDamageResolve:DB$ DamageResolve\n"
                       "SVar:STCantPrevent:Mode$ CantPreventDamage | Description$ Damage can't be prevented this "
                       "turn.\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(hasReason(s, QStringLiteral("static:CantPreventDamage:damage-in-same-resolve")));
    EXPECT_FALSE(hasReason(s, QStringLiteral("static:CantPreventDamage:")));
}

TEST(T8_382StaticAbilitiesSingleEffectPieces3P1, CantPutCounterOnRememberedPlayer)
{
    // An Effect that remembers the player it locked: `ValidPlayer$ Player.IsRemembered` is the remembered player.
    const QString text =
        QStringLiteral("Name:Test Cleanser\nManaCost:1 W\nTypes:Creature Human Cleric\nPT:1/4\n"
                       "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                       "Execute$ TrigEffect\n"
                       "SVar:TrigEffect:DB$ Effect | StaticAbilities$ DBCantPutCounterPlayer | ValidTgts$ Opponent | "
                       "RememberObjects$ Targeted | Duration$ AsLongAsInPlay\n"
                       "SVar:DBCantPutCounterPlayer:Mode$ CantPutCounter | ValidPlayer$ Player.IsRemembered | "
                       "Description$ That player can't get counters.\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(hasReason(s, QStringLiteral("CantPutCounter")));
}

TEST(T8_382StaticAbilitiesSingleEffectPieces3P1, CantGainLifeForEnchantedPlayer)
{
    // An Aura enchanting a player: `ValidPlayer$ Player.EnchantedBy` is the player it enchants.
    const QString text =
        QStringLiteral("Name:Test Wound\nManaCost:3 B B\nTypes:Enchantment Aura\nK:Enchant:Player\n"
                       "S:Mode$ CantGainLife | ValidPlayer$ Player.EnchantedBy | Description$ Enchanted player "
                       "can't gain life.\n");
    const FaceSupport s = support(text);
    const LifeStatic spec = LifeStatic::parse(link("Mode$ CantGainLife | ValidPlayer$ Player.EnchantedBy"));
    EXPECT_TRUE(spec.present);
    EXPECT_TRUE(spec.stopsGain);
    EXPECT_TRUE(spec.enchantedBy);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(", ").toStdString();
    EXPECT_FALSE(hasReason(s, QStringLiteral("static:CantGainLife")));
}

TEST(T8_382StaticAbilitiesSingleEffectPieces3P1, CantAttackUnlessPricesEachAttackerFromItsCounters)
{
    // Nils, Discipline Enforcer: `Cost$ X` is the attacker's own counters, so the restriction is priced per attacker.
    const QString text =
        QStringLiteral("Name:Test Enforcer\nManaCost:2 W\nTypes:Legendary Creature Human Cleric\nPT:2/2\n"
                       "S:Mode$ CantAttackUnless | ValidCard$ Creature.HasCounters | Target$ You,Planeswalker.YouCtrl "
                       "| Cost$ X | RememberingAttacker$ True | Description$ Each creature with counters can't attack "
                       "you unless its controller pays {X}.\n"
                       "SVar:X:Remembered$CardCounters.ALL\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(hasReason(s, QStringLiteral("cost:unknown")));
    EXPECT_FALSE(hasReason(s, QStringLiteral("param:RememberingAttacker")));

    const CardFace face = CardScript::parse(text).faces[0];
    ASSERT_EQ(face.statics.size(), 1);
    const CombatRestriction spec = CombatRestriction::parse(face.statics[0], face.svars);
    EXPECT_EQ(spec.kind, CombatRestriction::AttackCost);
    EXPECT_TRUE(spec.rememberingAttacker);
    EXPECT_TRUE(spec.costFromAttacker);
    EXPECT_EQ(spec.costVar, QStringLiteral("X"));
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(", ").toStdString();
}
