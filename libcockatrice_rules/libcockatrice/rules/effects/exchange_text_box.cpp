// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// ExchangeTextBox (EXCHANGE-TEXT-BOX): the support side. The resolve side is game/effects/exchange_text_box_handler.cpp
// in the network library.
//
// Supported: "choose two target creatures; exchange their text boxes" (`ValidTgts$ Creature | TargetMin$ 2 |
// TargetMax$ 2`), lasting `Duration$ AsLongAsInPlay` (as long as the source stays on the battlefield; Exchange of
// Words) or, with no Duration, while both creatures stay (the swap ends when either leaves).
// Everything else (a `Defined$` subject such as Deadpool's `Self & ChosenCard`, other target filters or counts, other
// durations) stays manual.

#include "../defined_spec.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkExchangeTextBox(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Duration", "TgtPrompt"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("Defined"))) {
        reasons.append(QStringLiteral("param:ExchangeTextBox.Defined"));
    }
    if (ability.param(QStringLiteral("ValidTgts")).trimmed() != QLatin1String("Creature")) {
        reasons.append(QStringLiteral("param:ExchangeTextBox.ValidTgts"));
    }
    if (ability.param(QStringLiteral("TargetMin")).trimmed() != QLatin1String("2") ||
        ability.param(QStringLiteral("TargetMax")).trimmed() != QLatin1String("2")) {
        reasons.append(QStringLiteral("param:ExchangeTextBox.TargetCount"));
    }
    const QString duration = ability.param(QStringLiteral("Duration")).trimmed();
    if (!duration.isEmpty() && duration != QLatin1String("AsLongAsInPlay")) {
        reasons.append(QStringLiteral("param:ExchangeTextBox.Duration"));
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerExchangeTextBoxChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkExchangeTextBox(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkExchangeTextBox;
    check.changesBoard = true;
    registry.add(QStringLiteral("ExchangeTextBox"), check);
}

} // namespace rules
