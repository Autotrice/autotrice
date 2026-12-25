// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// TapAll, UntapAll and TapOrUntapAll: the support side. The resolve side is
// game/effects/tap_untap_all_handler.cpp in the network library.

#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

/// Whether @p api taps, untaps, or asks the caster which.
bool isTapOrUntapAll(const QString &api)
{
    return api == QLatin1String("TapOrUntapAll") || api == QLatin1String("TaporUntapAll");
}

/// Taps or untaps every permanent matching ValidCards$. A ValidTgts$ player limits it to that player's permanents.
/// TapAll and UntapAll also read `RememberTapped$ True` / `RememberUntapped$ True`, which remember the permanents
/// this link changed (not those already tapped or untapped). TapOrUntapAll asks the caster whether to tap or untap
/// when it resolves, so it remembers nothing. ValidMessage$ is only the client's stack text and is ignored; anything
/// else the script says (Defined$...) keeps the link manual.
QStringList
checkTapUntapAll(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars = nullptr)
{
    const bool tapOrUntapAll = isTapOrUntapAll(ability.api);
    static const QSet<QString> tapAllowed = {"ValidCards",       "ValidTgts",        "RememberTapped",
                                             "RememberUntapped", "ControllerUntaps", "TapperController"};
    static const QSet<QString> tapOrUntapAllowed = {"ValidCards", "ValidTgts", "ValidMessage"};
    // SELX: @p svars is the face's SVar map, so a `cmcLEX` / `powerLTY` stat test in ValidCards$ is judged like the
    // built-in table's Valid group (the handler binds the variable before matching).
    QStringList reasons = checkLinkParams(ability, tapOrUntapAll ? tapOrUntapAllowed : tapAllowed, playerChosen, svars);
    if (ability.has(QStringLiteral("ControllerUntaps"))) {
        // T6u: "target player untaps all basic lands they control": a player target already limits the sweep to
        // that player's permanents (tap_untap_all_handler), so the flag changes nothing. Anything else stays manual.
        const bool playerTarget =
            ability.api == QLatin1String("UntapAll") && ability.has(QStringLiteral("ValidTgts")) &&
            TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None;
        if (!playerTarget || ability.param(QStringLiteral("ControllerUntaps")).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:%1.ControllerUntaps").arg(ability.api));
        }
    }
    // TapperController$ True: the link's controller is the one who taps, whoever's permanents are swept (Power Sink,
    // Sands of Time). The server's sweep taps as the controller already, so the flag changes nothing for TapAll.
    if (ability.has(QStringLiteral("TapperController")) &&
        (ability.api != QLatin1String("TapAll") ||
         ability.param(QStringLiteral("TapperController")).trimmed() != QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:%1.TapperController").arg(ability.api));
    }
    for (const char *key : {"RememberTapped", "RememberUntapped"}) {
        const bool own =
            QLatin1String(key) == (ability.api == QLatin1String("TapAll") ? QLatin1String("RememberTapped")
                                                                          : QLatin1String("RememberUntapped"));
        if (ability.has(QLatin1String(key)) &&
            (!own || ability.param(QLatin1String(key)).trimmed() != QLatin1String("True"))) {
            reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, QLatin1String(key)));
        }
    }
    if (!ability.has(QStringLiteral("ValidCards"))) {
        reasons.append(QStringLiteral("valid:%1.nothing-valid").arg(ability.api));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        // "Tap all creatures target player controls": the target is a player; a card target stays manual.
        const TargetSpec spec = TargetSpec::parseWithSVars(ability.param(QStringLiteral("ValidTgts")), svars);
        if (spec.players == TargetSpec::None || !spec.cardTerms.isEmpty() || spec.activeOnly || !spec.isSupported()) {
            reasons.append(QStringLiteral("targets:%1").arg(ability.api));
        }
    }
    return reasons;
}

} // namespace

void registerTapUntapAllChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkTapUntapAll(ability, playerChosen, nullptr);
    };
    // SELX: the face's SVars reach the check, so a stat test against X, Y or a named value is judged when readable.
    check.checkWithSvars = checkTapUntapAll;
    check.changesBoard = true;
    registry.add(QStringLiteral("TapAll"), check);
    registry.add(QStringLiteral("UntapAll"), check);
    registry.add(QStringLiteral("TapOrUntapAll"), check);
    registry.add(QStringLiteral("TaporUntapAll"), check); // the old spelling some scripts use
}

} // namespace rules
