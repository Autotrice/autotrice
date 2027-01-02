// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ATTACH_EFFECT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ATTACH_EFFECT_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../player_spec.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of an `Attach` / `Unattach` link read by `attach_handler.cpp` (complementing
/// `rules::AttachSpec`).
struct AttachEffectSpec
{
    bool hasAttachedTo = false;
    bool hasChoiceTitle = false;
    QString choiceTitleRaw;

    bool hasChoices = false;
    QString choicesRaw;

    bool hasDefined = false;
    QString definedRaw;
    QString defined;
    DefinedSpec definedSpec;

    bool move = false;

    bool hasObject = false;
    QString object;
    QString objectOrSelf;

    bool hasOptionalChoiceUnasked = false;

    bool hasPlayerChoices = false;
    QString playerChoicesRaw;
    PlayerSpec playerChoices;

    bool rememberAttached = false;
    QString spellDescription;
    QString targetMin;
    QString tgtZone;
    bool hasValidTgts = false;

    static AttachEffectSpec parse(const ScriptAbility &ability)
    {
        AttachEffectSpec spec;
        spec.hasAttachedTo = ability.has(QStringLiteral("AttachedTo"));
        spec.hasChoiceTitle = ability.has(QStringLiteral("ChoiceTitle"));
        if (spec.hasChoiceTitle) {
            spec.choiceTitleRaw = ability.param(QStringLiteral("ChoiceTitle"));
        }
        spec.hasChoices = ability.has(QStringLiteral("Choices"));
        if (spec.hasChoices) {
            spec.choicesRaw = ability.param(QStringLiteral("Choices"));
        }
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        if (spec.hasDefined) {
            spec.definedRaw = ability.param(QStringLiteral("Defined"));
            spec.defined = spec.definedRaw.trimmed();
            spec.definedSpec = DefinedSpec::parse(spec.definedRaw);
        }
        spec.move =
            ability.param(QStringLiteral("Move")).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
        spec.hasObject = ability.has(QStringLiteral("Object"));
        spec.object = ability.param(QStringLiteral("Object")).trimmed();
        spec.objectOrSelf = ability.param(QStringLiteral("Object"), QStringLiteral("Self")).trimmed();
        spec.hasOptionalChoiceUnasked = ability.has(QStringLiteral("OptionalChoiceUnasked"));
        spec.hasPlayerChoices = ability.has(QStringLiteral("PlayerChoices"));
        if (spec.hasPlayerChoices) {
            spec.playerChoicesRaw = ability.param(QStringLiteral("PlayerChoices"));
            spec.playerChoices = PlayerSpec::parse(spec.playerChoicesRaw);
        }
        spec.rememberAttached = ability.param(QStringLiteral("RememberAttached")).trimmed() == QLatin1String("True");
        spec.spellDescription = ability.param(QStringLiteral("SpellDescription")).trimmed();
        spec.targetMin = ability.param(QStringLiteral("TargetMin")).trimmed();
        spec.tgtZone = ability.param(QStringLiteral("TgtZone")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const AttachEffectSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<AttachEffectSpec>(ability, &AttachEffectSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ATTACH_EFFECT_SPEC_H
