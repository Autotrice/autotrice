// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PLAY_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PLAY_SPEC_H

#include "../card_script.h"
#include "../rules_primitives.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of a `Play` link read by `play_handler.cpp`.
struct PlaySpec
{
    bool allowRepeats = false;
    QString amount;
    QString anySupportedCard;
    bool hasConditionCheckSVar = false;
    QString controller;
    bool hasCopyCard = false;
    bool copyCard = false;
    bool copyFromChosenName = false;
    bool hasDefined = false;
    QString defined;
    bool hasForgetPlayed = false;
    bool forgetPlayed = false;
    bool forgetRemembered = false;
    bool imprintPlayed = false;
    bool optional = false;
    bool hasOrOtherConditionSVarCompare = false;
    bool randomCopied = false;
    bool hasRememberPlayed = false;
    bool rememberPlayed = false;
    bool replaceGraveyardIsExile = false;
    bool hasReplaceGraveyardValid = false;
    QString replaceGraveyardValid;
    bool suspendCast = false;
    bool hasTgtZone = false;
    QString tgtZone;
    bool hasValid = false;
    QString validRaw;
    bool hasValidSA = false;
    QString validSARaw;
    QStringList validSAs;
    QString validSAOrSpell;
    bool hasValidTgts = false;
    bool hasValidZone = false;
    QString validZoneRaw;
    QString validZone;
    bool withoutManaCost = false;

    static PlaySpec parse(const ScriptAbility &ability)
    {
        PlaySpec spec;
        spec.allowRepeats = ability.param(QStringLiteral("AllowRepeats")).trimmed() == QLatin1String("True");
        spec.amount = ability.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
        spec.anySupportedCard = ability.param(QStringLiteral("AnySupportedCard")).trimmed();
        spec.hasConditionCheckSVar = ability.has(QStringLiteral("ConditionCheckSVar"));
        spec.controller = ability.param(QStringLiteral("Controller")).trimmed();
        spec.hasCopyCard = ability.has(QStringLiteral("CopyCard"));
        spec.copyCard = ability.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True");
        spec.copyFromChosenName =
            ability.param(QStringLiteral("CopyFromChosenName")).trimmed() == QLatin1String("True");
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.hasForgetPlayed = ability.has(QStringLiteral("ForgetPlayed"));
        spec.forgetPlayed = ability.param(QStringLiteral("ForgetPlayed")).trimmed() == QLatin1String("True");
        spec.forgetRemembered = ability.param(QStringLiteral("ForgetRemembered")).trimmed() == QLatin1String("True");
        spec.imprintPlayed = ability.param(QStringLiteral("ImprintPlayed")).trimmed() == QLatin1String("True");
        spec.optional = ability.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True");
        spec.hasOrOtherConditionSVarCompare = ability.has(QStringLiteral("OrOtherConditionSVarCompare"));
        spec.randomCopied = ability.param(QStringLiteral("RandomCopied")).trimmed() == QLatin1String("True");
        spec.hasRememberPlayed = ability.has(QStringLiteral("RememberPlayed"));
        spec.rememberPlayed = ability.param(QStringLiteral("RememberPlayed")).trimmed() == QLatin1String("True");
        spec.replaceGraveyardIsExile =
            ability.param(QStringLiteral("ReplaceGraveyard")).trimmed() == QLatin1String("Exile");
        spec.hasReplaceGraveyardValid = ability.has(QStringLiteral("ReplaceGraveyardValid"));
        spec.replaceGraveyardValid = ability.param(QStringLiteral("ReplaceGraveyardValid")).trimmed();
        spec.suspendCast = ability.param(QStringLiteral("SuspendCast")).trimmed() == QLatin1String("True");
        spec.hasTgtZone = ability.has(QStringLiteral("TgtZone"));
        spec.tgtZone = ability.param(QStringLiteral("TgtZone")).trimmed();
        spec.hasValid = ability.has(QStringLiteral("Valid"));
        spec.validRaw = ability.param(QStringLiteral("Valid"));
        spec.hasValidSA = ability.has(QStringLiteral("ValidSA"));
        spec.validSARaw = ability.param(QStringLiteral("ValidSA"));
        if (spec.hasValidSA) {
            spec.validSAs = splitTrimmed(spec.validSARaw, QLatin1Char(','));
        }
        spec.validSAOrSpell = ability.param(QStringLiteral("ValidSA"), QStringLiteral("Spell")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.hasValidZone = ability.has(QStringLiteral("ValidZone"));
        spec.validZoneRaw = ability.param(QStringLiteral("ValidZone"));
        spec.validZone = spec.validZoneRaw.trimmed();
        spec.withoutManaCost = ability.param(QStringLiteral("WithoutManaCost")).trimmed() == QLatin1String("True");
        return spec;
    }

    static std::shared_ptr<const PlaySpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<PlaySpec>(ability, &PlaySpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PLAY_SPEC_H
