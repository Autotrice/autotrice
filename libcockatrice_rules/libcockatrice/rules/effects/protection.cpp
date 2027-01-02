// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Protection (gain protection from a colour until end of turn): the support side. The resolve side is
// game/effects/protection_handler.cpp in the network library.

#include "../chain_reads.h"
#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../protection_choices.h"
#include "../rules_primitives.h"
#include "../target_spec.h"
#include "effect_spec_cache.h"
#include "protection_effect_spec.h"

namespace rules
{

namespace
{

const QStringList &kColors = wubrgLowerNames();
// Forge's CardType choice: every card type a card can have.
const QStringList kCardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                "Kindred",  "Land",   "Planeswalker", "Sorcery"};

} // namespace

ProtectionEffectSpec ProtectionEffectSpec::parse(const ScriptAbility &ability)
{
    ProtectionEffectSpec spec;
    spec.hasDuration = ability.has(QStringLiteral("Duration"));
    spec.duration = ability.param(QStringLiteral("Duration")).trimmed();
    spec.isPermanent = spec.duration == QLatin1String("Permanent");

    spec.hasChoser = ability.has(QStringLiteral("Choser"));
    spec.choser = ability.param(QStringLiteral("Choser")).trimmed();
    spec.choserIsController = spec.choser == QLatin1String("Controller");

    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    }

    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    spec.definedRaw = ability.param(QStringLiteral("Defined")).trimmed();
    if (spec.hasDefined) {
        spec.defined = DefinedSpec::parse(spec.definedRaw);
    }

    spec.gainsRaw = ability.param(QStringLiteral("Gains")).trimmed();
    spec.choicesRaw = ability.param(QStringLiteral("Choices"));
    if (spec.gainsRaw == QLatin1String("Choice")) {
        spec.gainsKind = GainsKind::Choice;
        spec.choicesValid = parseProtectionChoices(spec.choicesRaw, spec.parsedChoices);
    } else if (spec.gainsRaw == QLatin1String("ChosenColor")) {
        spec.gainsKind = GainsKind::ChosenColor;
    } else if (spec.gainsRaw.startsWith(QLatin1String("Defined "))) {
        spec.gainsKind = GainsKind::Defined;
        spec.gainsDefined = DefinedSpec::parse(spec.gainsRaw.mid(int(spec.gainsRaw.indexOf(QLatin1Char(' '))) + 1));
    } else {
        bool ok = !spec.gainsRaw.isEmpty();
        spec.fixedQualities = splitTrimmed(spec.gainsRaw, QLatin1Char(','), Qt::KeepEmptyParts);
        for (const QString &quality : spec.fixedQualities) {
            ok = ok &&
                 (kColors.contains(quality) || kCardTypes.contains(quality) || quality == QLatin1String("colorless"));
        }
        spec.gainsKind = ok ? GainsKind::Fixed : GainsKind::Invalid;
    }
    return spec;
}

std::shared_ptr<const ProtectionEffectSpec> ProtectionEffectSpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<ProtectionEffectSpec>(ability, ProtectionEffectSpec::parse);
}

namespace
{

/// `Gains$ Choice` with `Choices$ AnyColor`, or fixed colours (`Gains$ red`, `Gains$ black,red`), on the ability's own
/// permanent or each targeted permanent. Choices$ may also name colorless or card types (see
/// parseProtectionChoices). `Gains$ Defined TriggeredCard` protects from each colour of the card the trigger is about,
/// with `Duration$ Permanent` keeping the buff until the permanent leaves the battlefield; other durations and defined
/// values stay manual.
QStringList checkProtection(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Gains",
                                          "Choices",   "Defined",   "Choser",    "Duration"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen, svars);
    const std::shared_ptr<const ProtectionEffectSpec> spec = ProtectionEffectSpec::cached(ability);
    // The buff is until end of turn unless the duration is Permanent (the same value the other handlers read).
    if (spec->hasDuration && !spec->isPermanent) {
        reasons.append(QStringLiteral("param:Protection.Duration"));
    }
    // `Choser$ Controller` asks the protected permanent's controller for the colour.
    if (spec->hasChoser && !spec->choserIsController) {
        reasons.append(QStringLiteral("param:Protection.Choser"));
    }
    if (spec->hasValidTgts) {
        if (spec->hasDefined) {
            reasons.append(QStringLiteral("targets:Protection.defined"));
        } else if (spec->validTgts.players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (spec->hasDefined && spec->definedRaw != QLatin1String("Self")) {
        // No arrow of its own: the source is the only subject the family can vouch for. `Defined$ Targeted`
        // names the target an earlier link took; the chain settles that reason once it has one.
        reasons.append(QStringLiteral("defined:Protection"));
    }
    if (spec->gainsKind == ProtectionEffectSpec::GainsKind::Choice) {
        if (!spec->choicesValid) {
            reasons.append(QStringLiteral("param:Protection.Choices"));
        }
    } else if (spec->gainsKind == ProtectionEffectSpec::GainsKind::ChosenColor) {
        // The colour chosen for the ability's source (Floating Shield, an activated ability of a permanent): the
        // handler reads it from the stack token, which keeps the source's choice even when the cost sacrifices it.
        // A spell ability has no such colour unless an earlier ChooseColor link of the same chain chose one, which
        // checkChain knows and this link check does not: it keeps the reason and the chain drops it there.
        if (ability.kind != QLatin1String("AB")) {
            reasons.append(QStringLiteral("param:Protection.Gains"));
        }
    } else if (spec->gainsKind == ProtectionEffectSpec::GainsKind::Defined) {
        // The triggered card of the event: the handler reads its colours (Opal Titan).
        if (spec->gainsDefined.kind != DefinedSpec::Triggered) {
            reasons.append(QStringLiteral("param:Protection.Gains"));
        }
    } else if (spec->gainsKind == ProtectionEffectSpec::GainsKind::Invalid) {
        reasons.append(QStringLiteral("param:Protection.Gains"));
    }
    return reasons;
}

} // namespace

bool parseProtectionChoices(const QString &list, QList<ProtectionChoice> &out)
{
    out.clear();
    auto add = [&out](const QString &key, const QString &label, const QString &keyword) {
        for (const ProtectionChoice &have : out) {
            if (have.key == key) {
                return;
            }
        }
        out.append({key, label, keyword});
    };
    auto addType = [&add](const QString &type) { add(type, type, QStringLiteral("Protection:%1").arg(type)); };
    for (const QString &raw : list.split(QLatin1Char(','))) {
        const QString word = raw.trimmed();
        if (word.compare(QLatin1String("AnyColor"), Qt::CaseInsensitive) == 0) {
            for (const QString &color : kColors) {
                const QString name = color.at(0).toUpper() + color.mid(1);
                add(color, name, QStringLiteral("Protection:Card.%1").arg(name));
            }
        } else if (word.compare(QLatin1String("colorless"), Qt::CaseInsensitive) == 0) {
            add(QStringLiteral("colorless"), QStringLiteral("Colorless"), QStringLiteral("Protection:Card.Colorless"));
        } else if (word.compare(QLatin1String("CardType"), Qt::CaseInsensitive) == 0) {
            for (const QString &type : kCardTypes) {
                addType(type);
            }
        } else {
            bool found = false;
            for (const QString &type : kCardTypes) {
                if (word.compare(type, Qt::CaseInsensitive) == 0) {
                    addType(type);
                    found = true;
                    break;
                }
            }
            if (!found) {
                out.clear();
                return false;
            }
        }
    }
    return !out.isEmpty();
}

namespace
{
/// Protection of an earlier link's target.
bool protectionAnswers(const CheckContext &context, const RefusalReason &reason)
{
    const ScriptAbility &ability = context.ability;
    // `Protection | Defined$ Targeted` with no ValidTgts$ protects the permanent an
    // earlier targeted link chose (the handler refuses a player or a card that has left, per resolve).
    return reason == RefusalReason::defined({}, QStringLiteral("Protection")) && context.hasTarget &&
           !ability.has(QStringLiteral("ValidTgts")) &&
           ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Targeted");
}
} // namespace

void registerProtectionChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = inContext(listCheck(checkProtection), {}, protectionAnswers);
    check.changesBoard = true;
    registry.add(QStringLiteral("Protection"), check);
}

} // namespace rules
