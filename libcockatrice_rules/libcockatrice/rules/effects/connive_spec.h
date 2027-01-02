// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CONNIVE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CONNIVE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>
#include <memory>

namespace rules
{

/// Parsed form of a `Connive` / `Recruit` link (including staged continuations) read by `connive_handler.cpp`.
struct ConniveSpec
{
    bool hasStage = false;
    QString stage;
    int stageCtrl = 0;
    int stageSubject = 0;
    bool hasStageRest = false;
    QList<int> stageRest;
    bool hasConniveNum = false;
    int conniveNum = 1;
    int conniveLeft = 1;
    bool hasDefined = false;
    QString definedRaw;
    bool hasValidTgts = false;

    [[nodiscard]] QString definedOr(const QString &fallback) const
    {
        return hasDefined ? definedRaw : fallback;
    }

    static ConniveSpec parse(const ScriptAbility &ability)
    {
        ConniveSpec spec;
        spec.hasStage = ability.has(QStringLiteral("ConniveStage"));
        spec.stage = ability.param(QStringLiteral("ConniveStage"));
        spec.stageCtrl = ability.param(QStringLiteral("ConniveCtrl")).toInt();
        spec.stageSubject = ability.param(QStringLiteral("ConniveSubject")).toInt();
        spec.hasStageRest = ability.has(QStringLiteral("ConniveRest"));
        for (const QString &part :
             ability.param(QStringLiteral("ConniveRest")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            spec.stageRest.append(part.toInt());
        }
        spec.hasConniveNum = ability.has(QStringLiteral("ConniveNum"));
        spec.conniveNum = qMax(1, ability.param(QStringLiteral("ConniveNum"), QStringLiteral("1")).toInt());
        spec.conniveLeft = qMax(1, ability.param(QStringLiteral("ConniveLeft"), QStringLiteral("1")).toInt());
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.definedRaw = ability.param(QStringLiteral("Defined"));
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const ConniveSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ConniveSpec>(ability, &ConniveSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CONNIVE_SPEC_H
