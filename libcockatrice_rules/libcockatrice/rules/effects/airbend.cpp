// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Airbend (Avatar: The Last Airbender): the support side. The resolve side is game/effects/airbend_handler.cpp in
// the network library.
//
// "To airbend a permanent or card, exile it. If a card is exiled this way, its owner may cast it from exile by paying
// {2} rather than paying its mana cost."
// Supported: the targets (ValidTgts$, one or several, up to N with TargetMin$/TargetMax$, TgtZone$ Battlefield and/or
// Stack) or a Defined$ subject (Targeted, TriggeredTarget, Valid <selector>...). Player targets and every other
// parameter are refused with their own reason.

#include "../check_context.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "airbend_spec.h"
#include "effect_spec_cache.h"

namespace rules
{

QString AirbendSpec::exileOrigin() const
{
    if (tgtZones.isEmpty()) {
        return QStringLiteral("Battlefield");
    }
    QStringList names;
    names.reserve(tgtZones.size());
    for (const TgtZone zone : tgtZones) {
        names.append(zone == TgtZone::Stack ? QStringLiteral("Stack") : QStringLiteral("Battlefield"));
    }
    return names.join(QLatin1Char(','));
}

AirbendSpec AirbendSpec::parse(const ScriptAbility &ability)
{
    AirbendSpec spec;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    }
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    spec.defined = DefinedSpec::parse(defined.isEmpty() ? QStringLiteral("Self") : defined);
    spec.hasTgtZone = ability.has(QStringLiteral("TgtZone"));
    if (spec.hasTgtZone) {
        for (const QString &zone :
             splitTrimmed(ability.param(QStringLiteral("TgtZone")), QLatin1Char(','), Qt::KeepEmptyParts)) {
            if (zone == QLatin1String("Battlefield")) {
                spec.tgtZones.append(TgtZone::Battlefield);
            } else if (zone == QLatin1String("Stack")) {
                spec.tgtZones.append(TgtZone::Stack);
            } else {
                spec.invalidTgtZones.append(zone);
            }
        }
    }
    return spec;
}

std::shared_ptr<const AirbendSpec> AirbendSpec::cached(const ScriptAbility &link)
{
    return detail::cachedLinkSpec<AirbendSpec>(link, &AirbendSpec::parse);
}

namespace
{

QStringList checkAirbend(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Defined"};
    // TgtZone$ is read here rather than by the shared target reader: the Airbend handler picks the target on the
    // battlefield, on a stack, or on both.
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("TgtZone"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen, svars);
    const std::shared_ptr<const AirbendSpec> spec = AirbendSpec::cached(ability);
    if (spec->hasValidTgts && spec->validTgts.players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    if (spec->hasTgtZone) {
        if (!spec->hasValidTgts) {
            reasons.append(QStringLiteral("param:Airbend.TgtZone"));
        }
        for (const QString &zone : spec->invalidTgtZones) {
            reasons.append(QStringLiteral("param:Airbend.TgtZone.") + zone);
        }
    }
    if (!spec->hasValidTgts && !spec->hasDefined) {
        reasons.append(QStringLiteral("targets:none"));
    }
    return reasons;
}

} // namespace

void registerAirbendChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkAirbend);
    check.changesBoard = true;
    registry.add(QStringLiteral("Airbend"), check);
}

} // namespace rules
