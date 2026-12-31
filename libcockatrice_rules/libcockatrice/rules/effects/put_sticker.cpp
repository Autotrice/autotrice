// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// PutSticker (STICKERSHEET p2): the support side. The resolve side is game/effects/put_sticker_handler.cpp in the
// network library.
//
// Supported: `DB$ PutSticker | Defined$ Self` (the sticker goes on the source permanent), with `Kind$
// Name|Art|Ability|PT` (only stickers of that kind are offered) and `Optional$ True`. A `Choices$` form (the player
// picks the permanent) is refused with its own reason.

#include "../check_context.h"
#include "../effect_registry.h"
#include "../refusal_reason.h"
#include "../script_support.h"

namespace rules
{

namespace
{

QStringList checkPutSticker(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Defined", "Kind", "Optional"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // checkLinkParams reads Defined$ as a player word; here it names the permanent, and only Self is resolved.
    settle(reasons, RefusalReason::defined(QStringLiteral("PutSticker"), QStringLiteral("Self")));
    if (ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self")) {
        reasons.append(QStringLiteral("param:PutSticker.Defined"));
    }
    if (ability.has(QStringLiteral("Kind"))) {
        static const QSet<QString> kinds = {"Name", "Art", "Ability", "PT"};
        if (!kinds.contains(ability.param(QStringLiteral("Kind")).trimmed())) {
            reasons.append(QStringLiteral("param:PutSticker.Kind"));
        }
    }
    if (ability.has(QStringLiteral("Optional")) &&
        ability.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:PutSticker.Optional"));
    }
    return reasons;
}

} // namespace

void registerPutStickerChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkPutSticker);
    check.changesBoard = false;
    registry.add(QStringLiteral("PutSticker"), check);
}

} // namespace rules
