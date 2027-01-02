// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_GAME_LINE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_GAME_LINE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the script-line keys read by `server_game.cpp`.
struct GameLineSpec
{
    QString activeZones;
    QString affected;
    QString changeNum;
    QString controlOpponentsSearchingLibrary;
    QString costRaw;
    bool counterNumOk = false;
    int counterNum = 0;
    QString counterType;
    bool hasDefined = false;
    QString defined;
    QString destination;
    bool hasLayer = false;
    QString layer;
    bool mandatory = false;
    QString origin;
    bool hasReplaceWith = false;
    bool hasSubAbility = false;
    QString subAbility;
    QString validLoseReason;
    QString validPlayer;

    static GameLineSpec parse(const ScriptAbility &ability)
    {
        GameLineSpec spec;
        spec.activeZones = ability.param(QStringLiteral("ActiveZones")).trimmed();
        spec.affected = ability.param(QStringLiteral("Affected")).trimmed();
        spec.changeNum = ability.param(QStringLiteral("ChangeNum")).trimmed();
        spec.controlOpponentsSearchingLibrary =
            ability.param(QStringLiteral("ControlOpponentsSearchingLibrary")).trimmed();
        spec.costRaw = ability.param(QStringLiteral("Cost"));
        spec.counterNum = ability.param(QStringLiteral("CounterNum")).trimmed().toInt(&spec.counterNumOk);
        spec.counterType = ability.param(QStringLiteral("CounterType")).trimmed();
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.destination = ability.param(QStringLiteral("Destination")).trimmed();
        spec.hasLayer = ability.has(QStringLiteral("Layer"));
        spec.layer = ability.param(QStringLiteral("Layer")).trimmed();
        spec.mandatory = ability.param(QStringLiteral("Mandatory")).trimmed() == QLatin1String("True");
        spec.origin = ability.param(QStringLiteral("Origin")).trimmed();
        spec.hasReplaceWith = ability.has(QStringLiteral("ReplaceWith"));
        spec.hasSubAbility = ability.has(QStringLiteral("SubAbility"));
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.validLoseReason = ability.param(QStringLiteral("ValidLoseReason")).trimmed();
        spec.validPlayer = ability.param(QStringLiteral("ValidPlayer")).trimmed();
        return spec;
    }

    static std::shared_ptr<const GameLineSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<GameLineSpec>(ability, &GameLineSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_GAME_LINE_SPEC_H
