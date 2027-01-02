// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CHANGE_TEXT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CHANGE_TEXT_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ ChangeText` / `SP$ ChangeText` link, shared by checkChangeText() and
/// change_text_handler.cpp.
struct ChangeTextSpec
{
    bool hasValidTgts = false;
    bool hasDefined = false;
    DefinedSpec defined;
    bool isParentTarget = false;

    bool hasChangeColorWord = false;
    QString changeColorWordRaw;
    QString changeColorWord;
    bool colorWordOk = false;

    bool hasChangeTypeWord = false;
    QString changeTypeWord;
    QStringList typeWords;
    bool typeWordOk = false;
    bool isCreatureType = false;

    bool hasForbiddenNewTypes = false;
    QString forbiddenNewTypesRaw;
    QStringList forbiddenNewTypes;

    QString duration;
    bool validDuration = true;

    bool hasTgtZone = false;
    bool validTgtZone = true;

    [[nodiscard]] QStringList scriptWords() const
    {
        return (hasChangeColorWord ? changeColorWordRaw : changeTypeWord).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    }

    static ChangeTextSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const ChangeTextSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CHANGE_TEXT_SPEC_H
