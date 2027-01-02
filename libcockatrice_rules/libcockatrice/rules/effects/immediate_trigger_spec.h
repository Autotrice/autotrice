// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_IMMEDIATE_TRIGGER_SPEC_H
#define COCKATRICE_RULES_EFFECTS_IMMEDIATE_TRIGGER_SPEC_H

#include "../card_script.h"
#include "../rules_primitives.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of an `ImmediateTrigger` link (and its `Execute$` line's description) read by
/// `immediate_trigger_handler.cpp`.
struct ImmediateTriggerSpec
{
    bool hasConditionCompare = false;
    QString conditionCompare;
    bool hasConditionDefined = false;
    QString conditionDefined;
    bool hasConditionPresent = false;
    QString conditionPresent;
    bool hasConditionZone = false;
    QStringList conditionZones;
    QString execute;
    bool hasIsPresent = false;
    QString isPresent;
    QString presentCompare;
    QString presentDefined;
    QStringList presentZones;
    bool rememberDiscarded = false;
    bool rememberEach = false;
    QString rememberObjects;
    QString rememberSVarAmount;
    QString triggerAmount;
    QString spellDescription;

    [[nodiscard]] bool hasAnyCondition() const
    {
        return hasConditionPresent || hasConditionDefined || hasConditionCompare || hasConditionZone;
    }

    [[nodiscard]] bool defersController() const
    {
        return conditionDefined == QLatin1String("Self") &&
               conditionPresent == QLatin1String("Card.ControlledBy ParentTarget") && !hasConditionCompare &&
               !hasConditionZone;
    }

    static QStringList parseUniqueZones(const QString &raw)
    {
        QStringList zones;
        for (const QString &zone : splitTrimmed(raw, QLatin1Char(','), Qt::KeepEmptyParts)) {
            if (!zone.isEmpty() && !zones.contains(zone)) {
                zones.append(zone);
            }
        }
        return zones;
    }

    static ImmediateTriggerSpec parse(const ScriptAbility &ability)
    {
        ImmediateTriggerSpec spec;
        spec.hasConditionCompare = ability.has(QStringLiteral("ConditionCompare"));
        spec.conditionCompare = ability.param(QStringLiteral("ConditionCompare")).trimmed();
        spec.hasConditionDefined = ability.has(QStringLiteral("ConditionDefined"));
        spec.conditionDefined = ability.param(QStringLiteral("ConditionDefined")).trimmed();
        spec.hasConditionPresent = ability.has(QStringLiteral("ConditionPresent"));
        spec.conditionPresent = ability.param(QStringLiteral("ConditionPresent")).trimmed();
        spec.hasConditionZone = ability.has(QStringLiteral("ConditionZone"));
        spec.conditionZones = parseUniqueZones(ability.param(QStringLiteral("ConditionZone")));
        spec.execute = ability.param(QStringLiteral("Execute")).trimmed();
        spec.hasIsPresent = ability.has(QStringLiteral("IsPresent"));
        spec.isPresent = ability.param(QStringLiteral("IsPresent")).trimmed();
        spec.presentCompare = ability.param(QStringLiteral("PresentCompare")).trimmed();
        spec.presentDefined = ability.param(QStringLiteral("PresentDefined")).trimmed();
        spec.presentZones = parseUniqueZones(ability.param(QStringLiteral("PresentZone")));
        spec.rememberDiscarded = ability.param(QStringLiteral("RememberDiscarded")).trimmed() == QLatin1String("True");
        spec.rememberEach = ability.param(QStringLiteral("RememberEach")).trimmed() == QLatin1String("True");
        spec.rememberObjects = ability.param(QStringLiteral("RememberObjects")).trimmed();
        spec.rememberSVarAmount = ability.param(QStringLiteral("RememberSVarAmount")).trimmed();
        spec.triggerAmount = ability.param(QStringLiteral("TriggerAmount")).trimmed();
        spec.spellDescription = ability.param(QStringLiteral("SpellDescription")).trimmed();
        return spec;
    }

    static std::shared_ptr<const ImmediateTriggerSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ImmediateTriggerSpec>(ability, &ImmediateTriggerSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_IMMEDIATE_TRIGGER_SPEC_H
