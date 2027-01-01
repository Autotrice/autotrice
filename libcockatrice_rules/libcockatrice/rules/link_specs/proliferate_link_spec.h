// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PROLIFERATE_LINK_SPEC_H
#define COCKATRICE_RULES_PROLIFERATE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the proliferate code reads from a link. Each has its absent-param default: an empty string, or false.
class ProliferateLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAmount() const
    {
        return link.has(QStringLiteral("Amount"));
    }

    [[nodiscard]] bool hasRememberPut() const
    {
        return link.has(QStringLiteral("RememberPut"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_PROLIFERATE_LINK_SPEC_H
