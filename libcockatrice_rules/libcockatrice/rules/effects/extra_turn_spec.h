// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EXTRA_TURN_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EXTRA_TURN_SPEC_H

#include "../card_script.h"
#include "../target_spec.h"

#include <QMap>
#include <QString>
#include <QtGlobal>
#include <memory>

namespace rules
{

/// Parsed form of `AddTurn`, `SkipTurn`, `SkipPhase` links (and the delayed-trigger line read by
/// extra_turn_handler.cpp).
struct ExtraTurnSpec
{
    enum class SkipSpan
    {
        NextOne,
        NextOneThisTurn,
        WholeTurn,
        WholeNextTurn,
    };

    QString defined; ///< trimmed `Defined$`, defaulting to "You" when absent
    bool hasValidTgts = false;
    TargetSpec validTgts;

    QString step;
    QString phase;
    QString start;
    QString duration;

    bool phaseSkipValid = false;
    quint32 phaseSkipMask = 0;
    SkipSpan phaseSkipSpan = SkipSpan::NextOne;

    bool hasSkipUntap = false;
    QString skipUntap;

    bool hasNumTurns = false;
    QString numTurnsRaw;
    bool numTurnsValid = true;

    bool hasExtraTurnDelayedTrigger = false;
    QString extraTurnDelayedTrigger;
    bool hasExtraTurnDelayedTriggerExecute = false;
    QString extraTurnDelayedTriggerExecute;

    QString execute;

    static ExtraTurnSpec parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const ExtraTurnSpec> cached(const ScriptAbility &ability,
                                                       const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EXTRA_TURN_SPEC_H
