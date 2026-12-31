// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECT_SUPPORT_BOARD_EVAL_LINK_SPEC_H
#define COCKATRICE_RULES_EFFECT_SUPPORT_BOARD_EVAL_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the effect support board eval code reads from a link. Each has its absent-param default: an empty string,
/// or false.
class EffectSupportBoardEvalLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString forgetOtherTargets(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetOtherTargets"), fallback);
    }

    [[nodiscard]] QString rememberTargets(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberTargets"), fallback);
    }

    [[nodiscard]] bool hasWithTotalCMC() const
    {
        return link.has(QStringLiteral("WithTotalCMC"));
    }

    [[nodiscard]] QString withTotalCMC(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("WithTotalCMC"), fallback);
    }

    [[nodiscard]] QString validCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCard"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECT_SUPPORT_BOARD_EVAL_LINK_SPEC_H
