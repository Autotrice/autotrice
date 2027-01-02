// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CHARM_MEMORY_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CHARM_MEMORY_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of a `Charm` / charm-memory link read by `charm_memory_handler.cpp`.
struct CharmMemorySpec
{
    QString ability;
    QString mode;
    QStringList modes;
    QString restriction;
    QString choiceRestriction;
    QString choices;

    static CharmMemorySpec parse(const ScriptAbility &script)
    {
        CharmMemorySpec spec;
        spec.ability = script.param(QStringLiteral("Ability"));
        spec.mode = script.param(QStringLiteral("Mode")).trimmed();
        spec.modes = script.param(QStringLiteral("Modes")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        spec.restriction = script.param(QStringLiteral("Restriction")).trimmed();
        spec.choiceRestriction = script.param(QStringLiteral("ChoiceRestriction")).trimmed();
        spec.choices = script.param(QStringLiteral("Choices"));
        return spec;
    }

    static std::shared_ptr<const CharmMemorySpec> cached(const ScriptAbility &script)
    {
        return detail::cachedLinkSpec<CharmMemorySpec>(script, &CharmMemorySpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CHARM_MEMORY_SPEC_H
