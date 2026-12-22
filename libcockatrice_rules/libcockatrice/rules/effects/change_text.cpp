// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// ChangeText (CHANGE-TEXT): the support side. The resolve side is game/effects/change_text_handler.cpp in the network
// library.
//
// Supported: the two "replace one word with another" forms that name no card: `ChangeColorWord$ Choose Choose` (one
// colour word for another) and `ChangeTypeWord$ ChooseBasicLandType ChooseBasicLandType` (one basic land type for
// another), on one targeted spell or permanent (`ValidTgts$ Card|Permanent`, `TgtZone$` limited to the stack and the
// battlefield), `Duration$ Permanent` (or no `Duration$`: Forge's default is permanent). The caster is asked for both
// words when the link resolves.
// Everything else stays manual: creature types (`ChooseCreatureType`), fixed words, `Defined$` subjects other than
// the targeted parent link, other durations.

#include "../defined_spec.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkChangeText(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts",      "TgtZone",  "ChangeColorWord",
                                          "ChangeTypeWord", "Duration", "Defined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    // A ChangeText reached from a parent link reads that link's target (`Defined$ ParentTarget`); its own
    // ValidTgts$ names one directly. chain checks whether a parent target exists.
    const DefinedSpec defined = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
    const bool parentTarget =
        ability.has(QStringLiteral("Defined")) && defined.kind == DefinedSpec::Targeted && defined.usesParentTarget();
    if (!ability.has(QStringLiteral("ValidTgts")) && !parentTarget) {
        reasons.append(QStringLiteral("targets:ChangeText"));
    }
    const QString color = ability.param(QStringLiteral("ChangeColorWord")).trimmed();
    const QString type = ability.param(QStringLiteral("ChangeTypeWord")).trimmed();
    const bool colorOk = color == QLatin1String("Choose Choose");
    const bool typeOk = type == QLatin1String("ChooseBasicLandType ChooseBasicLandType");
    if (ability.has(QStringLiteral("ChangeColorWord")) == ability.has(QStringLiteral("ChangeTypeWord"))) {
        reasons.append(QStringLiteral("param:ChangeText.words"));
    } else if (ability.has(QStringLiteral("ChangeColorWord")) ? !colorOk : !typeOk) {
        reasons.append(QStringLiteral("param:ChangeText.%1")
                           .arg(ability.has(QStringLiteral("ChangeColorWord")) ? "ChangeColorWord" : "ChangeTypeWord"));
    }
    // Duration$ Permanent is the only span the server keeps: the text change is an annotation on the card, kept as
    // long as the object stays where it is, and nothing reverts it at end of turn. An absent Duration is Forge's
    // default, Permanent (Crystal Spray, Trait Doctoring, Whim of Volrath name none).
    const QString duration = ability.param(QStringLiteral("Duration")).trimmed();
    if (!duration.isEmpty() && duration != QLatin1String("Permanent")) {
        reasons.append(QStringLiteral("param:ChangeText.Duration"));
    }
    if (ability.has(QStringLiteral("TgtZone"))) {
        for (const QString &zone : ability.param(QStringLiteral("TgtZone")).split(QLatin1Char(','))) {
            const QString z = zone.trimmed();
            if (z != QLatin1String("Stack") && z != QLatin1String("Battlefield")) {
                reasons.append(QStringLiteral("param:ChangeText.TgtZone"));
                break;
            }
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerChangeTextChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkChangeText(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkChangeText;
    check.changesBoard = true;
    registry.add(QStringLiteral("ChangeText"), check);
}

} // namespace rules
