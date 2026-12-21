/** @file t7_017_damage_doubled_or_changed_per_source_test.cpp
 *  @brief Damage doubled or changed per source/target pair: chosen / remembered player filters and the Revolt gate
 *         on `Event$ DamageDone` amount lines. Made-up cards and SVars.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QString &svars)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\nPT:1/1\nR:") + line + QLatin1Char('\n') + svars;
    const CardScript script = CardScript::parse(text);
    const CardFace &face = script.faces[0];
    return ReplacementSpec::parse(face, face.replacements.first());
}

const QString kDoublingSvars = QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                                              "SVar:X:ReplaceCount$DamageAmount/Twice");

ReplacementSpec twice(const QString &filters)
{
    return parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ") + filters +
                         QStringLiteral(" | ReplaceWith$ DmgTwice"),
                     kDoublingSvars);
}

const QString kRevoltSvars =
    QStringLiteral("SVar:DamageReplace:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                   "SVar:X:ReplaceCount$DamageAmount/Plus.2");

ReplacementSpec revolt(const QString &revoltParam)
{
    return parseLine(QStringLiteral("Event$ DamageDone | ") + revoltParam +
                         QStringLiteral(" | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl,Emblem.YouCtrl | "
                                        "ValidTarget$ Permanent.OppCtrl,Opponent | IsCombat$ False | "
                                        "ReplaceWith$ DamageReplace"),
                     kRevoltSvars);
}
} // namespace

TEST(TrainT7_017DamageDoubled, ChosenAndRememberedPlayerFiltersAreRead)
{
    // Bitter Feud: a source controlled by a chosen or remembered player, and the other chosen player.
    const ReplacementSpec feud =
        twice(QStringLiteral("ValidSource$ Card.RememberedPlayerCtrl,Emblem.RememberedPlayerCtrl | "
                             "ValidTarget$ Permanent.ChosenCtrl,Player.Chosen"));
    EXPECT_EQ(feud.kind, ReplacementSpec::DamageAmountLine) << feud.label.toStdString();
    EXPECT_EQ(feud.damageAmount.mode, ReplacementSpec::DamageAmount::Double);
    EXPECT_TRUE(feud.damageAmount.filter.permanentSupported());
    EXPECT_TRUE(feud.damageAmount.filter.targetChosenPlayer);
    EXPECT_TRUE(feud.damageAmount.filter.hasTargetCard);

    // The other direction: a source controlled by the chosen player, and the remembered player.
    const ReplacementSpec reverse =
        twice(QStringLiteral("ValidSource$ Card.ChosenCtrl,Emblem.ChosenCtrl | "
                             "ValidTarget$ Permanent.RememberedPlayerCtrl,Player.IsRemembered"));
    EXPECT_EQ(reverse.kind, ReplacementSpec::DamageAmountLine) << reverse.label.toStdString();
    EXPECT_TRUE(reverse.damageAmount.filter.targetRememberedPlayer);
    EXPECT_TRUE(reverse.damageAmount.filter.hasTargetCard);

    // Sawhorn Nemesis and The Countdown Is at One: only the target half names a player.
    EXPECT_EQ(twice(QStringLiteral("ValidSource$ Card,Emblem | ValidTarget$ Permanent.ChosenCtrl,Player.Chosen")).kind,
              ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(twice(QStringLiteral("ValidTarget$ Player.IsRemembered")).kind, ReplacementSpec::DamageAmountLine);
}

TEST(TrainT7_017DamageDoubled, EnchantedPlayerTargetIsRead)
{
    // Curse of Bloodletting: the Aura's victim is the player it is attached to.
    const ReplacementSpec curse = twice(QStringLiteral("ValidTarget$ Player.EnchantedBy"));
    EXPECT_EQ(curse.kind, ReplacementSpec::DamageAmountLine) << curse.label.toStdString();
    EXPECT_TRUE(curse.damageAmount.filter.targetEnchantedByHolder);
    EXPECT_TRUE(curse.damageAmount.filter.permanentSupported());
}

TEST(TrainT7_017DamageDoubled, RevoltGateIsReadAsTheCountGate)
{
    // Aether Revolt: "if a permanent you controlled left the battlefield this turn", read as Count$Revolt.1.0.
    const ReplacementSpec aether = revolt(QStringLiteral("Revolt$ True"));
    EXPECT_EQ(aether.kind, ReplacementSpec::DamageAmountLine) << aether.label.toStdString();
    EXPECT_EQ(aether.damageAmount.mode, ReplacementSpec::DamageAmount::Plus);
    EXPECT_EQ(aether.damageAmount.amount, 2);
    EXPECT_TRUE(aether.damageAmount.filter.condition.conditional);
    EXPECT_EQ(aether.damageAmount.filter.condition.svarName, QStringLiteral("Count$Revolt.1.0"));
    EXPECT_TRUE(aether.damageAmount.filter.permanentSupported());

    // Only the True form is a condition; anything else stays manual.
    EXPECT_NE(revolt(QStringLiteral("Revolt$ False")).kind, ReplacementSpec::DamageAmountLine);
}

TEST(TrainT7_017DamageDoubled, StillManualFormsStayRefused)
{
    // A card the holder remembers is not a player: the remembered set is read by the held-set check, not here.
    EXPECT_NE(twice(QStringLiteral("ValidSource$ Card.IsRemembered")).kind, ReplacementSpec::DamageAmountLine);
    // A player form the damage check does not read.
    EXPECT_NE(twice(QStringLiteral("ValidTarget$ Player.Other")).kind, ReplacementSpec::DamageAmountLine);
    // A plain prevention line keeps its old refusals: the chosen player of a ChoosePlayer link is not read there.
    const ReplacementSpec chosen =
        parseLine(QStringLiteral("Event$ DamageDone | Prevent$ True | ValidSource$ Creature.ChosenCtrl"), QString());
    EXPECT_FALSE(chosen.prevention.supported());

    // Rock Hydra: a ReplaceDamage body with a further link has no handler yet.
    const ReplacementSpec hydra =
        parseLine(QStringLiteral("Event$ DamageDone | ValidTarget$ Card.Self | ReplaceWith$ ReplaceDamage | "
                                 "PreventionEffect$ True | AlwaysReplace$ True"),
                  QStringLiteral("SVar:ReplaceDamage:DB$ ReplaceDamage | Amount$ Z | SubAbility$ DBCounter\n"
                                 "SVar:Z:ReplaceCount$DamageAmount/LimitMax.Y\n"
                                 "SVar:Y:Count$CardCounters.P1P1\n"
                                 "SVar:DBCounter:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | "
                                 "CounterNum$ 1"));
    EXPECT_NE(hydra.kind, ReplacementSpec::DamageAmountLine);

    // Pariah's Shield: the "while equipped" gate names the equipped creature, which no selector reads yet.
    const ReplacementSpec pariah =
        parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                 "ReplaceWith$ DmgEquipped | IsPresent$ Card.equipping | PresentDefined$ Self | "
                                 "DamageTarget$ Equipped"),
                  QStringLiteral("SVar:DmgEquipped:DB$ ReplaceSplitDamage | DamageTarget$ Equipped"));
    EXPECT_NE(pariah.kind, ReplacementSpec::DamageBodyLine);
}
