/** @file t6_repl_dmg_redirect_test.cpp
 *  @brief t6-repl-dmg-redirect: a DamageDone redirect whose damage goes to the permanent an aura or equipment is
 *         attached to, and a permanent's own redirect gated by `IsPresent$` ("as long as CARDNAME is untapped").
 *         Uses made-up scripts in the shapes the Forge cards use.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ReplacementSpec specOf(const QMap<QString, QString> &svars, const QString &line)
{
    CardFace scratch;
    scratch.svars = svars;
    return ReplacementSpec::parse(scratch, ScriptAbility::parse(line));
}

const QMap<QString, QString> kAttachedSvars{
    {"DmgEnchanted", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ Enchanted | VarType$ Card"}};
} // namespace

// Pariah: all damage that would be dealt to you is dealt to the enchanted creature instead.
TEST(T6ReplDmgRedirect, EnchantedDestinationIsPlanned)
{
    const ReplacementSpec spec =
        specOf(kAttachedSvars, QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You"
                                              " | ReplaceWith$ DmgEnchanted | DamageTarget$ Enchanted"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody().api, ReplacementSpec::DamageBody::Redirect);
    EXPECT_EQ(spec.damageBody().redirectTo, ReplacementSpec::DamageBody::AttachedTo);
    EXPECT_TRUE(spec.damageBody().filter.targetYou);
}

// With Great Power: the same line beside unrelated SVars (its X count).
TEST(T6ReplDmgRedirect, EnchantedDestinationIsPlannedBesideOtherSvars)
{
    QMap<QString, QString> svars = kAttachedSvars;
    svars.insert(QStringLiteral("X"), QStringLiteral("Count$Valid Aura.AttachedTo Creature.EnchantedBy/Times.2"));
    const ReplacementSpec spec =
        specOf(svars, QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You"
                                     " | ReplaceWith$ DmgEnchanted | DamageTarget$ Enchanted"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody().redirectTo, ReplacementSpec::DamageBody::AttachedTo);
}

// Martyrs of Korlis: as long as it is untapped, damage to you from artifacts is dealt to it instead. The
// `IsPresent$` gate is measured from the holder when the damage is matched.
TEST(T6ReplDmgRedirect, SelfRedirectWithUntappedGateIsPlanned)
{
    const QMap<QString, QString> svars{
        {"DmgMe", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card"}};
    const ReplacementSpec spec =
        specOf(svars, QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Artifact | "
                                     "ValidTarget$ You | ReplaceWith$ DmgMe | IsPresent$ Card.Self+untapped | "
                                     "DamageTarget$ Self"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageRedirectLine);
    EXPECT_TRUE(spec.damageRedirect().filter.condition.conditional);
    EXPECT_TRUE(spec.damageRedirect().filter.condition.isSupported());
    EXPECT_FALSE(spec.damageRedirect().filter.anySource);
    EXPECT_TRUE(spec.damageRedirect().filter.targetYou);
}

// Veteran Bodyguard / Weathered Bodyguards: the same gate, with and without `IsCombat$ True`.
TEST(T6ReplDmgRedirect, CombatSelfRedirectWithUntappedGateIsPlanned)
{
    const QMap<QString, QString> svars{
        {"DmgSelf", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card"}};
    const ReplacementSpec combat =
        specOf(svars, QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Creature.unblocked | "
                                     "ValidTarget$ You | ReplaceWith$ DmgSelf | IsCombat$ True | "
                                     "IsPresent$ Card.Self+untapped | DamageTarget$ Self"));
    EXPECT_EQ(combat.kind, ReplacementSpec::DamageRedirectLine);
    EXPECT_TRUE(combat.damageRedirect().filter.combatOnly);
    EXPECT_TRUE(combat.damageRedirect().filter.condition.conditional);
}

// A gate the server can't measure keeps the line manual.
TEST(T6ReplDmgRedirect, UnmeasurableGateStaysManual)
{
    const QMap<QString, QString> svars{
        {"DmgMe", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card"}};
    const ReplacementSpec spec =
        specOf(svars, QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                     "ReplaceWith$ DmgMe | CheckSVar$ Missing | DamageTarget$ Self"));
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
}

// An Effect's line has no board of its own to measure an `IsPresent$` gate from: it stays manual.
TEST(T6ReplDmgRedirect, GateOnAnEffectsLineStaysManual)
{
    const QMap<QString, QString> svars{
        {"Send", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card"},
        {"DamageEvent", "Event$ DamageDone | ValidTarget$ You | ReplaceWith$ Send | IsPresent$ Card.Self+untapped | "
                        "DamageTarget$ Remembered"}};
    const ReplacementSpec spec = specOf(svars, svars.value(QStringLiteral("DamageEvent")));
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
}
