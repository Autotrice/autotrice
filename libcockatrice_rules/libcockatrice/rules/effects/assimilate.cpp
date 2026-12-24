// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Assimilate: the support side. The resolve side is game/effects/assimilate_handler.cpp in the network library.
//
// "Assimilate target creature card from a graveyard" = put it onto the battlefield under the caster's control with a
// +1/+1 counter; it is a Borg artifact creature and loses its other creature types. That is a graveyard-to-battlefield
// `ChangeZone | GainControl$ True | WithCountersType$ P1P1 | StaticEffect$ <permanent animation>`, so the link is
// rewritten to that and checked (and, on the server, resolved) as one. The targeted graveyard form
// (`TgtZone$ Graveyard | ValidTgts$ <creature selector>` with a plain target count) and the `Defined$` forms the
// ChangeZone rewrite applies its animation and counter to (the card itself or a triggered card) are supported; a
// battlefield target, a chosen or remembered card, both a target and Defined$, and `TargetsForEachPlayer$` stay
// manual.

#include "../defined_spec.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

const QString kAssimilateSvar = QStringLiteral("__AssimilateEffect__");

} // namespace

ScriptAbility assimilateAsChangeZone(const ScriptAbility &link)
{
    ScriptAbility out;
    out.kind = link.kind;
    out.api = QStringLiteral("ChangeZone");
    for (const auto &pair : link.params) {
        if (pair.first == QLatin1String("TgtZone")) {
            continue;
        }
        out.params.append(pair);
    }
    out.params.append({QStringLiteral("Origin"), QStringLiteral("Graveyard")});
    out.params.append({QStringLiteral("Destination"), QStringLiteral("Battlefield")});
    out.params.append({QStringLiteral("GainControl"), QStringLiteral("True")});
    out.params.append({QStringLiteral("WithCountersType"), QStringLiteral("P1P1")});
    out.params.append({QStringLiteral("StaticEffect"), kAssimilateSvar});
    return out;
}

QMap<QString, QString> assimilateSvars(const QMap<QString, QString> *svars)
{
    QMap<QString, QString> map = svars ? *svars : QMap<QString, QString>();
    map.insert(kAssimilateSvar, QStringLiteral("Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Artifact & "
                                               "Borg | RemoveCreatureTypes$ True"));
    return map;
}

namespace
{

QStringList checkAssimilate(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    QStringList reasons;
    // What the rewrite supplies itself must not also be written on the link.
    for (const char *key : {"Origin", "Destination", "GainControl", "WithCountersType", "WithCountersAmount",
                            "StaticEffect", "RememberTargets", "TargetsForEachPlayer"}) {
        if (ability.has(QString::fromLatin1(key))) {
            reasons.append(QStringLiteral("param:Assimilate.%1").arg(QString::fromLatin1(key)));
        }
    }
    const bool defined = ability.has(QStringLiteral("Defined"));
    if (defined) {
        // The defined card form names its card instead of an arrow. The rewritten ChangeZone
        // applies the Borg animation and the +1/+1 counter only to the card itself or to a
        // triggered card (Defined$ Self / TriggeredCard / TriggeredNewCard...); a chosen or
        // remembered card, a target or an attached permanent is moved without them.
        const DefinedSpec spec = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
        if (ability.has(QStringLiteral("ValidTgts")) || !spec.isSupported() ||
            (spec.kind != DefinedSpec::Self && spec.kind != DefinedSpec::Triggered &&
             spec.kind != DefinedSpec::TriggeredNew)) {
            reasons.append(QStringLiteral("param:Assimilate.Defined"));
        }
    } else {
        if (!ability.has(QStringLiteral("ValidTgts"))) {
            reasons.append(QStringLiteral("targets:Assimilate"));
        }
        if (ability.param(QStringLiteral("TgtZone")).trimmed() != QLatin1String("Graveyard")) {
            reasons.append(QStringLiteral("param:Assimilate.TgtZone"));
        }
    }
    if (!reasons.isEmpty()) {
        return reasons;
    }
    const EffectCheck *zone = EffectRegistry::instance().find(QStringLiteral("ChangeZone"));
    if (!zone) {
        return {QStringLiteral("api:Assimilate")};
    }
    const ScriptAbility rewritten = assimilateAsChangeZone(ability);
    const QMap<QString, QString> extended = assimilateSvars(svars);
    reasons = zone->checkWithSvars ? zone->checkWithSvars(rewritten, playerChosen, &extended)
                                   : zone->check(rewritten, playerChosen);
    for (QString &reason : reasons) {
        reason.replace(QStringLiteral("ChangeZone"), QStringLiteral("Assimilate"));
    }
    return reasons;
}

} // namespace

void registerAssimilateChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkAssimilate(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkAssimilate;
    check.changesBoard = true;
    registry.add(QStringLiteral("Assimilate"), check);
}

} // namespace rules
