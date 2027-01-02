// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_GOAD_SPEC_H
#define COCKATRICE_RULES_EFFECTS_GOAD_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `Goad` link read by `goad_handler.cpp`.
struct GoadSpec
{
    bool hasDefined = false;
    QString definedRaw;
    QString defined;
    QString duration;
    bool noLonger = false;
    bool rememberGoaded = false;
    bool hasValidTgts = false;
    QString validTgtsRaw;

    static GoadSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        GoadSpec spec;
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.definedRaw = ability.param(QStringLiteral("Defined"));
        spec.defined = spec.definedRaw.trimmed();
        spec.duration = ability.param(QStringLiteral("Duration")).trimmed();
        spec.noLonger = saysTrue(ability.param(QStringLiteral("NoLonger")));
        spec.rememberGoaded = saysTrue(ability.param(QStringLiteral("RememberGoaded")));
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const GoadSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<GoadSpec>(ability, &GoadSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_GOAD_SPEC_H
