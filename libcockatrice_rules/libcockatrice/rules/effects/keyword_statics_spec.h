// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_KEYWORD_STATICS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_KEYWORD_STATICS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the keyword-static keys read by `server_keyword_statics.cpp`.
struct KeywordStaticsSpec
{
    bool hasAddKeyword = false;
    bool hasAddStaticAbility = false;
    QString affectedDefined;
    bool hasCantHaveKeyword = false;
    bool hasEffectZone = false;
    QString keywordDefined;
    bool hasRemoveAllAbilities = false;

    static KeywordStaticsSpec parse(const ScriptAbility &ability)
    {
        KeywordStaticsSpec spec;
        spec.hasAddKeyword = ability.has(QStringLiteral("AddKeyword"));
        spec.hasAddStaticAbility = ability.has(QStringLiteral("AddStaticAbility"));
        spec.affectedDefined = ability.param(QStringLiteral("AffectedDefined")).trimmed();
        spec.hasCantHaveKeyword = ability.has(QStringLiteral("CantHaveKeyword"));
        spec.hasEffectZone = ability.has(QStringLiteral("EffectZone"));
        spec.keywordDefined = ability.param(QStringLiteral("KeywordDefined")).trimmed();
        spec.hasRemoveAllAbilities = ability.has(QStringLiteral("RemoveAllAbilities"));
        return spec;
    }

    static std::shared_ptr<const KeywordStaticsSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<KeywordStaticsSpec>(ability, &KeywordStaticsSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_KEYWORD_STATICS_SPEC_H
