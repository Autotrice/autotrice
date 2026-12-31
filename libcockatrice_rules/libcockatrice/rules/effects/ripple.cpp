// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Ripple (CR 702.60): the support side. The resolve side is game/effects/ripple_handler.cpp in the network library.
// `K:Ripple:<N>` is expanded by CardScript::parse into a SpellCast trigger on the spell itself whose Execute is
// `DB$ Ripple | Amount$ N`: the caster may reveal the top N cards of their library, may cast each card with the same
// name as the spell without paying its mana cost, and puts the rest on the bottom of the library.

#include "../check_context.h"
#include "../effect_registry.h"

#include <QSet>

namespace rules
{

namespace
{

QStringList checkRipple(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed{QStringLiteral("Amount")};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    bool ok = false;
    const int amount = ability.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
    if (!ok || amount < 1) {
        reasons.append(QStringLiteral("Ripple.Amount"));
    }
    return reasons;
}

} // namespace

void registerRippleChecks(EffectRegistry &registry)
{
    EffectCheck ripple;
    ripple.check = listCheck(checkRipple);
    ripple.changesHand = false;
    ripple.changesBoard = true;
    registry.add(QStringLiteral("Ripple"), ripple);
}

} // namespace rules
