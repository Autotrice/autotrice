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

namespace rules
{

namespace
{

const QStringList &kColors = wubrgLowerNames();
// Forge's CardType choice: every card type a card can have.
const QStringList kCardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                "Kindred",  "Land",   "Planeswalker", "Sorcery"};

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
    // The buff is until end of turn unless the duration is Permanent (the same value the other handlers read).
    if (ability.has(QStringLiteral("Duration")) &&
        ability.param(QStringLiteral("Duration")).trimmed() != QLatin1String("Permanent")) {
        reasons.append(QStringLiteral("param:Protection.Duration"));
    }
    // CHOOSER-PLAYER-PARAMS-A: `Choser$ Controller` asks the protected permanent's controller for the colour.
    if (ability.has(QStringLiteral("Choser")) &&
        ability.param(QStringLiteral("Choser")).trimmed() != QLatin1String("Controller")) {
        reasons.append(QStringLiteral("param:Protection.Choser"));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        if (ability.has(QStringLiteral("Defined"))) {
            reasons.append(QStringLiteral("targets:Protection.defined"));
        } else if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (ability.has(QStringLiteral("Defined")) &&
               ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self")) {
        // No arrow of its own: the source is the only subject the family can vouch for. `Defined$ Targeted`
        // names the target an earlier link took; the chain settles that reason once it has one.
        reasons.append(QStringLiteral("defined:Protection"));
    }
    const QString gains = ability.param(QStringLiteral("Gains")).trimmed();
    if (gains == QLatin1String("Choice")) {
        QList<ProtectionChoice> options;
        if (!parseProtectionChoices(ability.param(QStringLiteral("Choices")), options)) {
            reasons.append(QStringLiteral("param:Protection.Choices"));
        }
    } else if (gains == QLatin1String("ChosenColor")) {
        // The colour chosen for the ability's source (Floating Shield, an activated ability of a permanent): the
        // handler reads it from the stack token, which keeps the source's choice even when the cost sacrifices it.
        // A spell ability has no such colour unless an earlier ChooseColor link of the same chain chose one, which
        // checkChain knows and this link check does not: it keeps the reason and the chain drops it there.
        if (ability.kind != QLatin1String("AB")) {
            reasons.append(QStringLiteral("param:Protection.Gains"));
        }
    } else if (gains.startsWith(QLatin1String("Defined "))) {
        // The triggered card of the event: the handler reads its colours (Opal Titan).
        const DefinedSpec spec = DefinedSpec::parse(gains.mid(int(gains.indexOf(QLatin1Char(' '))) + 1));
        if (spec.kind != DefinedSpec::Triggered) {
            reasons.append(QStringLiteral("param:Protection.Gains"));
        }
    } else {
        // Fixed qualities: a colour, a card type (`Gains$ Artifact`) or colorless. The handler turns each into
        // `Protection:Card.<Quality>`, which the keyword reader matches like any other protection selector.
        bool ok = !gains.isEmpty();
        for (const QString &part : gains.split(QLatin1Char(','))) {
            const QString quality = part.trimmed();
            ok = ok &&
                 (kColors.contains(quality) || kCardTypes.contains(quality) || quality == QLatin1String("colorless"));
        }
        if (!ok) {
            reasons.append(QStringLiteral("param:Protection.Gains"));
        }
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
void protectionInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    // PROTECTION-PARENT-TARGET: `Protection | Defined$ Targeted` with no ValidTgts$ protects the permanent an
    // earlier targeted link chose (the handler refuses a player or a card that has left, per resolve).
    if (context.hasTarget && !ability.has(QStringLiteral("ValidTgts")) &&
        ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Targeted")) {
        out.settle(RefusalReason::defined({}, QStringLiteral("Protection")));
    }
}
} // namespace

void registerProtectionChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = inContext(listCheck(checkProtection), protectionInContext);
    check.changesBoard = true;
    registry.add(QStringLiteral("Protection"), check);
}

} // namespace rules
