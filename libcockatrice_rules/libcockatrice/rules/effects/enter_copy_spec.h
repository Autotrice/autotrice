// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ENTER_COPY_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ENTER_COPY_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the enter-copy replacement branch/line keys read by `server_enter_copy.cpp`.
struct EnterCopySpec
{
    QString changeType;
    bool hasChoiceTitle = false;
    QString choiceTitleRaw;
    int counterNum = 0;
    QString counterType;
    bool hasSpellDescription = false;
    QString spellDescriptionRaw;

    [[nodiscard]] QString choiceTitleOr(const QString &fallback) const
    {
        return hasChoiceTitle ? choiceTitleRaw : fallback;
    }

    [[nodiscard]] QString spellDescriptionOr(const QString &fallback) const
    {
        return hasSpellDescription ? spellDescriptionRaw : fallback;
    }

    static EnterCopySpec parse(const ScriptAbility &ability)
    {
        EnterCopySpec spec;
        spec.changeType = ability.param(QStringLiteral("ChangeType")).trimmed();
        spec.hasChoiceTitle = ability.has(QStringLiteral("ChoiceTitle"));
        spec.choiceTitleRaw = ability.param(QStringLiteral("ChoiceTitle"));
        spec.counterNum = ability.param(QStringLiteral("CounterNum")).trimmed().toInt();
        spec.counterType = ability.param(QStringLiteral("CounterType")).trimmed();
        spec.hasSpellDescription = ability.has(QStringLiteral("SpellDescription"));
        spec.spellDescriptionRaw = ability.param(QStringLiteral("SpellDescription"));
        return spec;
    }

    static std::shared_ptr<const EnterCopySpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EnterCopySpec>(ability, &EnterCopySpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ENTER_COPY_SPEC_H
