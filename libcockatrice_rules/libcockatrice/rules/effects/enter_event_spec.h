// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ENTER_EVENT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ENTER_EVENT_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the enter-event static/replacement line keys read by `server_enter_event.cpp`.
struct EnterEventSpec
{
    bool hasAddColor = false;
    QString addColor;
    bool hasAddKeyword = false;
    bool hasAddReplacementEffect = false;
    bool hasAddReplacementEffects = false;
    bool hasAddStaticAbility = false;
    QString affected;
    QString affectedDefined;
    int counterNum = 0;
    QString counterType;
    bool hasRemoveAllAbilities = false;
    QString removeAllAbilitiesRaw;
    bool hasRemoveLandTypes = false;
    bool hasSetColor = false;
    bool hasSpellDescription = false;
    QString spellDescriptionRaw;

    [[nodiscard]] QString spellDescriptionOr(const QString &fallback) const
    {
        return hasSpellDescription ? spellDescriptionRaw : fallback;
    }

    static EnterEventSpec parse(const ScriptAbility &ability)
    {
        EnterEventSpec spec;
        spec.hasAddColor = ability.has(QStringLiteral("AddColor"));
        spec.addColor = ability.param(QStringLiteral("AddColor")).trimmed();
        spec.hasAddKeyword = ability.has(QStringLiteral("AddKeyword"));
        spec.hasAddReplacementEffect = ability.has(QStringLiteral("AddReplacementEffect"));
        spec.hasAddReplacementEffects = ability.has(QStringLiteral("AddReplacementEffects"));
        spec.hasAddStaticAbility = ability.has(QStringLiteral("AddStaticAbility"));
        spec.affected = ability.param(QStringLiteral("Affected")).trimmed();
        spec.affectedDefined = ability.param(QStringLiteral("AffectedDefined")).trimmed();
        spec.counterNum = ability.param(QStringLiteral("CounterNum")).trimmed().toInt();
        spec.counterType = ability.param(QStringLiteral("CounterType")).trimmed();
        spec.hasRemoveAllAbilities = ability.has(QStringLiteral("RemoveAllAbilities"));
        spec.removeAllAbilitiesRaw = ability.param(QStringLiteral("RemoveAllAbilities"));
        spec.hasRemoveLandTypes = ability.has(QStringLiteral("RemoveLandTypes"));
        spec.hasSetColor = ability.has(QStringLiteral("SetColor"));
        spec.hasSpellDescription = ability.has(QStringLiteral("SpellDescription"));
        spec.spellDescriptionRaw = ability.param(QStringLiteral("SpellDescription"));
        return spec;
    }

    static std::shared_ptr<const EnterEventSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EnterEventSpec>(ability, &EnterEventSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ENTER_EVENT_SPEC_H
