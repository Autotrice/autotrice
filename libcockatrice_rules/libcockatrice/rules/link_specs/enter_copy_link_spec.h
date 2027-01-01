// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ENTER_COPY_LINK_SPEC_H
#define COCKATRICE_RULES_ENTER_COPY_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the enter copy code reads from a link. Each has its absent-param default: an empty string, or false.
class EnterCopyLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString changeType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeType"), fallback);
    }

    [[nodiscard]] QString choiceTitle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceTitle"), fallback);
    }

    [[nodiscard]] QString counterNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterNum"), fallback);
    }

    [[nodiscard]] QString counterType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterType"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_ENTER_COPY_LINK_SPEC_H
