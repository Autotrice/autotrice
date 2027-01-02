// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ENDURE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ENDURE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of an `Endure` link read by `endure_handler.cpp`.
struct EndureSpec
{
    bool hasDefined = false;
    QString definedRaw;

    [[nodiscard]] QString definedOr(const QString &fallback) const
    {
        return hasDefined ? definedRaw : fallback;
    }

    static EndureSpec parse(const ScriptAbility &ability)
    {
        EndureSpec spec;
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.definedRaw = ability.param(QStringLiteral("Defined"));
        return spec;
    }

    static std::shared_ptr<const EndureSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EndureSpec>(ability, &EndureSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ENDURE_SPEC_H
