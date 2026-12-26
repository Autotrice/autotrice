// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// ChangeText (CHANGE-TEXT): the support side. The resolve side is game/effects/change_text_handler.cpp in the network
// library.
//
// Supported: the "replace one word with another" forms that name no card: `ChangeColorWord$ Choose Choose` (one
// colour word for another), `ChangeTypeWord$ ChooseBasicLandType ChooseBasicLandType` (one basic land type for
// another) and `ChangeTypeWord$ ChooseCreatureType <creature type|ChooseCreatureType>` (one creature type for a
// named one or another chosen one), on one targeted spell or permanent (`ValidTgts$ Card|Permanent`, `TgtZone$`
// limited to the stack and the battlefield), `Duration$ Permanent` (or no `Duration$`: Forge's default is
// permanent). The caster is asked for each `Choose*` word when the link resolves.
// Everything else stays manual: a fixed first word, `Defined$` subjects other than the targeted parent link, other
// durations.

#include "../defined_spec.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkChangeText(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TgtZone", "ChangeColorWord",  "ChangeTypeWord",
                                          "Duration",  "Defined", "ForbiddenNewTypes"};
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
    // A type change names the word to replace and its replacement, space-separated. The first must be a chosen word
    // (the caster picks it from the words the server knows); the second is another chosen word of the same family or
    // a fixed type ("Vampire"). The basic land types and the creature types are different lists, so one line names
    // one family.
    const QStringList typeWords = type.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const auto chosenTypeWord = [](const QString &word) {
        return word == QLatin1String("ChooseBasicLandType") || word == QLatin1String("ChooseCreatureType");
    };
    bool typeOk = false;
    if (typeWords.size() == 2 && chosenTypeWord(typeWords[0])) {
        typeOk = typeWords[0] == QLatin1String("ChooseCreatureType")
                     ? typeWords[1] == QLatin1String("ChooseCreatureType") || !chosenTypeWord(typeWords[1])
                     : typeWords[1] == QLatin1String("ChooseBasicLandType");
    }
    if (ability.has(QStringLiteral("ChangeColorWord")) == ability.has(QStringLiteral("ChangeTypeWord"))) {
        reasons.append(QStringLiteral("param:ChangeText.words"));
    } else if (ability.has(QStringLiteral("ChangeColorWord")) ? !colorOk : !typeOk) {
        reasons.append(QStringLiteral("param:ChangeText.%1")
                           .arg(ability.has(QStringLiteral("ChangeColorWord")) ? "ChangeColorWord" : "ChangeTypeWord"));
    }
    // ForbiddenNewTypes$ limits the replacement the caster picks (Artificial Evolution: not Wall). Only a chosen
    // creature type has such a pick; the server drops the named types from the offered words.
    if (ability.has(QStringLiteral("ForbiddenNewTypes"))) {
        const bool chosenCreatureReplacement = typeWords.size() == 2 &&
                                               typeWords[0] == QLatin1String("ChooseCreatureType") &&
                                               typeWords[1] == QLatin1String("ChooseCreatureType");
        bool named = !ability.param(QStringLiteral("ForbiddenNewTypes")).trimmed().isEmpty();
        if (!chosenCreatureReplacement || !named) {
            reasons.append(QStringLiteral("param:ChangeText.ForbiddenNewTypes"));
        }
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
