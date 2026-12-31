// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "ability_change.h"

#include "ability_facts.h"
#include "ability_grant.h"
#include "keyword_grant.h"
#include "mana_ability.h"
#include "refusal_reason.h"

#include <algorithm>

namespace rules
{

namespace
{
bool hasParamReason(const QStringList &reasons)
{
    return std::any_of(reasons.cbegin(), reasons.cend(),
                       [](const QString &reason) { return reason.startsWith(QLatin1String("param:")); });
}

AbilityChangeSpec::Pointer pointerOf(const ScriptAbility &line)
{
    const QString defined = line.param(QStringLiteral("AffectedDefined")).trimmed();
    if (defined == QLatin1String("Self")) {
        return AbilityChangeSpec::Source;
    }
    if (defined == QLatin1String("Enchanted") || defined == QLatin1String("Equipped")) {
        return AbilityChangeSpec::Host;
    }
    const QString affected = line.param(QStringLiteral("Affected"));
    if (affected.contains(QLatin1Char(','))) {
        return AbilityChangeSpec::AnyCard;
    }
    // Every property of `Type.A+B` has to hold, so one that names a single permanent is enough.
    const QStringList props = affected.section(QLatin1Char('.'), 1).split(QLatin1Char('+'));
    if (props.contains(QLatin1String("Self"))) {
        return AbilityChangeSpec::Source;
    }
    if (props.contains(QLatin1String("EnchantedBy")) || props.contains(QLatin1String("EquippedBy")) ||
        props.contains(QLatin1String("AttachedBy"))) {
        return AbilityChangeSpec::Host;
    }
    return AbilityChangeSpec::AnyCard;
}

QStringList affectedCardTypes(const ScriptAbility &line)
{
    static const QStringList cardTypes = {QStringLiteral("Artifact"),     QStringLiteral("Battle"),
                                          QStringLiteral("Creature"),     QStringLiteral("Enchantment"),
                                          QStringLiteral("Planeswalker"), QStringLiteral("Land")};
    QStringList types;
    for (const QString &part : line.param(QStringLiteral("Affected")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString type = part.section(QLatin1Char('.'), 0, 0).trimmed();
        if (!cardTypes.contains(type)) {
            return {};
        }
        types.append(type);
    }
    return types;
}
} // namespace

AbilityChangeSpec AbilityChangeSpec::parse(const CardFace &face, const ScriptAbility &ability)
{
    AbilityChangeSpec change;
    const QMap<QString, QString> &svars = face.svars;
    change.pointer = pointerOf(ability);
    change.cardTypes = affectedCardTypes(ability);
    change.dropsNonMana = ability.has(QStringLiteral("RemoveNonManaAbilities"));
    change.zones = AffectedZones::parse(ability);
    QStringList why;
    change.affected = ValidSelector::parse(continuousAffectedSelector(ability, why));
    change.condition = StaticCondition::parse(ability);
    change.readable = why.isEmpty() && change.affected.isSupported() &&
                      (!change.condition.conditional || change.condition.measurable(svars));
    change.needKeywords = !change.affected.keywordsRead().isEmpty();
    change.gains =
        ability.has(QStringLiteral("GainsAbilitiesOf")) || ability.has(QStringLiteral("GainsAbilitiesOfDefined"));
    change.nested = grantsAbilityChangingStatic(face, ability);
    if (ability.has(QStringLiteral("AddAbility"))) {
        // The reader keeps battlefield lines only; which zones the line names is judged apart (zones).
        ScriptAbility anyZone = ability;
        anyZone.params.removeIf([](const auto &param) { return param.first == QLatin1String("AffectedZone"); });
        const AbilityGrant grant = AbilityGrant::parse(anyZone, face);
        change.abilities = grant.abilities;
        // The other reasons are about running the granted line, not about whether the permanent has it.
        change.readable = change.readable && grant.present && !hasParamReason(grant.unsupported);
    }
    if (ability.has(QStringLiteral("AddKeyword"))) {
        const KeywordGrant grant = KeywordGrant::parse(ability, svars, true, true);
        for (const QString &keyword : grant.keywords) {
            if (keywordAbility(keyword) != KeywordAbility::None) {
                change.keywords.append(keyword);
            }
        }
        if (!change.keywords.isEmpty()) {
            change.readable = change.readable && grant.present && !grant.hasTopCard && !grant.shared &&
                              !hasParamReason(grant.unsupported);
        }
    }
    if (changesLandTypes(ability)) {
        change.landTypes = true;
        change.chosenLandType = ability.param(QStringLiteral("AddType")).contains(QLatin1String("Chosen"));
        TypeGrant grant = TypeGrant::parse(ability, svars);
        if (grant.present && TypeGrant::removesLandTypesOf(ability)) {
            settle(grant.unsupported, RefusalReason::param(QStringLiteral("Continuous"),
                                                           QStringLiteral("RemoveLandTypes"))); // the server applies it
        }
        // The type walk applied the line when it is supported and holds; then the final types already show it.
        change.readable = change.readable && grant.supported();
    }
    return change;
}

std::shared_ptr<const AbilityChangeSpec> AbilityChangeSpec::of(const CardFace &face, const ScriptAbility &ability)
{
    if (ability.api != QLatin1String("Continuous") || !changesAbilityFacts(face, ability)) {
        return nullptr;
    }
    return std::make_shared<const AbilityChangeSpec>(parse(face, ability));
}

} // namespace rules
