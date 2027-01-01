// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LATE_REPEAT_LINK_SPEC_H
#define COCKATRICE_RULES_LATE_REPEAT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the late repeat code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class LateRepeatLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString choiceTitle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceTitle"), fallback);
    }

    [[nodiscard]] bool hasChoices() const
    {
        return link.has(QStringLiteral("Choices"));
    }

    [[nodiscard]] QString optional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Optional"), fallback);
    }

    [[nodiscard]] QString repeatOptionalMessage(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RepeatOptionalMessage"), fallback);
    }

    [[nodiscard]] QString repeatSubAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RepeatSubAbility"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] bool has__RepeatAsk() const
    {
        return link.has(QStringLiteral("__RepeatAsk"));
    }

    [[nodiscard]] QString __RepeatLinks(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("__RepeatLinks"), fallback);
    }

    [[nodiscard]] QString __RepeatPass(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("__RepeatPass"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_LATE_REPEAT_LINK_SPEC_H
