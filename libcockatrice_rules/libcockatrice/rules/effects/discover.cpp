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

#include <QSet>

namespace rules
{

namespace
{

QStringList checkDiscover(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Num", "Defined", "RememberDiscovered"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    bool ok = false;
    const QString num = ability.param(QStringLiteral("Num"), QStringLiteral("1")).trimmed();
    const int n = num.toInt(&ok);
    if (ok ? n < 0
           : !(svars && CountExpr::parseAmount(num, *svars).isSupported() &&
               !CountExpr::parseAmount(num, *svars).usesTarget())) {
        reasons.append(QStringLiteral("expr:Discover.Num"));
    }
    // RememberDiscovered$ True: the exiled card that is cast or put into the hand is remembered for the later links.
    if (ability.has(QStringLiteral("RememberDiscovered")) &&
        ability.param(QStringLiteral("RememberDiscovered")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Discover.RememberDiscovered"));
    }
    // Defined$ names the player who discovers (You by default). Another form is read when it names exactly one
    // player the server resolves (isSinglePlayerRef, the table control effects share); a form naming several
    // players (Opponent, Player) stays manual, because a discover is one player's.
    const QString defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (defined != QLatin1String("You") && !isSinglePlayerRef(defined)) {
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
        bool integer = false;
        const QString num = ability.param(QStringLiteral("Num"), QStringLiteral("1")).trimmed();
        num.toInt(&integer);
        if (!integer && !detail::triggerValuesAvailable(CountExpr::parseAmount(num, *svars), context.trigger())) {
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
