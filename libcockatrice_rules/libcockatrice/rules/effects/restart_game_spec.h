// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_RESTART_GAME_SPEC_H
#define COCKATRICE_RULES_EFFECTS_RESTART_GAME_SPEC_H

#include "../card_script.h"

#include <QMap>
#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ RestartGame` / `SP$ RestartGame` link.
/// Note: restart_game_handler.cpp ignores the link parameters directly and restarts with the
/// non-Aura permanent cards exiled with the source, ending the chain before SubAbility$.
struct RestartGameSpec
{
    QString restrictFromZone;
    QString restrictFromValid;
    QString subAbility;
    bool subAbilityIsKeptReturn = false;

    static bool isKeptReturn(const ScriptAbility &ability);
    static RestartGameSpec parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const RestartGameSpec> cached(const ScriptAbility &ability,
                                                         const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_RESTART_GAME_SPEC_H
