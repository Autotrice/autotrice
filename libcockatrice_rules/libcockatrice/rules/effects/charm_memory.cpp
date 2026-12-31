// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// CharmMemory: the support side of the internal link the Charm resolver splices in after a mode choice, so a card
// with ChoiceRestriction$ remembers what it picked. The resolve side is game/effects/charm_memory_handler.cpp.

#include "../check_context.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkCharmMemory(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Ability", "Restriction", "Modes"};
    return checkLinkParams(ability, allowed, playerChosen);
}

/// E3: the internal link spliced in after a `SetChosenMode$ True` GenericChoice answer.
QStringList checkChosenModeRecord(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Mode"};
    return checkLinkParams(ability, allowed, playerChosen);
}

} // namespace

void registerCharmMemoryChecks(EffectRegistry &registry)
{
    EffectCheck record;
    record.check = listCheck(checkChosenModeRecord);
    record.changesBoard = false;
    registry.add(QStringLiteral("ChosenModeRecord"), record);

    EffectCheck check;
    check.check = listCheck(checkCharmMemory);
    check.changesBoard = false;
    registry.add(QStringLiteral("CharmMemory"), check);
}

} // namespace rules
