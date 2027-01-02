// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// ExchangeTextBox: the support side. The resolve side is game/effects/exchange_text_box_handler.cpp
// in the network library.
//
// Supported: "choose two target creatures; exchange their text boxes" (`ValidTgts$ Creature | TargetMin$ 2 |
// TargetMax$ 2`), lasting `Duration$ AsLongAsInPlay` (as long as the source stays on the battlefield; Exchange of
// Words) or, with no Duration, while both creatures stay (the swap ends when either leaves).
// Everything else (a `Defined$` subject such as Deadpool's `Self & ChosenCard`, other target filters or counts, other
// durations) stays manual.

#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "effect_spec_cache.h"
#include "exchange_text_box_spec.h"

namespace rules
{

ExchangeTextBoxSpec ExchangeTextBoxSpec::parse(const ScriptAbility &ability)
{
    ExchangeTextBoxSpec spec;
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    spec.targetsTwoCreatures = ability.param(QStringLiteral("ValidTgts")).trimmed() == QLatin1String("Creature");
    spec.validCount = ability.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("2") &&
                      ability.param(QStringLiteral("TargetMax")).trimmed() == QLatin1String("2");
    const QString duration = ability.param(QStringLiteral("Duration")).trimmed();
    if (duration.isEmpty()) {
        spec.duration = Duration::BothStay;
    } else if (duration == QLatin1String("AsLongAsInPlay")) {
        spec.duration = Duration::AsLongAsInPlay;
    } else {
        spec.duration = Duration::Invalid;
    }
    return spec;
}

std::shared_ptr<const ExchangeTextBoxSpec> ExchangeTextBoxSpec::cached(const ScriptAbility &link)
{
    return detail::cachedLinkSpec<ExchangeTextBoxSpec>(link, &ExchangeTextBoxSpec::parse);
}

namespace
{

QStringList checkExchangeTextBox(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Duration", "TgtPrompt"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const std::shared_ptr<const ExchangeTextBoxSpec> spec = ExchangeTextBoxSpec::cached(ability);
    if (spec->hasDefined) {
        reasons.append(QStringLiteral("param:ExchangeTextBox.Defined"));
    }
    if (!spec->targetsTwoCreatures) {
        reasons.append(QStringLiteral("param:ExchangeTextBox.ValidTgts"));
    }
    if (!spec->validCount) {
        reasons.append(QStringLiteral("param:ExchangeTextBox.TargetCount"));
    }
    if (spec->duration == ExchangeTextBoxSpec::Duration::Invalid) {
        reasons.append(QStringLiteral("param:ExchangeTextBox.Duration"));
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerExchangeTextBoxChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkExchangeTextBox);
    check.changesBoard = true;
    registry.add(QStringLiteral("ExchangeTextBox"), check);
}

} // namespace rules
