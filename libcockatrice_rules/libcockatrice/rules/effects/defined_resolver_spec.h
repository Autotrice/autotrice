// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DEFINED_RESOLVER_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DEFINED_RESOLVER_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../player_spec.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed `Defined$` and `Placer$` fields used by `defined_resolver.{h,cpp}`.
struct DefinedResolverSpec
{
    bool hasDefined = false;
    QString defined;
    QString definedOrYou;
    DefinedSpec definedSpec;
    QString placer;
    PlayerSpec placerPlayer;

    static DefinedResolverSpec parse(const ScriptAbility &ability)
    {
        DefinedResolverSpec spec;
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.definedOrYou = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
        if (!spec.defined.isEmpty()) {
            spec.definedSpec = DefinedSpec::parse(spec.defined);
        }
        spec.placer = ability.param(QStringLiteral("Placer")).trimmed();
        if (!spec.placer.isEmpty()) {
            spec.placerPlayer = PlayerSpec::parse(spec.placer);
        }
        return spec;
    }

    static std::shared_ptr<const DefinedResolverSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<DefinedResolverSpec>(ability, &DefinedResolverSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DEFINED_RESOLVER_SPEC_H
