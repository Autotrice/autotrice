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
    EXPECT_TRUE(spec.damageRedirect().filter.targetYou);
}

TEST(DamageReplaceEffectSpecTest, OtherPermanentsFormIsSupported)
{
    const ReplacementSpec spec = specOf(
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You,Permanent.Other+YouCtrl "
                       "| DamageTarget$ Self | ReplaceWith$ DmgSelf"),
        kSelfBody);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageRedirectLine);
    EXPECT_TRUE(spec.damageRedirect().filter.targetYou);
    EXPECT_TRUE(spec.damageRedirect().filter.hasTargetCard);
}

TEST(DamageReplaceEffectSpecTest, SourceFilterIsKept)
{
    const ReplacementSpec spec = specOf(
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Artifact | ValidTarget$ You | "
                       "ReplaceWith$ DmgSelf | DamageTarget$ Self"),
        kSelfBody);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageRedirectLine);
    EXPECT_FALSE(spec.damageRedirect().filter.anySource);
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
    // A condition the server can't measure keeps the line unsupported.
    EXPECT_EQ(kindOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                    "ReplaceWith$ DmgSelf | DamageTarget$ Self | CheckSVar$ Missing"),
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
    // t6-repl-dmg-redirect: a gate the server measures no longer vetoes the face.
    const CardScript gated = card(
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgSelf | "
                       "DamageTarget$ Self | IsPresent$ Card.Self+untapped"),
        kSelfBody);
    EXPECT_FALSE(checkSupport(gated.faces[0]).vetoedByReplacement);
}

TEST(DamageReplaceEffectSpecTest, GateOnAPermanentRedirectIsKeptForTheServer)
{
    const ReplacementSpec spec =
        specOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                              "ReplaceWith$ DmgSelf | DamageTarget$ Self | IsPresent$ Card.Self+untapped"),
               kSelfBody);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageRedirectLine);
    EXPECT_TRUE(spec.damageRedirect().filter.condition.conditional);
    EXPECT_TRUE(spec.damageRedirect().filter.condition.isSupported());
}

// RX3: an Effect's once-only `DamageDone` line whose ReplaceEffect body sends the damage to a player, then the
// self-exile tail. Made-up SVars.
#include <libcockatrice/rules/effects/effect_static.h>

namespace
{
const QMap<QString, QString> kRedirectSvars{
    {"Redirect", "Event$ DamageDone | ValidTarget$ You | ValidSource$ Instant,Sorcery | ReplaceWith$ Send | "
                 "DamageTarget$ ReplacedSourceController"},
    {"Send", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | VarType$ Player | "
             "SubAbility$ Exile"},
    {"Exile", "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"}};

EffectStaticSpec effectOf(const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ Effect | ReplacementEffects$ Redirect")),
                                   svars);
}
} // namespace

TEST(DamageReplaceEffectSpecTest, EffectRedirectToSourceControllerIsSupported)
{
    const EffectReplacementLine line = effectReplacementLine(kRedirectSvars.value("Redirect"), kRedirectSvars);
    EXPECT_TRUE(line.retiresEffect);
    const CardFace face;
    const ReplacementSpec spec = ReplacementSpec::parse(face, line.line);
    EXPECT_TRUE(spec.prevention().supported()) << spec.prevention().reasons.join(",").toStdString();
    EXPECT_EQ(spec.prevention().redirectTo, QStringLiteral("ReplacedSourceController"));
    EXPECT_TRUE(spec.prevention().retiresEffect);
    EXPECT_FALSE(spec.prevention().permanentSupported());
    const EffectStaticSpec effect = effectOf(kRedirectSvars);
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
}

TEST(DamageReplaceEffectSpecTest, EffectRedirectToYouIsSupported)
{
    QMap<QString, QString> svars = kRedirectSvars;
    svars["Redirect"] = "Event$ DamageDone | ValidSource$ Creature | IsCombat$ True | ReplaceWith$ Send | "
                        "DamageTarget$ You";
    svars["Send"] = "DB$ ReplaceEffect | VarName$ Affected | VarValue$ You | VarType$ Player | SubAbility$ Exile";
    const EffectReplacementLine line = effectReplacementLine(svars.value("Redirect"), svars);
    const CardFace face;
    const ReplacementSpec spec = ReplacementSpec::parse(face, line.line);
    EXPECT_TRUE(spec.prevention().supported()) << spec.prevention().reasons.join(",").toStdString();
    EXPECT_EQ(spec.prevention().redirectTo, QStringLiteral("You"));
}

TEST(DamageReplaceEffectSpecTest, EffectRedirectStaysManualWithoutTheTailOrWithOtherTargets)
{
    // No self-exile tail: the Effect would not be used up.
    QMap<QString, QString> noTail = kRedirectSvars;
    noTail["Send"] = "DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | VarType$ Player";
    EXPECT_FALSE(effectReplacementLine(noTail.value("Redirect"), noTail).retiresEffect);
    EXPECT_FALSE(effectOf(noTail).supported());
    // A card destination (Remembered, EffectSource) is a later form.
    QMap<QString, QString> card = kRedirectSvars;
    card["Send"] = "DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card | SubAbility$ Exile";
    EXPECT_FALSE(effectReplacementLine(card.value("Redirect"), card).retiresEffect);
    // DamageTarget$ naming another destination than the body.
    QMap<QString, QString> mismatch = kRedirectSvars;
    mismatch["Redirect"] = "Event$ DamageDone | ValidTarget$ You | ReplaceWith$ Send | DamageTarget$ You";
    EXPECT_FALSE(effectReplacementLine(mismatch.value("Redirect"), mismatch).retiresEffect);
    // Another key on the tail.
    QMap<QString, QString> extra = kRedirectSvars;
    extra["Exile"] = "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile | Mandatory$ True";
    EXPECT_FALSE(effectReplacementLine(extra.value("Redirect"), extra).retiresEffect);
}

TEST(DamageReplaceEffectSpecTest, RedirectToNeverReadsAsAPermanentLine)
{
    const ReplacementSpec spec =
        specOf(QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | Prevent$ True | "
                              "RetiresEffect$ True | RedirectTo$ You"),
               QString());
    EXPECT_FALSE(spec.prevention().permanentSupported());
    const ReplacementSpec noRetire =
        specOf(QStringLiteral("R:Event$ DamageDone | ValidTarget$ You | Prevent$ True | RedirectTo$ You"), QString());
    EXPECT_FALSE(noRetire.prevention().supported());
}
