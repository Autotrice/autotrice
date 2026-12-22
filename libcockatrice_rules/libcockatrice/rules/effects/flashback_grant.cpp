// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// FLASHBACK-GRANT: Pump and PumpAll that give cards in a graveyard Flashback until end of turn (`PumpZone$ Graveyard |
// KW$ Flashback`): the support side. The resolve side is FlashbackGrantHandler in
// game/effects/effect_static_handler.cpp: the cards become castable from their graveyard, like the play permissions of
// an Effect, and the spell is exiled.
//
// The family covers only that form (see EffectCheck::applies); the built-in table has every other pump. A
// `Flashback:<cost>` stays there too, with its old reasons: its price is not the card's mana cost.

#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../play_permission_static.h"

namespace rules
{

namespace
{

QStringList checkFlashbackPump(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    const bool all = ability.api == QLatin1String("PumpAll");
    static const QSet<QString> one = {"ValidTgts", "TgtZone",  "TargetMin", "TargetMax",
                                      "KW",        "PumpZone", "Duration",  "Defined"};
    static const QSet<QString> every = {"ValidCards", "KW", "PumpZone", "Duration"};
    // The keyword and zone are judged here (isFlashbackPump); the built-in pump table would refuse both.
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &p) {
        return p.first == QLatin1String("KW") || p.first == QLatin1String("PumpZone");
    });
    QStringList out = checkLinkParams(rest, all ? every : one, playerChosen, svars);
    const QString duration = ability.param(QStringLiteral("Duration")).trimmed();
    if (!duration.isEmpty() && duration != QLatin1String("EOT") && duration != QLatin1String("EndOfTurn") &&
        duration != QLatin1String("UntilEndOfTurn")) {
        out.append(QStringLiteral("param:%1.Duration").arg(ability.api));
    }
    if (all) {
        if (!ability.has(QStringLiteral("ValidCards"))) {
            out.append(QStringLiteral("param:PumpAll.ValidCards"));
        }
    } else if (!ability.has(QStringLiteral("ValidTgts"))) {
        // A1: no ValidTgts$: the card comes from `Defined$`, read as the server's definedresolver does: Self, Targeted
        // (an earlier link's card), Remembered or TriggeredCard. Any other form stays manual.
        if (!ability.has(QStringLiteral("Defined"))) {
            out.append(QStringLiteral("targets:none"));
        } else {
            const DefinedSpec defined = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
            const auto kind = defined.kind;
            if (kind != DefinedSpec::Self && kind != DefinedSpec::Targeted && kind != DefinedSpec::Remembered &&
                kind != DefinedSpec::Triggered) {
                out.append(QStringLiteral("defined:Pump.%1").arg(defined.form));
            }
        }
    } else if (ability.param(QStringLiteral("TgtZone")).trimmed() != QLatin1String("Graveyard")) {
        out.append(QStringLiteral("param:Pump.TgtZone"));
    }
    return out;
}

} // namespace

void registerFlashbackGrantChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.applies = isFlashbackPump;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkFlashbackPump(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkFlashbackPump;
    // #2283: checkFlashbackPump judges Defined$ against the card forms the handler reads; a player stays manual.
    check.readsDefined = [](const ScriptAbility &, const QString &) { return false; };
    registry.add(QStringLiteral("Pump"), check);
    registry.add(QStringLiteral("PumpAll"), check);
}

} // namespace rules
