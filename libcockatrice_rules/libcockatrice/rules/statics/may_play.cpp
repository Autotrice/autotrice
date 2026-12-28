// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../count_expr.h"
#include "../play_permission_static.h"
#include "static_checks.h"

namespace rules
{
namespace statics
{

/// MayPlay$ on a Continuous static (PLAY-PERMISSION): the server feeds it into the play-permission state.
/// LIVE-LIMIT: a `MayPlayLimit$ N` static is spent against a per-turn count the server keeps itself (see
/// server_play_permissions.cpp), whether this is a card's own static or an Effect's. The one thing that still
/// stays manual here is `X` in the selector when the host's own SVar X is not an expression the server can read
/// at all: the server binds it from the board each time the permission is listed, but only when it can.
bool checkMayPlay(const CardFace &face, const ScriptAbility &ability, QStringList &reasons)
{
    const PlayPermissionStatic permission = PlayPermissionStatic::parse(ability);
    if (!permission.present) {
        return false;
    }
    for (const QString &reason : permission.reasons) {
        reasons.append(QStringLiteral("static:MayPlay:") + reason);
    }
    if (permission.affected.usesX() && !CountExpr::parseAmount(QStringLiteral("X"), face.svars).isSupported()) {
        reasons.append(QStringLiteral("static:MayPlay:mayplay:x"));
    }
    if (permission.costOnly && permission.withFlash && permission.condition.conditional &&
        !permission.condition.unmeasurable(face.svars).isEmpty()) {
        reasons.append(QStringLiteral("static:MayPlay:mayplay:flash-cost-only")); // the gate can't be judged
    }
    if (permission.flashback && !permission.condition.unmeasurable(face.svars).isEmpty()) {
        reasons.append(QStringLiteral("static:AddKeyword.Flashback:condition"));
    }
    return true;
}

/// MayLookAt$ on a Continuous static (MAYLOOKAT): the server derives the library's top-card properties from it, and
/// marks the hidden exiled cards a combined MayPlay line lets its player look at. Lines that also say MayPlay$ are
/// taken by checkMayPlay, which reads this part through LookTopStatic.
bool checkMayLookAt(const CardFace &, const ScriptAbility &ability, QStringList &reasons)
{
    const LookTopStatic look = LookTopStatic::parse(ability);
    if (!look.present) {
        return false;
    }
    for (const QString &reason : look.reasons) {
        reasons.append(QStringLiteral("static:MayLookAt:") + reason);
    }
    return true;
}

} // namespace statics
} // namespace rules
