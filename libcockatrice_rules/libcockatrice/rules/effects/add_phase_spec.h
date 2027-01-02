// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ADD_PHASE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ADD_PHASE_SPEC_H

#include "../card_script.h"

#include <QList>
#include <QMap>
#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ AddPhase` / `SP$ AddPhase` link (and delayed-trigger lines read by
/// add_phase.cpp and add_phase_handler.cpp).
struct AddPhaseSpec
{
    bool hasConditionPlayerTurn = false;
    QString conditionPlayerTurn;
    bool validConditionPlayerTurn = true;

    bool hasConditionPhases = false;
    QString conditionPhasesRaw;
    QList<int> conditionPhases;
    bool conditionPhasesValid = true;

    bool hasBeforeFirstPostCombatMainEnd = false;
    QString beforeFirstPostCombatMainEnd;

    bool hasExtraPhase = false;
    QString extraPhaseRaw;
    int extraPhase = -1;
    int extraPhaseExit = -1;

    bool hasAfterPhase = false;
    QString afterPhaseRaw;
    int afterPhase = -1;

    bool hasFollowedBy = false;
    QString followedByRaw;
    int followedBy = -1;

    bool hasNumPhases = false;
    QString numPhasesRaw;
    bool numPhasesValid = true;

    bool hasExtraPhaseDelayedTrigger = false;
    QString extraPhaseDelayedTrigger;
    bool hasExtraPhaseDelayedTriggerExecute = false;
    QString extraPhaseDelayedTriggerExecute;

    bool hasValidTgts = false;
    QString subAbility;
    QString validPlayer;

    static AddPhaseSpec parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const AddPhaseSpec> cached(const ScriptAbility &ability,
                                                      const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ADD_PHASE_SPEC_H
