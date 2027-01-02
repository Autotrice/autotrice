// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// AlterAttribute: the support side. The resolve side is game/effects/alter_attribute_handler.cpp in the network
// library.
//
// "Suspect target creature" (CR 701.60): the permanent becomes suspected, which gives it menace and stops it blocking
// until it leaves the battlefield. `Attributes$ Suspected` on the source itself, an enchanted permanent, a remembered
// or targeted permanent. Un-suspecting (`Activate$ False`) stays manual.
//
// `Attributes$ Solved`, `Plotted`, `Saddled` and `Harnessed` are the one-way per-card
// designations the resolve side sets (the shape check accepts them; what reads them lives elsewhere).
//
// `Attributes$ Commander` (no `Activate`) makes the card its owner's commander (the commander list, its tax
// counter and its damage counters, in a Commander game; `IncludeAllComponentCards$` only matters for a double-faced
// card's other face and is read). Demoting (`Activate$ False`, `Defined$ ValidAll`) stays manual.
//
// CR 723: `Attributes$ Prepared` gives a permanent that has a prepare spell the prepared designation,
// `Activate$ False` takes it away. Casting the copy of the prepare spell stays manual (see CardFace::prepareSpell).

#include "alter_attribute.h"

#include "../card_script.h"
#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "alter_attribute_spec.h"
#include "effect_spec_cache.h"

namespace rules
{

AlterAttributeSpec AlterAttributeSpec::parse(const ScriptAbility &ability)
{
    AlterAttributeSpec spec;
    spec.attributes = ability.param(QStringLiteral("Attributes")).trimmed();
    spec.hasActivate = ability.has(QStringLiteral("Activate"));
    spec.activateValue = ability.param(QStringLiteral("Activate")).trimmed();
    spec.activateTrue = spec.activateValue.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
    spec.activateFalse = spec.activateValue.compare(QLatin1String("False"), Qt::CaseInsensitive) == 0;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    }
    spec.targetMin = ability.param(QStringLiteral("TargetMin")).trimmed();
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    spec.definedRaw = ability.param(QStringLiteral("Defined")).trimmed();
    if (spec.hasDefined) {
        spec.defined = DefinedSpec::parse(spec.definedRaw);
    }
    spec.rememberAltered = ability.param(QStringLiteral("RememberAltered")).trimmed();
    return spec;
}

std::shared_ptr<const AlterAttributeSpec> AlterAttributeSpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<AlterAttributeSpec>(ability, AlterAttributeSpec::parse);
}

namespace
{

QStringList checkAlterAttribute(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Attributes", "RememberAltered"};
    static const QSet<QString> commanderAllowed = {"ValidTgts",  "TargetMin",       "TargetMax",
                                                   "Attributes", "RememberAltered", "IncludeAllComponentCards"};
    const std::shared_ptr<const AlterAttributeSpec> spec = AlterAttributeSpec::cached(ability);
    const QString &attributes = spec->attributes;
    // Only the designation can be taken away (`Activate$ False` = unprepare, CR 723.3b).
    const bool prepared = attributes == QLatin1String("Prepared");
    // Suspected: `Activate$ False` un-suspects (Absolving Lammasu), `Activate$ True` is the same as omitting it.
    const bool validSuspectActivate = !spec->hasActivate || spec->activateTrue || spec->activateFalse;
    // One-way per-card designations. `Activate$ False` (un-solving, un-plotting...) is not a rule
    // of the game, so such a line keeps its attribute reason and its unknown `Activate` parameter.
    const bool oneWay = attributes == QLatin1String("Solved") || attributes == QLatin1String("Plotted") ||
                        attributes == QLatin1String("Saddled") || attributes == QLatin1String("Harnessed");
    ScriptAbility rest = ability;
    if ((prepared && spec->activateValue == QLatin1String("False")) ||
        (attributes == QLatin1String("Suspected") && validSuspectActivate)) {
        rest.params.removeIf(
            [](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Activate"); });
    }
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined"); });
    const bool commander = attributes == QLatin1String("Commander") && !spec->hasActivate;
    QStringList reasons = checkLinkParams(rest, commander ? commanderAllowed : allowed, playerChosen);
    if (attributes != QLatin1String("Suspected") && !prepared && !(oneWay && !spec->hasActivate) && !commander) {
        reasons.append(QStringLiteral("attribute:") + (attributes.isEmpty() ? QStringLiteral("none") : attributes));
    }
    if (spec->hasValidTgts) {
        if (!spec->definedRaw.isEmpty() && spec->definedRaw != QLatin1String("Targeted")) {
            reasons.append(QStringLiteral("targets:AlterAttribute.defined"));
        } else if (spec->validTgts.players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (spec->hasDefined) {
        // The shared Defined reader owns which forms a link can name: whatever it resolves (a trigger's card,
        // the card a ChooseCard link chose, a filtered target...) is read by the handler through definedresolver.
        // A spelling it does not know keeps this API's one reason, so the card still shows as blocked here.
        if (spec->defined.kind == DefinedSpec::Unsupported) {
            reasons.append(QStringLiteral("defined:AlterAttribute"));
        } else {
            reasons.append(spec->defined.reasons(ability.api, true));
        }
    }
    return reasons;
}

} // namespace

EtbPrepared EtbPrepared::parse(const QString &keyword, const QMap<QString, QString> &svars)
{
    EtbPrepared out;
    const QStringList parts = keyword.split(QLatin1Char(':'));
    if (parts.size() < 3 || parts.value(0).trimmed() != QLatin1String("ETBReplacement") ||
        parts.value(1).trimmed() != QLatin1String("Other")) {
        return out;
    }
    const ScriptAbility link = ScriptAbility::parse(svars.value(parts.value(2).trimmed()));
    if (!link.isValid() || link.kind != QLatin1String("DB") || link.api != QLatin1String("AlterAttribute") ||
        AlterAttributeSpec::cached(link)->attributes != QLatin1String("Prepared")) {
        return out; // some other "as it enters" line: not this spec
    }
    out.present = true;
    if (parts.size() != 3) {
        out.unsupported.append(QStringLiteral("keyword:ETBReplacement.prepared.variant"));
    }
    for (const auto &entry : link.params) {
        const QString key = entry.first.trimmed();
        if (key != QLatin1String("Attributes") && key != QLatin1String("SpellDescription") &&
            key != QLatin1String("StackDescription")) {
            out.unsupported.append(QStringLiteral("keyword:ETBReplacement.prepared.") + key);
        }
    }
    return out;
}

void registerAlterAttributeChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkAlterAttribute);
    check.changesBoard = true;
    registry.add(QStringLiteral("AlterAttribute"), check);
}

} // namespace rules
