// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DRAW_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DRAW_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `Draw` link read by `draw_handler.cpp`.
struct DrawSpec
{
    QString defined;
    bool drawsAbstainers = false;
    bool targetedAndYou = false;
    bool hasRememberDrawn = false;
    bool hasReveal = false;
    QString optionalDecider;
    bool upto = false;

    static DrawSpec parse(const ScriptAbility &ability)
    {
        DrawSpec spec;
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.drawsAbstainers = spec.defined == QLatin1String("OppNonRememberedOwner");
        spec.targetedAndYou = spec.defined == QLatin1String("TargetedAndYou");
        spec.hasRememberDrawn = ability.has(QStringLiteral("RememberDrawn"));
        spec.hasReveal = ability.has(QStringLiteral("Reveal"));
        spec.optionalDecider = ability.param(QStringLiteral("OptionalDecider")).trimmed();
        spec.upto = ability.param(QStringLiteral("Upto")).trimmed() == QLatin1String("True");
        return spec;
    }

    static std::shared_ptr<const DrawSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<DrawSpec>(ability, &DrawSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DRAW_SPEC_H
