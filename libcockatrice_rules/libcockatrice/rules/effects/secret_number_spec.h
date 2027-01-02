// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_SECRET_NUMBER_SPEC_H
#define COCKATRICE_RULES_EFFECTS_SECRET_NUMBER_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a secret group `ChooseNumber` link used by `secret_number_expand.h`.
struct SecretNumberSpec
{
    QString listTitle;
    bool rememberHighest = false;
    QString matchedAbility;
    QString unmatchedAbility;
    QString chooseNumberSubAbility;
    QString highest;
    QString lowest;
    QString notLowest;

    static SecretNumberSpec parse(const ScriptAbility &ability)
    {
        SecretNumberSpec spec;
        spec.listTitle = ability.param(QStringLiteral("ListTitle")).trimmed();
        spec.rememberHighest = ability.param(QStringLiteral("RememberHighest")).trimmed() == QLatin1String("True");
        spec.matchedAbility = ability.param(QStringLiteral("MatchedAbility")).trimmed();
        spec.unmatchedAbility = ability.param(QStringLiteral("UnmatchedAbility")).trimmed();
        spec.chooseNumberSubAbility = ability.param(QStringLiteral("ChooseNumberSubAbility")).trimmed();
        spec.highest = ability.param(QStringLiteral("Highest")).trimmed();
        spec.lowest = ability.param(QStringLiteral("Lowest")).trimmed();
        spec.notLowest = ability.param(QStringLiteral("NotLowest")).trimmed();
        return spec;
    }

    static std::shared_ptr<const SecretNumberSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<SecretNumberSpec>(ability, &SecretNumberSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_SECRET_NUMBER_SPEC_H
