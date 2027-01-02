// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Ripple (CR 702.60): the support side. The resolve side is game/effects/ripple_handler.cpp in the network library.
// `K:Ripple:<N>` is expanded by CardScript::parse into a SpellCast trigger on the spell itself whose Execute is
// `DB$ Ripple | Amount$ N`: the caster may reveal the top N cards of their library, may cast each card with the same
// name as the spell without paying its mana cost, and puts the rest on the bottom of the library.

#include "../check_context.h"
#include "../effect_registry.h"
#include "effect_spec_cache.h"
#include "ripple_spec.h"

#include <QSet>

namespace rules
{

RippleSpec RippleSpec::parse(const ScriptAbility &ability)
{
    RippleSpec spec;
    bool ok = false;
    spec.amount = ability.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
    spec.validAmount = ok && spec.amount >= 1;
    return spec;
}

std::shared_ptr<const RippleSpec> RippleSpec::cached(const ScriptAbility &link)
{
    return detail::cachedLinkSpec<RippleSpec>(link, &RippleSpec::parse);
}

namespace
{

QStringList checkRipple(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed{QStringLiteral("Amount")};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const std::shared_ptr<const RippleSpec> spec = RippleSpec::cached(ability);
    if (!spec->validAmount) {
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
