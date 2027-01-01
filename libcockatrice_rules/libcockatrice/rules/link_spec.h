// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LINK_SPEC_H
#define COCKATRICE_RULES_LINK_SPEC_H

#include "card_script.h"

#include <QString>

namespace rules
{

/// The typed read side of a link (#4656). Each API family names the keys it reads in its own subclass under
/// link_specs/, so server code never spells a key at the point of use. A spec is a view: it holds the link by
/// reference, costs nothing to make and must not outlive it.
class LinkSpec
{
public:
    explicit LinkSpec(const ScriptAbility &link) : link(link)
    {
    }

    /// A key computed at run time (a marker the server itself wrote, or a loop over keys). Never a literal.
    [[nodiscard]] QString named(const QString &key, const QString &fallback = {}) const
    {
        return link.param(key, fallback);
    }
    [[nodiscard]] bool hasNamed(const QString &key) const
    {
        return link.has(key);
    }

protected:
    const ScriptAbility &link;
};

} // namespace rules

#endif // COCKATRICE_RULES_LINK_SPEC_H
