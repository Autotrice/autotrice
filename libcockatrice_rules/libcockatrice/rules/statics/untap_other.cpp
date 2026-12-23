// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "static_checks.h"

#include "../untap_other_static.h"

namespace rules
{
namespace statics
{

/// UntapOtherPlayer.
bool checkUntapOther(const CardFace &, const ScriptAbility &ability, QStringList &reasons)
{
    // UntapOtherPlayer: the server untaps the matching permanents when another player's turn begins.
    if (ability.api == QLatin1String("UntapOtherPlayer")) {
        for (const QString &reason : UntapOtherStatic::parse(ability).reasons) {
            reasons.append(QStringLiteral("static:UntapOtherPlayer:") + reason);
        }
        return true;
    }
    return false;
}

} // namespace statics
} // namespace rules
