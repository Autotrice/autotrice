// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_BOARD_EVAL_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_BOARD_EVAL_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the link keys read by `effect_support_board_eval.{h,cpp}`.
struct EffectSupportBoardEvalSpec
{
    bool forgetOtherTargets = false;
    bool rememberTargets = false;
    bool hasWithTotalCMC = false;
    QString withTotalCMCRaw;
    QString validCard;

    /// Reads a caller-computed parameter key (e.g. `Amount$` vs `ChangeNum$`) without exposing raw `param()`.
    [[nodiscard]] static QString named(const ScriptAbility &ability, const QString &key, const QString &fallback = {})
    {
        return ability.param(key, fallback);
    }

    static EffectSupportBoardEvalSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        EffectSupportBoardEvalSpec spec;
        spec.forgetOtherTargets = saysTrue(ability.param(QStringLiteral("ForgetOtherTargets")));
        spec.rememberTargets = saysTrue(ability.param(QStringLiteral("RememberTargets")));
        spec.hasWithTotalCMC = ability.has(QStringLiteral("WithTotalCMC"));
        spec.withTotalCMCRaw = ability.param(QStringLiteral("WithTotalCMC"));
        spec.validCard = ability.param(QStringLiteral("ValidCard")).trimmed();
        return spec;
    }

    static std::shared_ptr<const EffectSupportBoardEvalSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EffectSupportBoardEvalSpec>(ability, &EffectSupportBoardEvalSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_BOARD_EVAL_SPEC_H
