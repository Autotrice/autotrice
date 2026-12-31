// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CHECK_CONTEXT_H
#define COCKATRICE_RULES_CHECK_CONTEXT_H

#include <QMap>
#include <QString>

namespace rules
{

struct ScriptAbility;
struct TriggerScope;

/// What an effect family's check may read about the link it judges (#4656). `svars` and `scope` are null when the
/// caller has no face or offered trigger.
struct CheckContext
{
    const ScriptAbility &ability;
    const QMap<QString, QString> *svars = nullptr;
    const TriggerScope *scope = nullptr;
    bool playerChosen = false;
    bool hasTarget = false;
    bool loneParentTarget = false;
};

} // namespace rules

#endif
