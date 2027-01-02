// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_MAKE_CARD_SPEC_H
#define COCKATRICE_RULES_EFFECTS_MAKE_CARD_SPEC_H

#include "../card_script.h"

#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/// Parsed form of `MakeCard` and `Draft` links, shared by make_card.cpp and make_card_handler.cpp.
struct MakeCardSpec
{
    QString defined; ///< trimmed `Defined$`, defaulting to "You" when absent
    bool hasValidTgts = false;

    bool hasName = false;
    QString name;

    bool hasDefinedName = false;
    QString definedName;

    QString zoneRaw;
    QString zone;

    QString conjure;
    QString rememberMade;

    bool hasLibraryPosition = false;
    QString libraryPosition;

    QString tapped;

    bool hasAmount = false;
    QString amountRaw;
    std::optional<int> fixedAmount;

    QString spellbook;
    bool hasRememberDrafted = false;
    QString rememberDrafted;

    static MakeCardSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const MakeCardSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_MAKE_CARD_SPEC_H
