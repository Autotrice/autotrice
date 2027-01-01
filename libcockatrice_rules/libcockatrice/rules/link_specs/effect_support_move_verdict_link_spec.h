// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECT_SUPPORT_MOVE_VERDICT_LINK_SPEC_H
#define COCKATRICE_RULES_EFFECT_SUPPORT_MOVE_VERDICT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the effect support move verdict code reads from a script line. Each has its absent-param default: an empty
/// string, or false.
class EffectSupportMoveVerdictLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasRetiresEffect() const
    {
        return link.has(QStringLiteral("RetiresEffect"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECT_SUPPORT_MOVE_VERDICT_LINK_SPEC_H
