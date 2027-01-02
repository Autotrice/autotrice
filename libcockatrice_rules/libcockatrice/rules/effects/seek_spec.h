// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_SEEK_SPEC_H
#define COCKATRICE_RULES_EFFECTS_SEEK_SPEC_H

#include "../card_script.h"

#include <QMap>
#include <QString>
#include <QStringList>
#include <memory>
#include <optional>

namespace rules
{

/// Parsed form of a `DB$ Seek` / `SP$ Seek` link, shared by checkSeek() and seek_handler.cpp.
struct SeekSpec
{
    bool hasValidTgts = false;

    QString defined;    ///< trimmed `Defined$`, defaulting to "You" when absent
    QString definedRaw; ///< trimmed `Defined$`, empty when absent

    bool hasDefinedCards = false;
    int definedCardsTopN = 0;

    bool hasNum = false;
    QString numRaw;
    std::optional<int> fixedNum;
    bool numSupported = true;

    bool hasType = false;
    QString typeOrCard; ///< `Type$`, defaulting to "Card" when absent

    bool hasTypes = false;
    QString typesRaw;
    QStringList typesList;

    bool rememberFound = false;

    static SeekSpec parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const SeekSpec> cached(const ScriptAbility &ability,
                                                  const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_SEEK_SPEC_H
