// C3a: Event$ DamageDone | ReplaceWith$ <DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self>: a permanent's
// "damage that would be dealt to you [and other permanents you control] is dealt to CARDNAME instead" line.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardScript card(const QString &line, const QString &body)
{
    return CardScript::parse(QStringLiteral("Name:Test Guard\nManaCost:2 W\nTypes:Creature Human\nPT:2/2\n") + line +
                             QLatin1Char('\n') + body + QLatin1Char('\n'));
}

ReplacementSpec specOf(const QString &line, const QString &body)
{
    const CardScript script = card(line, body);
    const CardFace &face = script.faces[0];
    EXPECT_EQ(face.replacements.size(), 1);
    return ReplacementSpec::parse(face, face.replacements[0]);
}

const QString kSelfBody =
    QStringLiteral("SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card");
} // namespace

TEST(DamageReplaceEffectSpecTest, PlayerRedirectIsSupported)
{
    const ReplacementSpec spec =
        specOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You "
                              "| ReplaceWith$ DmgSelf | DamageTarget$ Self"),
               kSelfBody);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageRedirectLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_TRUE(spec.events & ReplacementSpec::DamageEvent);
    EXPECT_TRUE(spec.damageRedirect.filter.targetYou);
}

TEST(DamageReplaceEffectSpecTest, OtherPermanentsFormIsSupported)
{
    const ReplacementSpec spec = specOf(
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You,Permanent.Other+YouCtrl "
                       "| DamageTarget$ Self | ReplaceWith$ DmgSelf"),
        kSelfBody);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageRedirectLine);
    EXPECT_TRUE(spec.damageRedirect.filter.targetYou);
    EXPECT_TRUE(spec.damageRedirect.filter.hasTargetCard);
}

TEST(DamageReplaceEffectSpecTest, SourceFilterIsKept)
{
    const ReplacementSpec spec = specOf(
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Artifact | ValidTarget$ You | "
                       "ReplaceWith$ DmgSelf | DamageTarget$ Self"),
        kSelfBody);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageRedirectLine);
    EXPECT_FALSE(spec.damageRedirect.filter.anySource);
}

TEST(DamageReplaceEffectSpecTest, UnsupportedShapesStayUnsupported)
{
    const QString line = QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                        "ReplaceWith$ DmgSelf | DamageTarget$ Self");
    const auto kindOf = [&](const QString &l, const QString &b) { return specOf(l, b).kind; };
    // An Effect's targets (Remembered, EffectSource, You) are not the holder.
    EXPECT_EQ(kindOf(line, QStringLiteral("SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | "
                                          "VarType$ Card")),
              ReplacementSpec::Unsupported);
    // A follow-up link changes more than the target.
    EXPECT_EQ(kindOf(line, kSelfBody + QStringLiteral(" | SubAbility$ Exile")), ReplacementSpec::Unsupported);
    // A condition on the line is not read.
    EXPECT_EQ(kindOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                    "ReplaceWith$ DmgSelf | DamageTarget$ Self | IsPresent$ Card.Self+untapped"),
                     kSelfBody),
              ReplacementSpec::Unsupported);
    // Not a redirect to Self.
    EXPECT_EQ(kindOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                    "ReplaceWith$ DmgSelf | DamageTarget$ Remembered"),
                     kSelfBody),
              ReplacementSpec::Unsupported);
    // No target filter at all.
    EXPECT_EQ(kindOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ReplaceWith$ DmgSelf | "
                                    "DamageTarget$ Self"),
                     kSelfBody),
              ReplacementSpec::Unsupported);
    // EnKorDmg is a different API (ReplaceSplitDamage).
    EXPECT_EQ(kindOf(line, QStringLiteral("SVar:DmgSelf:DB$ ReplaceSplitDamage | DamageTarget$ Remembered")),
              ReplacementSpec::Unsupported);
}

TEST(DamageReplaceEffectSpecTest, DoublingStaysAnAmountLine)
{
    const ReplacementSpec spec = specOf(
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card,Emblem | ValidTarget$ "
                       "Permanent,Player | ReplaceWith$ DmgTwice"),
        QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ "
                       "X\nSVar:X:ReplaceCount$DamageAmount/Twice"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine);
}

TEST(DamageReplaceEffectSpecTest, RedirectDoesNotVetoTheFace)
{
    const CardScript script = card(
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgSelf | "
                       "DamageTarget$ Self"),
        kSelfBody);
    EXPECT_FALSE(checkSupport(script.faces[0]).vetoedByReplacement);
    const CardScript unread = card(
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgSelf | "
                       "DamageTarget$ Self | IsPresent$ Card.Self+untapped"),
        kSelfBody);
    EXPECT_TRUE(checkSupport(unread.faces[0]).vetoedByReplacement);
}
