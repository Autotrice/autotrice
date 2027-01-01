// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CHANGE_TEXT_LINK_SPEC_H
#define COCKATRICE_RULES_CHANGE_TEXT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the change text code reads from a link. Each has its absent-param default: an empty string, or false.
class ChangeTextLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasChangeColorWord() const
    {
        return link.has(QStringLiteral("ChangeColorWord"));
    }

    [[nodiscard]] QString changeColorWord(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeColorWord"), fallback);
    }

    [[nodiscard]] QString changeTypeWord(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeTypeWord"), fallback);
    }

    [[nodiscard]] QString forbiddenNewTypes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForbiddenNewTypes"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_CHANGE_TEXT_LINK_SPEC_H
