// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// TapAll, UntapAll and TapOrUntapAll: the support side. The resolve side is
// game/effects/tap_untap_all_handler.cpp in the network library.

#include "../check_context.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "effect_spec_cache.h"
#include "tap_untap_all_spec.h"

namespace rules
{

TapUntapAllSpec
TapUntapAllSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars, bool allowCombatRefs)
{
    TapUntapAllSpec spec;
    if (ability.api == QLatin1String("UntapAll")) {
        spec.kind = Kind::UntapAll;
    } else if (ability.api == QLatin1String("TapOrUntapAll") || ability.api == QLatin1String("TaporUntapAll")) {
        spec.kind = Kind::TapOrUntapAll;
    } else {
        spec.kind = Kind::TapAll;
    }
    spec.hasValidCards = ability.has(QStringLiteral("ValidCards"));
    if (spec.hasValidCards) {
        spec.validCardsRaw = ability.param(QStringLiteral("ValidCards"));
        spec.validCards = ValidSelector::parseWithSVars(spec.validCardsRaw, svars, allowCombatRefs);
    }
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parseWithSVars(ability.param(QStringLiteral("ValidTgts")), svars);
    }
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    if (spec.hasDefined) {
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
    }
    spec.controllerUntaps = ability.flagState(QStringLiteral("ControllerUntaps"));
    spec.tapperController = ability.flagState(QStringLiteral("TapperController"));
    spec.rememberTapped = ability.flagState(QStringLiteral("RememberTapped"));
    spec.rememberUntapped = ability.flagState(QStringLiteral("RememberUntapped"));
    return spec;
}

std::shared_ptr<const TapUntapAllSpec>
TapUntapAllSpec::cached(const ScriptAbility &link, const QMap<QString, QString> *svars, bool allowCombatRefs)
{
    return detail::cachedLinkSpecWithSVars<TapUntapAllSpec>(link, svars, allowCombatRefs, &TapUntapAllSpec::parse);
}

namespace
{

/// Taps or untaps every permanent matching ValidCards$. A ValidTgts$ player limits it to that player's permanents.
/// TapAll and UntapAll also read `RememberTapped$ True` / `RememberUntapped$ True`, which remember the permanents
/// this link changed (not those already tapped or untapped). TapOrUntapAll asks the caster whether to tap or untap
/// when it resolves, so it remembers nothing. ValidMessage$ is only the client's stack text and is ignored; anything
/// else the script says (Defined$...) keeps the link manual.
QStringList
checkTapUntapAll(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars = nullptr)
{
    const std::shared_ptr<const TapUntapAllSpec> spec = TapUntapAllSpec::cached(ability, svars, false);
    const bool tapOrUntapAll = spec->isTapOrUntapAll();
    static const QSet<QString> tapAllowed = {"ValidCards",       "ValidTgts",        "RememberTapped",
                                             "RememberUntapped", "ControllerUntaps", "TapperController"};
    static const QSet<QString> tapOrUntapAllowed = {"ValidCards", "ValidTgts", "ValidMessage"};
    // SELX: @p svars is the face's SVar map, so a `cmcLEX` / `powerLTY` stat test in ValidCards$ is judged like the
    // built-in table's Valid group (the handler binds the variable before matching).
    QStringList reasons = checkLinkParams(ability, tapOrUntapAll ? tapOrUntapAllowed : tapAllowed, playerChosen, svars);
    if (spec->controllerUntaps != ScriptAbility::FlagState::Absent) {
        // "target player untaps all basic lands they control": a player target already limits the sweep to
        // that player's permanents (tap_untap_all_handler), so the flag changes nothing. Anything else stays manual.
        const bool playerTarget = spec->kind == TapUntapAllSpec::Kind::UntapAll && spec->hasValidTgts &&
                                  spec->validTgts.players != TargetSpec::None;
        if (!playerTarget || spec->controllerUntaps != ScriptAbility::FlagState::True) {
            reasons.append(QStringLiteral("param:%1.ControllerUntaps").arg(ability.api));
        }
    }
    // TapperController$ True: the link's controller is the one who taps, whoever's permanents are swept (Power Sink,
    // Sands of Time). The server's sweep taps as the controller already, so the flag changes nothing for TapAll.
    if (spec->tapperController != ScriptAbility::FlagState::Absent &&
        (spec->kind != TapUntapAllSpec::Kind::TapAll || spec->tapperController != ScriptAbility::FlagState::True)) {
        reasons.append(QStringLiteral("param:%1.TapperController").arg(ability.api));
    }
    const auto checkRemember = [&](const char *key, ScriptAbility::FlagState state, bool own) {
        if (state != ScriptAbility::FlagState::Absent && (!own || state != ScriptAbility::FlagState::True)) {
            reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, QLatin1String(key)));
        }
    };
    checkRemember("RememberTapped", spec->rememberTapped, spec->kind == TapUntapAllSpec::Kind::TapAll);
    checkRemember("RememberUntapped", spec->rememberUntapped, spec->kind != TapUntapAllSpec::Kind::TapAll);
    if (!spec->hasValidCards) {
        reasons.append(QStringLiteral("valid:%1.nothing-valid").arg(ability.api));
    }
    if (spec->hasValidTgts) {
        // "Tap all creatures target player controls": the target is a player; a card target stays manual.
        if (spec->validTgts.players == TargetSpec::None || !spec->validTgts.cardTerms.isEmpty() ||
            spec->validTgts.activeOnly || !spec->validTgts.isSupported()) {
            reasons.append(QStringLiteral("targets:%1").arg(ability.api));
        }
    }
    return reasons;
}

} // namespace

void registerTapUntapAllChecks(EffectRegistry &registry)
{
    EffectCheck check;
    // SELX: the face's SVars reach the check, so a stat test against X, Y or a named value is judged when readable.
    check.check = listCheck(checkTapUntapAll);
    check.changesBoard = true;
    registry.add(QStringLiteral("TapAll"), check);
    registry.add(QStringLiteral("UntapAll"), check);
    registry.add(QStringLiteral("TapOrUntapAll"), check);
    registry.add(QStringLiteral("TaporUntapAll"), check); // the old spelling some scripts use
}

} // namespace rules
