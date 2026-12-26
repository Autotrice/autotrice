// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "lose_abilities.h"

#include "combat_restriction.h"
#include "keyword_grant.h"
#include "pt_static.h"
#include "script_support.h"

#include <QSet>

namespace rules
{

namespace
{

bool parseStrippedCdaSide(const QString &side, int &value)
{
    const QString s = side.trimmed();
    if (parsePTSide(s, value)) {
        return true;
    }
    if (s == QLatin1String("*")) {
        value = 0;
        return true;
    }
    if (s.endsWith(QLatin1String("+*")) || s.endsWith(QLatin1String("-*"))) {
        return parsePTSide(s.chopped(2), value);
    }
    if (s.startsWith(QLatin1String("*+"))) {
        return parsePTSide(s.mid(2), value);
    }
    if (s.startsWith(QLatin1String("*-"))) {
        int n = 0;
        if (parsePTSide(s.mid(2), n)) {
            value = -n;
            return true;
        }
        return false;
    }
    return false;
}

} // namespace

namespace
{

LoseAbilitiesStatic
parseLoseAbilities(const ScriptAbility &ability, const QMap<QString, QString> &svars, bool graveyard);

} // namespace

LoseAbilitiesStatic LoseAbilitiesStatic::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    return parseLoseAbilities(ability, svars, false);
}

LoseAbilitiesStatic LoseAbilitiesStatic::parseGraveyard(const ScriptAbility &ability,
                                                        const QMap<QString, QString> &svars)
{
    return parseLoseAbilities(ability, svars, true);
}

namespace
{

LoseAbilitiesStatic
parseLoseAbilities(const ScriptAbility &ability, const QMap<QString, QString> &svars, bool graveyard)
{
    LoseAbilitiesStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !ability.has(QStringLiteral("RemoveAllAbilities"))) {
        return result;
    }
    // A static that works on cards in another zone does not change what is on the battlefield.
    const QString zoneWord = ability.has(QStringLiteral("AffectedZone"))
                                 ? ability.param(QStringLiteral("AffectedZone")).trimmed()
                                 : QString();
    if (graveyard ? zoneWord != QLatin1String("Graveyard")
                  : (!zoneWord.isEmpty() && zoneWord != QLatin1String("Battlefield"))) {
        return result;
    }
    result.present = true;
    result.graveyard = graveyard;

    if (ability.param(QStringLiteral("RemoveAllAbilities")).trimmed() != QLatin1String("True")) {
        result.unsupported.append(QStringLiteral("static-param:Continuous.RemoveAllAbilities"));
    }
    // EffectZone$ is where the line is hosted: an emblem in the command zone removes abilities from the battlefield
    // like a permanent does. A zone the walk doesn't read stays unsupported.
    if (!effectZonesWalked(ability)) {
        result.unsupported.append(QStringLiteral("static-param:Continuous.EffectZone"));
    }

    static const QSet<QString> graveyardAllowed = {"Affected", "RemoveAllAbilities", "AffectedZone", "EffectZone"};
    static const QSet<QString> allowed = {
        "Affected", "AffectedDefined", "RemoveAllAbilities", "AffectedZone", "EffectZone", "AddPower", "AddToughness",
        "SetPower", "SetToughness", "Secondary",
        // J2d: a grant on the same line outlives the line's own removal; AbilityGrant judges it
        "AddAbility", "AddSVar",
        // R2c2: a keyword on the same line is granted after the removal ("loses all other abilities and has defender")
        "AddKeyword",
        // layers 4/5 of the same line: TypeGrant and ColorStatic judge these
        "AddType", "SetColor", "AddColor", "RemoveType", "RemoveCardTypes", "RemoveCreatureTypes",
        "RemoveArtifactTypes",
        // CONT-BECOMES: a land-type removal rides on the same line (Alpine Moon); TypeGrant applies it first.
        "RemoveLandTypes"};
    // HIDDEN-KW: "loses all abilities and can't attack or block" - the combat restriction beside the removal is
    // CombatRestriction's, judged from the same line (without the removal, which is this parser's).
    ScriptAbility combatLine = ability;
    combatLine.params.removeIf([](const auto &param) { return param.first == QLatin1String("RemoveAllAbilities"); });
    const bool hiddenKeyword =
        ability.has(QStringLiteral("AddHiddenKeyword")) && CombatRestriction::parse(combatLine).isSupported();
    bool hasDisallowedParam = false;
    for (const auto &param : ability.params) {
        if (hiddenKeyword && param.first == QLatin1String("AddHiddenKeyword")) {
            continue;
        }
        if (param.first == QLatin1String("SetName") && NameStatic::parse(ability).supported) {
            continue; // NAME-STATIC: the layer 3 name, read by nameInEffect
        }
        if (!isIgnoredParam(param.first) && !(graveyard ? graveyardAllowed : allowed).contains(param.first) &&
            !StaticCondition::isGateKey(param.first, ability)) {
            hasDisallowedParam = true;
            break;
        }
    }
    if (hasDisallowedParam) {
        result.unsupported.append(QStringLiteral("static-param:Continuous.RemoveAllAbilities"));
    }

    if (!graveyard && (ability.has(QStringLiteral("AddPower")) || ability.has(QStringLiteral("AddToughness")) ||
                       ability.has(QStringLiteral("SetPower")) || ability.has(QStringLiteral("SetToughness")))) {
        // Strip RemoveAllAbilities so PtStatic::parse does not recurse back into LoseAbilitiesStatic::parse.
        ScriptAbility rest = ability;
        rest.params.clear();
        for (const auto &param : ability.params) {
            if (param.first != QLatin1String("RemoveAllAbilities")) {
                rest.params.append(param);
            }
        }
        const PtStatic pt = PtStatic::parse(rest, svars);
        if (pt.kind == PtStatic::Unsupported || pt.defining) {
            result.unsupported.append(pt.reasons);
            result.unsupported.append(QStringLiteral("static-param:Continuous.RemoveAllAbilities"));
        }
    }

    result.condition = StaticCondition::parse(ability);
    if (result.condition.conditional) {
        result.unsupported.append(result.condition.reasons);
        if (result.condition.isSupported()) {
            result.unsupported.append(result.condition.unmeasurable(svars));
        }
    }

    const QString selector = continuousAffectedSelector(ability, result.unsupported);
    if (!selector.isEmpty()) {
        result.affected = ValidSelector::parse(selector);
        for (const QString &part : result.affected.unsupported) {
            result.unsupported.append(QStringLiteral("valid:") + part);
        }
    }
    result.unsupported.removeDuplicates();
    return result;
}

} // namespace

bool parseStrippedCdaPt(const QString &pt, int &power, int &toughness)
{
    QString powerSide;
    QString toughnessSide;
    if (!splitPT(pt, powerSide, toughnessSide)) {
        return false;
    }
    return parseStrippedCdaSide(powerSide, power) && parseStrippedCdaSide(toughnessSide, toughness);
}

} // namespace rules
