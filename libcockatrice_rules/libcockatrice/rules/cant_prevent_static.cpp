// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "cant_prevent_static.h"

#include "effects/effect_static.h"
#include "link_condition.h"
#include "script_support.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{

/// Whether the SVar @p value is an ability that deals damage. A prevention line stops damage, and
/// `DamageResolve` only resolves the damage map the earlier links already dealt, so neither deals any.
bool dealsDamage(const QString &value)
{
    const ScriptAbility line = ScriptAbility::parse(value);
    return line.isValid() && line.kind != QLatin1String("Mode") && line.kind != QLatin1String("Event") &&
           line.api != QLatin1String("PreventDamage") && line.api != QLatin1String("DamageResolve") &&
           (line.api.contains(QLatin1String("Damage")) || line.api == QLatin1String("Fight"));
}

/// Whether the SVar @p name, or anything it names, deals damage.
bool leadsToDamage(const QString &name, const QMap<QString, QString> &svars, QSet<QString> &seen)
{
    if (seen.contains(name) || !svars.contains(name)) {
        return false;
    }
    seen.insert(name);
    const QString value = svars.value(name);
    if (dealsDamage(value)) {
        return true;
    }
    static const QRegularExpression separator(QStringLiteral("[^A-Za-z0-9_]+"));
    const QStringList words = value.split(separator, Qt::SkipEmptyParts);
    return std::any_of(words.begin(), words.end(),
                       [&](const QString &word) { return leadsToDamage(word, svars, seen); });
}

} // namespace

CantPreventStatic CantPreventStatic::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    CantPreventStatic out;
    out.present = ability.api == QLatin1String("CantPreventDamage");
    if (!out.present) {
        return out;
    }
    static const QSet<QString> known = {"Mode",        "Description", "Secondary", "IsCombat",
                                        "ValidSource", "EffectZone",  "Affected"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!known.contains(key) && !StaticCondition::isGateKey(key)) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }
    if (ability.has(QStringLiteral("Affected"))) {
        const QString affected = ability.param(QStringLiteral("Affected")).trimmed();
        if (affected == QLatin1String("Creature.IsRemembered") || affected == QLatin1String("Card.IsRemembered")) {
            out.affectedRemembered = true;
        } else {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Affected")));
        }
    }
    // S5a: `EffectZone$ Stack` is a spell's own line (Banefire, Demonfire): it works while the card is on the stack.
    const QString effectZone = ability.param(QStringLiteral("EffectZone")).trimmed();
    if (!effectZone.isEmpty()) {
        if (effectZone == QLatin1String("Stack")) {
            out.stackOnly = true;
        } else {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:EffectZone")));
        }
    }
    // S5a: `CheckSVar$` with `SVarCompare$` gates the line ("if X is 5 or more"). Measured when the damage is dealt.
    out.condition = StaticCondition::parseParams(ability);
    if (out.condition.conditional) {
        if (!out.condition.isSupported()) {
            out.reasons.append(out.condition.reasons);
        } else if (svars && !out.condition.unmeasurable(*svars).isEmpty()) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:CheckSVar")));
        }
    }
    if (ability.has(QStringLiteral("IsCombat"))) {
        out.combatOnly = ability.param(QStringLiteral("IsCombat")).trimmed() == QLatin1String("True");
        if (!out.combatOnly) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:IsCombat")));
        }
    }
    if (ability.has(QStringLiteral("ValidSource"))) {
        const QString who = ability.param(QStringLiteral("ValidSource")).trimmed();
        if (who == QLatin1String("Card.Self") || (who == QLatin1String("Spell.Self") && out.stackOnly)) {
            out.source = Self;
        } else if (who == QLatin1String("Creature.YouCtrl") && out.combatOnly) {
            out.source = YourCreatures;
        } else {
            out.reasons.append(QStringLiteral("source:") + who);
        }
    }
    return out;
}

QStringList
cantPreventEffectReasons(const CantPreventStatic &spec, const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    QStringList reasons = spec.reasons;
    if (spec.stackOnly) {
        reasons.append(
            QStringLiteral("param:CantPreventDamage.EffectZone")); // an Effect's source card is not on the stack
    }
    if (spec.source == CantPreventStatic::Self) {
        reasons.append(QStringLiteral("source:Card.Self")); // the Effect itself, which deals no damage
    }
    if (spec.combatOnly) {
        return reasons; // the spell's own damage is never combat damage
    }
    bool unread = false;
    // A mode, a trigger or an ability: the damage it deals after the Effect in the same resolve is read by the
    // resolver (effectStopsAllPrevention) when it is this link's own sub-ability chain; any other damage line on the
    // face may resolve with it and isn't known here. An Effect that only covers remembered cards deals none.
    const bool special = link.kind != QLatin1String("SP");
    {
        // A condition the resolver measures itself (LinkGate) isn't in the link any more: preventionStopper()'s caller
        // measures it for the spell's own damage.
        const bool conditional = std::any_of(link.params.begin(), link.params.end(), [](const auto &param) {
            return param.first.startsWith(QLatin1String("Condition")) ||
                   param.first.startsWith(QLatin1String("Unless")) || param.first == QLatin1String("Optional");
        });
        QSet<QString> links;
        QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        while (!unread && svars.contains(next) && !links.contains(next)) {
            links.insert(next);
            const ScriptAbility line = ScriptAbility::parse(svars.value(next));
            if (dealsDamage(svars.value(next))) {
                const bool bySpell =
                    (line.api == QLatin1String("DealDamage") || line.api == QLatin1String("DamageAll")) &&
                    !line.has(QStringLiteral("DamageSource"));
                unread = !bySpell || conditional || (special && spec.affectedRemembered);
            }
            static const QRegularExpression separator(QStringLiteral("[^A-Za-z0-9_]+"));
            for (const auto &[key, value] : line.params) {
                if (key == QLatin1String("SubAbility")) {
                    continue;
                }
                for (const QString &word : value.split(separator, Qt::SkipEmptyParts)) {
                    QSet<QString> seen;
                    unread = unread || leadsToDamage(word, svars, seen);
                }
            }
            next = line.param(QStringLiteral("SubAbility")).trimmed();
        }
        if (special) {
            // Damage on the face outside this link's chain.
            for (auto it = svars.begin(); !unread && it != svars.end(); ++it) {
                unread = !links.contains(it.key()) && dealsDamage(it.value());
            }
        }
    }
    if (unread) {
        reasons.append(QStringLiteral("damage-in-same-resolve"));
    }
    return reasons;
}

const ScriptAbility *preventionStopper(const CardFace &face)
{
    for (const ScriptAbility &ability : face.abilities) {
        if (ability.kind != QLatin1String("SP")) {
            continue;
        }
        // A face with several spell abilities is never resolved by the server, so the first one decides.
        if (ability.api != QLatin1String("Effect")) {
            return nullptr;
        }
        const EffectStaticSpec effect = EffectStaticSpec::parse(LinkGate::without(ability), face.svars);
        const bool stops =
            effect.reasons.isEmpty() &&
            std::any_of(effect.abilities.begin(), effect.abilities.end(), [&](const ScriptAbility &line) {
                const CantPreventStatic spec = CantPreventStatic::parse(line, &face.svars);
                return spec.supported() && spec.source == CantPreventStatic::Any && !spec.combatOnly &&
                       !spec.affectedRemembered;
            });
        return stops ? &ability : nullptr;
    }
    return nullptr;
}

bool effectStopsAllPrevention(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    const EffectStaticSpec effect = EffectStaticSpec::parse(LinkGate::without(link), svars);
    return effect.reasons.isEmpty() &&
           std::any_of(effect.abilities.begin(), effect.abilities.end(), [&](const ScriptAbility &line) {
               const CantPreventStatic spec = CantPreventStatic::parse(line, &svars);
               return spec.supported() && spec.source == CantPreventStatic::Any && !spec.combatOnly &&
                      !spec.affectedRemembered && !spec.stackOnly && !spec.condition.conditional;
           });
}

bool charmModeStopsPrevention(const CardFace &face, const QStringList *chosen)
{
    for (const ScriptAbility &ability : face.abilities) {
        if (ability.kind != QLatin1String("SP")) {
            continue;
        }
        if (ability.api != QLatin1String("Charm")) {
            return false;
        }
        QStringList modes = ability.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        if (chosen) {
            modes = *chosen;
        }
        return std::any_of(modes.begin(), modes.end(), [&](const QString &name) {
            const QString key = name.trimmed();
            if (!face.svars.contains(key)) {
                return false;
            }
            const ScriptAbility mode = ScriptAbility::parse(face.svars.value(key));
            return mode.isValid() && mode.api == QLatin1String("Effect") && effectStopsAllPrevention(mode, face.svars);
        });
    }
    return false;
}

} // namespace rules
