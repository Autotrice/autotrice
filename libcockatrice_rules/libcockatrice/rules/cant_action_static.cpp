// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "cant_action_static.h"

#include "script_support.h"

#include <QSet>

namespace rules
{

namespace
{

/// A zone list as lower-case words; `EffectZone$` defaults to the battlefield.
QStringList zoneWords(const ScriptAbility &ability, const QString &key)
{
    QStringList out;
    for (const QString &zone :
         ability.param(key, QStringLiteral("Battlefield")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        out.append(zone.trimmed().toLower());
    }
    return out;
}

/// Appends `param:<key>` for every parameter not in @p allowed (Mode, ignored text hints and Secondary are always
/// fine).
void noteUnknownParams(const ScriptAbility &ability, const QSet<QString> &allowed, QStringList &reasons)
{
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (key == QLatin1String("Mode") || key == QLatin1String("Secondary") || isIgnoredParam(key) ||
            StaticCondition::isGateKey(key) || allowed.contains(key)) {
            continue;
        }
        reasons.append(QStringLiteral("param:") + key);
    }
}

} // namespace

QString normalizedCounterName(const QString &forgeName)
{
    const QString lower = forgeName.trimmed().toLower();
    if (lower == QLatin1String("p1p1") || lower == QLatin1String("+1/+1 counter")) {
        return QStringLiteral("+1/+1");
    }
    if (lower == QLatin1String("m1m1") || lower == QLatin1String("-1/-1 counter")) {
        return QStringLiteral("-1/-1");
    }
    return lower;
}

CantDrawStatic CantDrawStatic::parse(const ScriptAbility &ability)
{
    CantDrawStatic out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("CantDraw")) {
        return out;
    }
    out.present = true;
    static const QSet<QString> allowed = {"ValidPlayer", "DrawLimit", "EffectZone"};
    noteUnknownParams(ability, allowed, out.reasons);

    // ZONE-WORDS: the battlefield and the command zone (an emblem or effect) are read; any other zone is refused.
    staticZoneOk(ability, {QStringLiteral("Battlefield"), QStringLiteral("Command")}, out.reasons,
                 QStringLiteral("EffectZone"), nullptr, &out.commandZone);

    const QString who = ability.param(QStringLiteral("ValidPlayer"), QStringLiteral("Player")).trimmed();
    out.who = ValidSelector::parsePlayerWord(who);
    if (out.who == ValidSelector::PlayerWord::None) {
        out.reasons.append(QStringLiteral("valid:") + who);
        out.who = ValidSelector::PlayerWord::Player;
    }

    if (ability.has(QStringLiteral("DrawLimit"))) {
        const QString raw = ability.param(QStringLiteral("DrawLimit")).trimmed();
        bool ok = false;
        const int limit = raw.toInt(&ok);
        if (!ok || limit < 0) {
            out.reasons.append(QStringLiteral("draw_limit:") + raw);
        } else {
            out.drawLimit = limit;
        }
    }

    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

DrawFromBottomStatic DrawFromBottomStatic::parse(const ScriptAbility &ability)
{
    DrawFromBottomStatic out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("DrawFromBottom")) {
        return out;
    }
    out.present = true;
    noteUnknownParams(ability, {QStringLiteral("ValidPlayer")}, out.reasons);

    const QString who = ability.param(QStringLiteral("ValidPlayer"), QStringLiteral("Player")).trimmed();
    out.who = ValidSelector::parsePlayerWord(who);
    if (out.who == ValidSelector::PlayerWord::None) {
        out.reasons.append(QStringLiteral("valid:") + who);
        out.who = ValidSelector::PlayerWord::Player;
    }

    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

CantBecomeMonarchStatic CantBecomeMonarchStatic::parse(const ScriptAbility &ability)
{
    CantBecomeMonarchStatic out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") ||
        ability.api != QLatin1String("CantBecomeMonarch")) {
        return out;
    }
    out.present = true;
    static const QSet<QString> allowed = {"ValidPlayer"};
    noteUnknownParams(ability, allowed, out.reasons);
    const QString who = ability.param(QStringLiteral("ValidPlayer"), QStringLiteral("Player")).trimmed();
    out.who = ValidSelector::parsePlayerWord(who);
    if (out.who == ValidSelector::PlayerWord::None) {
        out.reasons.append(QStringLiteral("valid:") + who);
        out.who = ValidSelector::PlayerWord::Player;
    }
    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

CantBeCopiedStatic CantBeCopiedStatic::parse(const ScriptAbility &ability)
{
    CantBeCopiedStatic out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("CantBeCopied")) {
        return out;
    }
    out.present = true;
    static const QSet<QString> allowed = {"ValidCard", "EffectZone"};
    noteUnknownParams(ability, allowed, out.reasons);
    // Only "this spell can't be copied" (Card.Self, from the stack) is read.
    if (ability.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self")) {
        out.reasons.append(QStringLiteral("valid:") + ability.param(QStringLiteral("ValidCard")).trimmed());
    }
    if (ability.param(QStringLiteral("EffectZone")).trimmed() != QLatin1String("Stack")) {
        out.reasons.append(QStringLiteral("zone:") + ability.param(QStringLiteral("EffectZone")).trimmed());
    }
    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

CantDiscardStatic CantDiscardStatic::parse(const ScriptAbility &ability)
{
    CantDiscardStatic out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("CantDiscard")) {
        return out;
    }
    out.present = true;
    static const QSet<QString> allowed = {"ValidPlayer", "ValidCause", "ForCost"};
    noteUnknownParams(ability, allowed, out.reasons);
    const QString who = ability.param(QStringLiteral("ValidPlayer"), QStringLiteral("Player")).trimmed();
    out.who = ValidSelector::parsePlayerWord(who);
    if (out.who == ValidSelector::PlayerWord::None) {
        out.reasons.append(QStringLiteral("valid:") + who);
        out.who = ValidSelector::PlayerWord::Player;
    }
    // The server stops an effect's discard only, so the static must say it leaves costs alone.
    if (ability.param(QStringLiteral("ForCost")).trimmed().compare(QLatin1String("False"), Qt::CaseInsensitive) != 0) {
        out.reasons.append(QStringLiteral("param:ForCost"));
    }
    if (ability.has(QStringLiteral("ValidCause"))) {
        const QString cause = ability.param(QStringLiteral("ValidCause")).trimmed();
        if (cause == QLatin1String("SpellAbility.OppCtrl")) {
            out.causeOpponent = true;
        } else {
            out.reasons.append(QStringLiteral("cause:") + cause);
        }
    }
    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

CantSacrificeStatic CantSacrificeStatic::parse(const ScriptAbility &ability)
{
    CantSacrificeStatic out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") ||
        (ability.api != QLatin1String("CantSacrifice") && ability.api != QLatin1String("CantExile"))) {
        return out;
    }
    out.present = true;
    out.exile = ability.api == QLatin1String("CantExile");
    static const QSet<QString> allowed = {"ValidCard", "ValidCause", "ForCost", "ActiveZones"};
    noteUnknownParams(ability, allowed, out.reasons);

    // ActiveZones$ names where the static is active; only the battlefield (the default) is read.
    if (ability.has(QStringLiteral("ActiveZones"))) {
        for (const QString &zone : zoneWords(ability, QStringLiteral("ActiveZones"))) {
            if (zone != QLatin1String("battlefield")) {
                out.reasons.append(QStringLiteral("active_zones:") + zone);
            }
        }
    }

    if (ability.has(QStringLiteral("ValidCard"))) {
        out.hasCard = true;
        out.card = ValidSelector::parse(ability.param(QStringLiteral("ValidCard")));
        for (const QString &why : out.card.unsupported) {
            out.reasons.append(QStringLiteral("selector:") + why);
        }
    }

    // ValidCause$ / ForCost$ say which sacrifices are stopped: a cost (Spell, Activated), or an effect's.
    if (ability.has(QStringLiteral("ForCost"))) {
        const QString raw = ability.param(QStringLiteral("ForCost")).trimmed();
        if (raw.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
            out.cause = Cause::ForCost;
        } else if (raw.compare(QLatin1String("False"), Qt::CaseInsensitive) == 0) {
            out.cause = Cause::NotCost;
        } else {
            out.reasons.append(QStringLiteral("param:ForCost"));
        }
    }
    if (ability.has(QStringLiteral("ValidCause"))) {
        for (const QString &part :
             ability.param(QStringLiteral("ValidCause")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString cause = part.trimmed();
            // Spell and Activated sacrifices are sacrifices paid as a cost; anything else is an effect's.
            if (cause == QLatin1String("Spell") || cause == QLatin1String("Activated")) {
                if (out.cause == Cause::Any) {
                    out.cause = Cause::ForCost;
                }
            } else if (cause == QLatin1String("Triggered.YouCtrl")) {
                // A triggered ability its controller controls: judged against the causing ability, never a cost.
                out.causeTriggered = true;
            } else if (cause == QLatin1String("SpellAbility.OppCtrl")) {
                // Only a spell or ability an opponent controls: judged against the causing player, not a cost kind.
                out.causeOpponent = true;
            } else {
                out.reasons.append(QStringLiteral("cause:") + cause);
            }
        }
    }
    if (out.causeTriggered && (out.cause == Cause::ForCost || out.causeOpponent)) {
        out.reasons.append(QStringLiteral("cause:Triggered.YouCtrl+cost")); // a trigger never pays a cost
    }
    // The triggered-ability form is read only with ForCost$ False (the server asks it before an effect moves).
    if (out.causeTriggered && out.cause != Cause::NotCost) {
        out.reasons.append(QStringLiteral("cause:Triggered.YouCtrl+ForCost"));
    }
    // CantExile is read only as the triggered-ability form: a permanent exiled by any other cause is not checked.
    if (out.exile && !out.causeTriggered) {
        out.reasons.append(QStringLiteral("cause:CantExile"));
    }

    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

CantPhaseStatic CantPhaseStatic::parse(const ScriptAbility &ability)
{
    CantPhaseStatic out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") ||
        (ability.api != QLatin1String("CantPhaseIn") && ability.api != QLatin1String("CantPhaseOut"))) {
        return out;
    }
    out.present = true;
    out.phaseOut = ability.api == QLatin1String("CantPhaseOut");
    static const QSet<QString> allowed = {"ValidCard"};
    noteUnknownParams(ability, allowed, out.reasons);

    QString valid = ability.param(QStringLiteral("ValidCard"), QStringLiteral("Card")).trimmed();
    out.hasCard = ability.has(QStringLiteral("ValidCard"));
    // A card being phased in is already phased out, so these words say nothing extra; the remembered set is the one
    // fact the server can check.
    valid.replace(QLatin1String(".phasedOutIsRemembered"), QLatin1String(".IsRemembered"));
    valid.replace(QLatin1String(".phasedOutPermanent"), QString());
    if (valid.isEmpty()) {
        valid = QStringLiteral("Card");
    }
    out.card = ValidSelector::parse(valid);
    for (const QString &why : out.card.unsupported) {
        out.reasons.append(QStringLiteral("selector:") + why);
    }

    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

bool CantPutCounterStatic::stopsCounter(const QString &counterType) const
{
    if (counterTypes.isEmpty()) {
        return true;
    }
    const QString name = normalizedCounterName(counterType);
    for (const QString &type : counterTypes) {
        if (type == QLatin1String("all") || type == name) {
            return true;
        }
    }
    return false;
}

CantPutCounterStatic CantPutCounterStatic::parse(const ScriptAbility &ability)
{
    CantPutCounterStatic out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("CantPutCounter")) {
        return out;
    }
    out.present = true;
    static const QSet<QString> allowed = {"ValidCard", "CounterType", "ValidPlayer", "AffectedZone"};
    noteUnknownParams(ability, allowed, out.reasons);

    if (ability.has(QStringLiteral("AffectedZone"))) {
        for (const QString &zone : zoneWords(ability, QStringLiteral("AffectedZone"))) {
            if (zone != QLatin1String("battlefield")) {
                out.reasons.append(QStringLiteral("affected_zone:") + zone);
            }
        }
    }

    if (ability.has(QStringLiteral("ValidCard"))) {
        out.hasCard = true;
        out.card = ValidSelector::parse(ability.param(QStringLiteral("ValidCard")));
        for (const QString &why : out.card.unsupported) {
            out.reasons.append(QStringLiteral("selector:") + why);
        }
    }

    if (ability.has(QStringLiteral("ValidPlayer"))) {
        out.hasPlayer = true;
        const QString who = ability.param(QStringLiteral("ValidPlayer")).trimmed();
        if (who == QLatin1String("Player.IsRemembered")) {
            // The players an Effect remembered: the server judges it from the Effect's held set.
            out.rememberedPlayer = true;
            out.who = ValidSelector::PlayerWord::Player;
        } else {
            out.who = ValidSelector::parsePlayerWord(who);
            if (out.who == ValidSelector::PlayerWord::None) {
                out.reasons.append(QStringLiteral("valid:") + who);
            }
        }
    }

    if (ability.has(QStringLiteral("CounterType"))) {
        for (const QString &raw :
             ability.param(QStringLiteral("CounterType")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            out.counterTypes.append(normalizedCounterName(raw));
        }
    }

    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

IgnoreLegendRuleStatic IgnoreLegendRuleStatic::parse(const ScriptAbility &ability)
{
    IgnoreLegendRuleStatic out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") ||
        ability.api != QLatin1String("IgnoreLegendRule")) {
        return out;
    }
    out.present = true;
    static const QSet<QString> allowed = {"ValidCard", "IsPresent", "PresentCompare", "PresentZone"};
    noteUnknownParams(ability, allowed, out.reasons);

    if (ability.has(QStringLiteral("ValidCard"))) {
        out.hasCard = true;
        out.card = ValidSelector::parse(ability.param(QStringLiteral("ValidCard")));
        for (const QString &why : out.card.unsupported) {
            out.reasons.append(QStringLiteral("selector:") + why);
        }
    }

    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

CantModeCardStatic CantModeCardStatic::parse(const ScriptAbility &ability, QLatin1String modeName)
{
    CantModeCardStatic out;
    if (!ability.isValid() || !ability.api.split(QLatin1Char(','), Qt::SkipEmptyParts).contains(modeName)) {
        return out;
    }
    out.present = true;
    out.card = ValidSelector::parse(ability.param(QStringLiteral("ValidCard"), QStringLiteral("Card")));
    out.condition = StaticCondition::parseParams(ability);
    return out;
}

} // namespace rules
