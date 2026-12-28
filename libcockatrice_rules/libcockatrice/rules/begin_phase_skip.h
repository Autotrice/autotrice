// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef BEGIN_PHASE_SKIP_H
#define BEGIN_PHASE_SKIP_H

#include "card_script.h"
#include "script_support.h"

#include <QHash>
#include <QSet>
#include <QString>

namespace rules
{

/// BEGINPHASE-SKIP: a permanent's `R:Event$ BeginPhase | ActiveZones$ Battlefield | [ValidPlayer$ You |] Phase$ Draw |
/// Skip$ True` line ("Skip your draw step", "Players skip their upkeep steps", "Skip your upkeep step if you have no
/// cards in hand"). The server skips that step when it would begin: for the line's controller (`You`), for an opponent
/// (`Opponent`), or for every player (no ValidPlayer$ or `Player`). A `Hellbent$ True` line applies only while the
/// player whose step it is has no cards in hand. Any other phase, extra key, or a body that is not a plain skip is
/// not read (supported stays false).
struct BeginPhaseSkip
{
    /// Server phase number of the step skipped (0 untap, 1 upkeep, 2 draw, ...); -1 when not supported.
    int phase = -1;
    bool supported = false;
    /// Whose step the line skips, judged against the permanent's controller. Every player when none is named.
    enum class Who
    {
        EveryPlayer,
        Holder,   ///< `ValidPlayer$ You`: only the controller's own step
        Opponent, ///< `ValidPlayer$ Opponent`: only an opponent's step
    };
    Who who = Who::EveryPlayer;
    bool hellbent = false; ///< `Hellbent$ True`: only while the player whose step it is has no cards in hand

    /// Whether the permanent carrying this line, controlled by @p holderPlayerId, skips @p stepPhase of
    /// @p activePlayerId's turn. @p activePlayerHellbent is that player's hand state.
    [[nodiscard]] bool appliesTo(int activePlayerId, int holderPlayerId, bool activePlayerHellbent) const
    {
        if (!supported || phase < 0) {
            return false;
        }
        if (hellbent && !activePlayerHellbent) {
            return false;
        }
        switch (who) {
            case Who::EveryPlayer:
                return true;
            case Who::Holder:
                return holderPlayerId == activePlayerId;
            case Who::Opponent:
                return holderPlayerId != activePlayerId;
        }
        return false;
    }

    static BeginPhaseSkip parse(const ScriptAbility &line)
    {
        BeginPhaseSkip out;
        if (!line.isValid() || line.kind != QLatin1String("Event") || line.api != QLatin1String("BeginPhase")) {
            return out;
        }
        static const QSet<QString> lineKeys = {"Event",    "ActiveZones", "ValidPlayer", "Phase",  "Skip",
                                               "Hellbent", "Description", "Secondary",   "AddSVar"};
        for (const auto &[key, value] : line.params) {
            Q_UNUSED(value);
            if (!lineKeys.contains(key) && !isIgnoredParam(key)) {
                return out;
            }
        }
        if (line.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield") ||
            line.param(QStringLiteral("Skip")).trimmed() != QLatin1String("True")) {
            return out;
        }
        const QString who = line.param(QStringLiteral("ValidPlayer")).trimmed();
        if (who.isEmpty() || who == QLatin1String("Player")) {
            out.who = Who::EveryPlayer;
        } else if (who == QLatin1String("You")) {
            out.who = Who::Holder;
        } else if (who == QLatin1String("Opponent")) {
            out.who = Who::Opponent;
        } else {
            return out;
        }
        out.hellbent = line.param(QStringLiteral("Hellbent")).trimmed() == QLatin1String("True");
        if (line.has(QStringLiteral("Hellbent")) && !out.hellbent) {
            return out;
        }
        static const QHash<QString, int> phases = {
            {"Untap", 0},
            {"Upkeep", 1},
            {"Draw", 2},
            {"Main1", 3},
            {"PreCombatMain", 3},
            {"BeginCombat", 4},
            {"DeclareAttackers", 5},
            {"DeclareBlockers", 6},
            {"CombatDamage", 7},
            {"EndOfCombat", 8},
            {"Main2", 9},
            {"PostCombatMain", 9},
            {"EndOfTurn", 10},
            {"End", 10},
            {"Cleanup", 11},
        };
        const QString phase = line.param(QStringLiteral("Phase")).trimmed();
        if (!phases.contains(phase)) {
            return out;
        }
        out.phase = phases.value(phase);
        out.supported = true;
        return out;
    }
};

/// BEGINPHASE-OPTIONAL: a permanent's `R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Draw
/// | Optional$ True | ReplaceWith$ <SVar>` line (Fasting: "You may skip your draw step. If you do, you gain 2 life").
/// The server offers it to the controller as the step begins (a trigger the card script grows from the line, see
/// card_script.cpp): accepting skips the rest of the step and runs the ReplaceWith$ body, declining leaves the step.
/// Only the controller's own draw step is read; any other phase, player or extra key is not (supported stays false).
struct BeginPhaseOptional
{
    bool supported = false;
    int phase = -1;      ///< server phase number of the step offered (2 draw)
    QString replaceWith; ///< the SVar the line runs when the step is skipped; empty for none
    QString description;

    static BeginPhaseOptional parse(const ScriptAbility &line)
    {
        BeginPhaseOptional out;
        if (!line.isValid() || line.kind != QLatin1String("Event") || line.api != QLatin1String("BeginPhase")) {
            return out;
        }
        static const QSet<QString> lineKeys = {"Event",    "ActiveZones", "ValidPlayer", "Phase",
                                               "Optional", "ReplaceWith", "Description", "Secondary",
                                               "AddSVar",  "Skip",        "Layer"};
        for (const auto &[key, value] : line.params) {
            Q_UNUSED(value);
            if (!lineKeys.contains(key) && !isIgnoredParam(key)) {
                return out;
            }
        }
        if (line.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield") ||
            line.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True") ||
            line.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You") ||
            line.param(QStringLiteral("Phase")).trimmed() != QLatin1String("Draw")) {
            return out;
        }
        if (line.has(QStringLiteral("Skip")) && line.param(QStringLiteral("Skip")).trimmed() != QLatin1String("True")) {
            return out;
        }
        out.phase = 2;
        out.replaceWith = line.param(QStringLiteral("ReplaceWith")).trimmed();
        out.description = line.param(QStringLiteral("Description")).trimmed();
        out.supported = true;
        return out;
    }

    /// parse(), and the `ReplaceWith$` body must be a supported single link on @p face (CR 614.1: "if you do" runs only
    /// a body the server can run); a missing or unsupported SVar leaves supported false.
    static BeginPhaseOptional parse(const ScriptAbility &line, const CardFace &face)
    {
        BeginPhaseOptional out = parse(line);
        if (!out.supported || out.replaceWith.isEmpty()) {
            return out;
        }
        const ScriptAbility body = ScriptAbility::parse(face.svars.value(out.replaceWith));
        if (!face.svars.contains(out.replaceWith) || !body.isValid() || body.has(QStringLiteral("SubAbility")) ||
            !checkAbilityLink(body, false, &face.svars).isEmpty()) {
            return BeginPhaseOptional();
        }
        return out;
    }
};

} // namespace rules

#endif // BEGIN_PHASE_SKIP_H
