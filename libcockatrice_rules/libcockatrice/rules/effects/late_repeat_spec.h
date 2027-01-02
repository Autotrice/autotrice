// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_LATE_REPEAT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_LATE_REPEAT_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a script line read by `late_repeat.cpp`.
struct LateRepeatSpec
{
    bool hasChoiceTitle = false;
    QString choiceTitleRaw;
    bool hasChoices = false;
    bool optional = false;
    QString repeatOptionalMessage;
    QString repeatSubAbility;
    QString subAbility;
    bool hasRepeatAsk = false;
    int repeatLinks = 0;
    int repeatPass = 0;

    [[nodiscard]] QString choiceTitleOr(const QString &fallback) const
    {
        return hasChoiceTitle ? choiceTitleRaw : fallback;
    }

    static LateRepeatSpec parse(const ScriptAbility &ability)
    {
        LateRepeatSpec spec;
        spec.hasChoiceTitle = ability.has(QStringLiteral("ChoiceTitle"));
        spec.choiceTitleRaw = ability.param(QStringLiteral("ChoiceTitle"));
        spec.hasChoices = ability.has(QStringLiteral("Choices"));
        spec.optional = ability.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True");
        spec.repeatOptionalMessage = ability.param(QStringLiteral("RepeatOptionalMessage")).trimmed();
        spec.repeatSubAbility = ability.param(QStringLiteral("RepeatSubAbility")).trimmed();
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.hasRepeatAsk = ability.has(QStringLiteral("__RepeatAsk"));
        spec.repeatLinks = ability.param(QStringLiteral("__RepeatLinks")).toInt();
        spec.repeatPass = ability.param(QStringLiteral("__RepeatPass")).toInt();
        return spec;
    }

    static std::shared_ptr<const LateRepeatSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<LateRepeatSpec>(ability, &LateRepeatSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_LATE_REPEAT_SPEC_H
