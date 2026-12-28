// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Seek: the support side. The resolve side is game/effects/seek_handler.cpp in the network library.
// The caster puts Num (default 1) random cards from their own library that match `Type$` into their hand. Only the
// shape is automated: an integer (or X) amount, one selector the server can read (`Type$`), or a `Types$` list that
// seeks Num cards for each of its comma-separated selectors, and `RememberFound$`. Another player's library and
// `DefinedCards$` stay manual.

#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../valid_selector.h"
#include "seek_make_card.h"

namespace rules
{

namespace
{

QStringList checkSeek(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Num", "Type", "Types", "RememberFound", "Defined", "DefinedCards"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:Seek"));
    }
    const QString defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (defined != QLatin1String("You")) {
        reasons.append(QStringLiteral("seek:player"));
    }
    if (ability.has(QStringLiteral("DefinedCards")) &&
        topNOfLibraryCount(ability.param(QStringLiteral("DefinedCards"))) == 0) {
        reasons.append(QStringLiteral("param:Seek.DefinedCards"));
    }
    if (ability.has(QStringLiteral("Num"))) {
        const QString num = ability.param(QStringLiteral("Num")).trimmed();
        bool ok = false;
        const int n = num.toInt(&ok);
        // An SVar name (`X`, `Y`, ...) the count parser reads is as good as `X`.
        const bool computable = svars && svars->contains(num) && CountExpr::parseAmount(num, *svars).isSupported();
        if (!(ok && n >= 1 && n <= 100) && !computable) {
            reasons.append(QStringLiteral("expr:Seek.Num"));
        }
    }
    if (ability.has(QStringLiteral("Type"))) {
        for (const QString &part : ValidSelector::unsupportedWithSVars(ability.param(QStringLiteral("Type")), svars)) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    if (ability.has(QStringLiteral("Types"))) {
        if (ability.has(QStringLiteral("Type"))) {
            reasons.append(QStringLiteral("seek:types+type"));
        }
        for (const QString &part : seekTypesList(ability.param(QStringLiteral("Types")))) {
            for (const QString &bad : ValidSelector::unsupportedWithSVars(part, svars)) {
                reasons.append(QStringLiteral("valid:") + bad);
            }
        }
    }
    return reasons;
}

} // namespace

void registerSeekChecks(EffectRegistry &registry)
{
    EffectCheck seek;
    seek.checkWithSvars = checkSeek;
    seek.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkSeek(ability, playerChosen, nullptr);
    };
    seek.changesHand = true;
    seek.definedNamesPlayers = true; // #2283: Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("Seek"), seek);
}

} // namespace rules
