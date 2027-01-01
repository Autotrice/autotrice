// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PT_STATICS_LINK_SPEC_H
#define COCKATRICE_RULES_PT_STATICS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the pt statics code reads from a script line. Each has its absent-param default: an empty string, or false.
class PtStaticsLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAddStaticAbility() const
    {
        return link.has(QStringLiteral("AddStaticAbility"));
    }

    [[nodiscard]] bool hasEffectZone() const
    {
        return link.has(QStringLiteral("EffectZone"));
    }

    [[nodiscard]] bool hasStation() const
    {
        return link.has(QStringLiteral("Station"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_PT_STATICS_LINK_SPEC_H
