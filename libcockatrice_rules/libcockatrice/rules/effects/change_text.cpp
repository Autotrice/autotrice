// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// ChangeText: the support side. The resolve side is game/effects/change_text_handler.cpp in the network
// library.
//
// Supported: the "replace one word with another" forms that name no card: `ChangeColorWord$ Choose Choose` (one
// colour word for another), `ChangeTypeWord$ ChooseBasicLandType ChooseBasicLandType` (one basic land type for
// another) and `ChangeTypeWord$ ChooseCreatureType <creature type|ChooseCreatureType>` (one creature type for a
// named one or another chosen one), on one targeted spell or permanent (`ValidTgts$ Card|Permanent`, `TgtZone$`
// limited to the stack and the battlefield), `Duration$ Permanent` (or no `Duration$`: Forge's default is
// permanent). The caster is asked for each `Choose*` word when the link resolves.
// Everything else stays manual: a fixed first word, `Defined$` subjects other than the targeted parent link, other
// durations.

#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../rules_primitives.h"
#include "change_text_spec.h"
#include "effect_spec_cache.h"

namespace rules
{

ChangeTextSpec ChangeTextSpec::parse(const ScriptAbility &ability)
{
    ChangeTextSpec spec;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    if (spec.hasDefined) {
        spec.defined = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
        spec.isParentTarget = spec.defined.kind == DefinedSpec::Targeted && spec.defined.usesParentTarget();
    }
    spec.hasChangeColorWord = ability.has(QStringLiteral("ChangeColorWord"));
    spec.changeColorWordRaw = ability.param(QStringLiteral("ChangeColorWord"));
    spec.changeColorWord = spec.changeColorWordRaw.trimmed();
    spec.colorWordOk = spec.changeColorWord == QLatin1String("Choose Choose");

    spec.hasChangeTypeWord = ability.has(QStringLiteral("ChangeTypeWord"));
    spec.changeTypeWord = ability.param(QStringLiteral("ChangeTypeWord")).trimmed();
    spec.typeWords = spec.changeTypeWord.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const auto chosenTypeWord = [](const QString &word) {
        return word == QLatin1String("ChooseBasicLandType") || word == QLatin1String("ChooseCreatureType");
    };
    if (spec.typeWords.size() == 2 && chosenTypeWord(spec.typeWords[0])) {
        spec.typeWordOk =
            spec.typeWords[0] == QLatin1String("ChooseCreatureType")
                ? spec.typeWords[1] == QLatin1String("ChooseCreatureType") || !chosenTypeWord(spec.typeWords[1])
                : spec.typeWords[1] == QLatin1String("ChooseBasicLandType");
    }
    spec.isCreatureType = !spec.hasChangeColorWord && spec.changeTypeWord.contains(QLatin1String("ChooseCreatureType"));

    spec.hasForbiddenNewTypes = ability.has(QStringLiteral("ForbiddenNewTypes"));
    spec.forbiddenNewTypesRaw = ability.param(QStringLiteral("ForbiddenNewTypes"));
    spec.forbiddenNewTypes = splitTrimmed(spec.forbiddenNewTypesRaw, QLatin1Char(','), Qt::KeepEmptyParts);

    spec.duration = ability.param(QStringLiteral("Duration")).trimmed();
    spec.validDuration = spec.duration.isEmpty() || spec.duration == QLatin1String("Permanent");

    spec.hasTgtZone = ability.has(QStringLiteral("TgtZone"));
    if (spec.hasTgtZone) {
        for (const QString &zone : ability.param(QStringLiteral("TgtZone")).split(QLatin1Char(','))) {
            const QString z = zone.trimmed();
            if (z != QLatin1String("Stack") && z != QLatin1String("Battlefield")) {
                spec.validTgtZone = false;
                break;
            }
        }
    }
    return spec;
}

std::shared_ptr<const ChangeTextSpec> ChangeTextSpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<ChangeTextSpec>(ability, ChangeTextSpec::parse);
}

namespace
{

QStringList checkChangeText(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TgtZone", "ChangeColorWord",  "ChangeTypeWord",
                                          "Duration",  "Defined", "ForbiddenNewTypes"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const std::shared_ptr<const ChangeTextSpec> spec = ChangeTextSpec::cached(ability);
    // A ChangeText reached from a parent link reads that link's target (`Defined$ ParentTarget`); its own
    // ValidTgts$ names one directly. chain checks whether a parent target exists.
    if (!spec->hasValidTgts && !spec->isParentTarget) {
        reasons.append(QStringLiteral("targets:ChangeText"));
    }
    if (spec->hasChangeColorWord == spec->hasChangeTypeWord) {
        reasons.append(QStringLiteral("param:ChangeText.words"));
    } else if (spec->hasChangeColorWord ? !spec->colorWordOk : !spec->typeWordOk) {
        reasons.append(
            QStringLiteral("param:ChangeText.%1").arg(spec->hasChangeColorWord ? "ChangeColorWord" : "ChangeTypeWord"));
    }
    // ForbiddenNewTypes$ limits the replacement the caster picks (Artificial Evolution: not Wall). Only a chosen
    // creature type has such a pick; the server drops the named types from the offered words.
    if (spec->hasForbiddenNewTypes) {
        const bool chosenCreatureReplacement = spec->typeWords.size() == 2 &&
                                               spec->typeWords[0] == QLatin1String("ChooseCreatureType") &&
                                               spec->typeWords[1] == QLatin1String("ChooseCreatureType");
        const bool named = !spec->forbiddenNewTypesRaw.trimmed().isEmpty();
        if (!chosenCreatureReplacement || !named) {
            reasons.append(QStringLiteral("param:ChangeText.ForbiddenNewTypes"));
        }
    }
    // Duration$ Permanent is the only span the server keeps: the text change is an annotation on the card, kept as
    // long as the object stays where it is, and nothing reverts it at end of turn. An absent Duration is Forge's
    // default, Permanent (Crystal Spray, Trait Doctoring, Whim of Volrath name none).
    if (!spec->validDuration) {
        reasons.append(QStringLiteral("param:ChangeText.Duration"));
    }
    if (!spec->validTgtZone) {
        reasons.append(QStringLiteral("param:ChangeText.TgtZone"));
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerChangeTextChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkChangeText);
    check.changesBoard = true;
    registry.add(QStringLiteral("ChangeText"), check);
}

} // namespace rules
