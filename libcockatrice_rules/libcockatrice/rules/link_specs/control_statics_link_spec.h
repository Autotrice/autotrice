// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CONTROL_STATICS_LINK_SPEC_H
#define COCKATRICE_RULES_CONTROL_STATICS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the control statics code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class ControlStaticsLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasGainControl() const
    {
        return link.has(QStringLiteral("GainControl"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_CONTROL_STATICS_LINK_SPEC_H
