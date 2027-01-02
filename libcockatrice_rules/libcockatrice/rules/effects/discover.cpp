// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Discover N: the support side. The resolve side is game/effects/discover_handler.cpp in the network library.
// The caster exiles cards from the top of their own library until they exile a nonland card with mana value N or
// less, then casts it without paying its mana cost or puts it into their hand; the other exiled cards go to the bottom
// of the library in a random order. RememberDiscovered$ True remembers that card for the links after it. N is an
// integer or a computed amount (`X`, `TriggeredCard$CardToughness`; trigger values are checked in script_support.cpp
// against the trigger's event). Defined$ names the player who discovers (the caster by default): a form naming
// exactly one player the server resolves is read, any other stays manual.

#include "../chain_reads.h"
#include "../check_context.h"
#include "../control_spec.h"
#include "../count_expr.h"
#include "../effect_registry.h"
#include "discover_spec.h"
#include "effect_spec_cache.h"

#include <QSet>

namespace rules
{

DiscoverSpec DiscoverSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    DiscoverSpec spec;
    spec.defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    spec.definedIsYou = spec.defined == QLatin1String("You");
    spec.definedIsSinglePlayer = spec.definedIsYou || isSinglePlayerRef(spec.defined);

    spec.hasNum = ability.has(QStringLiteral("Num"));
    spec.numRaw = ability.param(QStringLiteral("Num"), QStringLiteral("1")).trimmed();
    bool ok = false;
    const int fixed = spec.numRaw.toInt(&ok);
    if (ok) {
        spec.fixedNum = fixed;
        spec.numKnown = fixed >= 0;
    } else if (svars) {
        CountExpr expr = CountExpr::parseAmount(spec.numRaw, *svars);
        spec.numKnown = expr.isSupported() && !expr.usesTarget();
        spec.numExpr = std::move(expr);
    } else {
        spec.numKnown = false;
    }

    spec.rememberDiscovered = ability.flagState(QStringLiteral("RememberDiscovered"));
    return spec;
}

std::shared_ptr<const DiscoverSpec> DiscoverSpec::cached(const ScriptAbility &link, const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<DiscoverSpec>(
        link, svars, false, [](const ScriptAbility &ability, const QMap<QString, QString> *map, bool) {
            return DiscoverSpec::parse(ability, map);
        });
}

namespace
{

QStringList checkDiscover(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Num", "Defined", "RememberDiscovered"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const std::shared_ptr<const DiscoverSpec> spec = DiscoverSpec::cached(ability, svars);
    if (!spec->numKnown) {
        reasons.append(QStringLiteral("expr:Discover.Num"));
    }
    // RememberDiscovered$ True: the exiled card that is cast or put into the hand is remembered for the later links.
    if (spec->rememberDiscovered == ScriptAbility::FlagState::Other) {
        reasons.append(QStringLiteral("param:Discover.RememberDiscovered"));
    }
    // Defined$ names the player who discovers (You by default). Another form is read when it names exactly one
    // player the server resolves (isSinglePlayerRef, the table control effects share); a form naming several
    // players (Opponent, Player) stays manual, because a discover is one player's.
    if (!spec->definedIsSinglePlayer) {
        reasons.append(QStringLiteral("discover:player"));
    }
    return reasons;
}

} // namespace

namespace
{
/// A Discover amount that reads the trigger's event.
void discoverInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    const QMap<QString, QString> *svars = context.svars;
    // A Discover's Num read from the trigger's event: the family can't see the trigger, so it stands only when
    // this trigger's event fills every value the amount reads.
    if (svars && !out.contains(RefusalReason::expr(ability.api, QStringLiteral("Num")))) {
        const std::shared_ptr<const DiscoverSpec> spec = DiscoverSpec::cached(ability, svars);
        if (!spec->fixedNum && spec->numExpr && !detail::triggerValuesAvailable(*spec->numExpr, context.trigger())) {
            out.raise(QStringLiteral("expr:Discover.Num"));
        }
    }
}
} // namespace

void registerDiscoverChecks(EffectRegistry &registry)
{
    EffectCheck discover;
    discover.check = inContext(listCheck(checkDiscover), discoverInContext);
    discover.changesHand = true;
    discover.changesBoard = true;
    registry.add(QStringLiteral("Discover"), discover);
}

} // namespace rules
