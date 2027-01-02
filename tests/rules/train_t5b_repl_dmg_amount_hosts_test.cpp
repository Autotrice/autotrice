/** @file train_t5b_repl_dmg_amount_hosts_test.cpp
 *  @brief DAMAGE-AMOUNT host/filter widening (t5b-repl-dmg-amount-hosts): Command-zone holders, supported
 *         condition gates (Delirium, IsPresent), Count-based `Plus.<SVar>` amounts, literal amounts, half rounded
 *         down, and Effect-hosted amount lines. Made-up cards and SVars.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QString kCardHeader = QStringLiteral("Name:Test Host\nManaCost:2 R\nTypes:Enchantment\n");

ReplacementSpec specOf(const QString &line, const QString &svars)
{
    const CardScript script = CardScript::parse(kCardHeader + line + QLatin1Char('\n') + svars + QLatin1Char('\n'));
    const CardFace &face = script.faces[0];
    EXPECT_EQ(face.replacements.size(), 1);
    return ReplacementSpec::parse(face, face.replacements[0]);
}

const QString kTwice = QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                                      "SVar:X:ReplaceCount$DamageAmount/Twice");
} // namespace

TEST(ReplDmgAmountHosts, CommandZoneHolderIsAnAmountLine)
{
    // A vanguard / plane / emblem line is held in the command zone: the holder is not a battlefield permanent.
    const ReplacementSpec spec =
        specOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Command | ValidSource$ Card,Emblem | ValidTarget$ "
                              "Permanent,Player | ReplaceWith$ DmgTwice"),
               kTwice);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << spec.reason().toStdString();
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::Double);
}

TEST(ReplDmgAmountHosts, DeliriumGateIsRead)
{
    const ReplacementSpec spec = specOf(
        QStringLiteral("R:Event$ DamageDone | Delirium$ True | ActiveZones$ Battlefield | ValidSource$ "
                       "Card.YouCtrl,Emblem.YouCtrl | ValidTarget$ Permanent,Player | IsCombat$ False | ReplaceWith$ "
                       "DamageReplace"),
        QStringLiteral("SVar:DamageReplace:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ "
                       "ReplaceCount$DamageAmount/Twice"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << spec.reason().toStdString();
    EXPECT_TRUE(spec.damageAmount().filter.condition.conditional);
    EXPECT_EQ(spec.damageAmount().filter.condition.named, QStringLiteral("Delirium"));
    EXPECT_TRUE(spec.damageAmount().filter.nonCombatOnly);
}

TEST(ReplDmgAmountHosts, PresenceGateIsRead)
{
    const ReplacementSpec spec =
        specOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | IsPresent$ Enchantment.YouCtrl | "
                              "ValidTarget$ Player | ReplaceWith$ DmgTwice"),
               kTwice);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << spec.reason().toStdString();
    EXPECT_TRUE(spec.damageAmount().filter.condition.hasPresence);
}

TEST(ReplDmgAmountHosts, RevoltGateStaysManual)
{
    // No board fact says "a permanent you controlled left the battlefield this turn", so the gate is not readable.
    const ReplacementSpec spec = specOf(
        QStringLiteral("R:Event$ DamageDone | Revolt$ True | ActiveZones$ Battlefield | ValidSource$ "
                       "Card.YouCtrl,Emblem.YouCtrl | ValidTarget$ Permanent.OppCtrl,Opponent | IsCombat$ False | "
                       "ReplaceWith$ DamageReplace"),
        QStringLiteral("SVar:DamageReplace:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ "
                       "ReplaceCount$DamageAmount/Plus.2"));
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
}

TEST(ReplDmgAmountHosts, LiteralAmountReplaces)
{
    // "If a source would deal 4 or more damage, it deals 3 instead": the bound is read, the amount is a literal.
    const ReplacementSpec spec =
        specOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Permanent,Player | "
                              "DamageAmount$ GE4 | ReplaceWith$ Dmg3"),
               QStringLiteral("SVar:Dmg3:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ 3"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << spec.reason().toStdString();
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::SetTo);
    EXPECT_EQ(spec.damageAmount().amount, 3);
    EXPECT_EQ(spec.damageAmount().filter.amountOp, QStringLiteral("GE"));
    EXPECT_EQ(spec.damageAmount().filter.amountN, 4);
}

TEST(ReplDmgAmountHosts, HalfDownIsRead)
{
    const ReplacementSpec spec =
        specOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player,Permanent | "
                              "ReplaceWith$ DmgHalfDown"),
               QStringLiteral("SVar:DmgHalfDown:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                              "SVar:X:ReplaceCount$DamageAmount/HalfDown"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << spec.reason().toStdString();
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::HalfDown);
}

TEST(ReplDmgAmountHosts, PlusCountSVarIsACount)
{
    // Plus.Y where Y is a count (the holder's power or its counters) is evaluated when the damage is dealt.
    const ReplacementSpec spec = specOf(
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl,Emblem.YouCtrl | "
                       "ValidTarget$ Opponent,Permanent.OppCtrl | ReplaceWith$ DmgPlus"),
        QStringLiteral("SVar:DmgPlus:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ "
                       "ReplaceCount$DamageAmount/Plus.Y\nSVar:Y:Count$CardPower"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << spec.reason().toStdString();
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::Plus);
    EXPECT_TRUE(spec.damageAmount().amountVar.isEmpty() == false);
    EXPECT_EQ(spec.damageAmount().amountVar, QStringLiteral("Count$CardPower"));
}

TEST(ReplDmgAmountHosts, PlusChainedSVarIsACount)
{
    const ReplacementSpec spec =
        specOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Permanent,Player | "
                              "ReplaceWith$ DmgPlus"),
               QStringLiteral("SVar:DmgPlus:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ "
                              "ReplaceCount$DamageAmount/Plus.Y\nSVar:Y:ReplaceCount$DamageAmount/Plus.Z\n"
                              "SVar:Z:Count$CardPower"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << spec.reason().toStdString();
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::Plus);
    EXPECT_EQ(spec.damageAmount().amountVar, QStringLiteral("Count$CardPower"));
}

TEST(ReplDmgAmountHosts, PlusLiteralStaysLiteral)
{
    const ReplacementSpec spec =
        specOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Permanent,Player | "
                              "ReplaceWith$ DmgPlus"),
               QStringLiteral("SVar:DmgPlus:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ "
                              "ReplaceCount$DamageAmount/Plus.2"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << spec.reason().toStdString();
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::Plus);
    EXPECT_EQ(spec.damageAmount().amount, 2);
    EXPECT_TRUE(spec.damageAmount().amountVar.isEmpty());
}

TEST(ReplDmgAmountHosts, DoubleThroughNamedSVar)
{
    const ReplacementSpec spec = specOf(
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl,Emblem.YouCtrl | "
                       "ValidTarget$ Permanent,Player | ReplaceWith$ DmgTwice"),
        QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ Y\n"
                       "SVar:Y:ReplaceCount$DamageAmount/Twice"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << spec.reason().toStdString();
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::Double);
}

TEST(ReplDmgAmountHosts, PermanentRememberedSourceStaysManual)
{
    // A permanent's own line cannot read a remembered set as its source; only an Effect's line can.
    const ReplacementSpec spec =
        specOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Permanent.IsRemembered | "
                              "ValidTarget$ Permanent,Player | ReplaceWith$ DmgTwice"),
               kTwice);
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
}

TEST(ReplDmgAmountHosts, EffectHostedAmountLineIsSupported)
{
    const QMap<QString, QString> svars{
        {"MoltenRealm", "Event$ DamageDone | ActiveZones$ Command | ValidSource$ Card,Emblem | ReplaceWith$ DmgTwice"},
        {"DmgTwice", "DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ MoltenX"},
        {"MoltenX", "ReplaceCount$DamageAmount/Twice"}};
    const EffectStaticSpec spec =
        EffectStaticSpec::parse(ScriptAbility::parse(QStringLiteral(
                                    "DB$ Effect | ReplacementEffects$ MoltenRealm | Duration$ UntilYourNextTurn")),
                                svars);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.replacements.contains(QStringLiteral("MoltenRealm")));
}
