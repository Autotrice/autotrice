// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_RESTART_GAME_LINK_SPEC_H
#define COCKATRICE_RULES_RESTART_GAME_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the restart game code reads from a link. Each has its absent-param default: an empty string, or false.
class RestartGameLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasSubAbility() const
    {
        return link.has(QStringLiteral("SubAbility"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_RESTART_GAME_LINK_SPEC_H
