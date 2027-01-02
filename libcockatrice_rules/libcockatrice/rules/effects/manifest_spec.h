// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_MANIFEST_SPEC_H
#define COCKATRICE_RULES_EFFECTS_MANIFEST_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `Manifest` / `ManifestDread` / `Cloak` / `Incubate` link read by `manifest_handler.cpp`.
struct ManifestSpec
{
    bool hasAmount = false;
    QString amount;
    bool hasChoiceZone = false;
    QString choiceZone;
    bool hasChoices = false;
    QString choices;
    bool hasDefined = false;
    QString defined;
    bool hasDefinedPlayer = false;
    QString definedPlayer;
    bool rememberCloaked = false;
    bool rememberManifested = false;
    bool shuffle = false;
    bool tapped = false;
    bool hasValidTgts = false;

    static ManifestSpec parse(const ScriptAbility &ability)
    {
        ManifestSpec spec;
        spec.hasAmount = ability.has(QStringLiteral("Amount"));
        spec.amount = ability.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
        spec.hasChoiceZone = ability.has(QStringLiteral("ChoiceZone"));
        spec.choiceZone = ability.param(QStringLiteral("ChoiceZone")).trimmed();
        spec.hasChoices = ability.has(QStringLiteral("Choices"));
        spec.choices = ability.param(QStringLiteral("Choices")).trimmed();
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.hasDefinedPlayer = ability.has(QStringLiteral("DefinedPlayer"));
        spec.definedPlayer = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
        spec.rememberCloaked = ability.param(QStringLiteral("RememberCloaked")).trimmed() == QLatin1String("True");
        spec.rememberManifested =
            ability.param(QStringLiteral("RememberManifested")).trimmed() == QLatin1String("True");
        spec.shuffle = ability.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True");
        spec.tapped = ability.param(QStringLiteral("Tapped")).trimmed() == QLatin1String("True");
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const ManifestSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ManifestSpec>(ability, &ManifestSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_MANIFEST_SPEC_H
