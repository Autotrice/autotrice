// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PROTECTION_ALL_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PROTECTION_ALL_SPEC_H

#include "../card_script.h"
#include "../target_spec.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ ProtectionAll` / `SP$ ProtectionAll` link, shared by checkProtectionAll()
/// and protection_all_handler.cpp.
struct ProtectionAllSpec
{
    enum class GainsKind
    {
        Invalid,
        Everything,
        Choice,
        ChosenColor,
        TargetedCardColor,
        Fixed,
    };

    bool hasValidCards = false;
    QString validCards; ///< kept untrimmed to match protection_all_handler.cpp

    bool hasValidPlayers = false;
    QString validPlayers;
    bool validPlayersSupported = false;

    bool hasValidTgts = false;
    TargetSpec validTgts;

    QString gainsRaw;
    GainsKind gainsKind = GainsKind::Invalid;
    QStringList fixedColors;

    QString choices;
    bool choicesAnyColor = false;

    static ProtectionAllSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const ProtectionAllSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PROTECTION_ALL_SPEC_H
