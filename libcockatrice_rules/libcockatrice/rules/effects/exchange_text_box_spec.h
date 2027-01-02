// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EXCHANGE_TEXT_BOX_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EXCHANGE_TEXT_BOX_SPEC_H

#include "../card_script.h"

#include <memory>

namespace rules
{

/// Parsed form of a `DB$ ExchangeTextBox` link, shared by checkSupport() and exchange_text_box_handler.cpp.
struct ExchangeTextBoxSpec
{
    enum class Duration
    {
        BothStay,
        AsLongAsInPlay,
        Invalid
    };

    bool hasDefined = false;
    bool targetsTwoCreatures = false;
    bool validCount = false;
    Duration duration = Duration::BothStay;

    static ExchangeTextBoxSpec parse(const ScriptAbility &link);
    static std::shared_ptr<const ExchangeTextBoxSpec> cached(const ScriptAbility &link);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EXCHANGE_TEXT_BOX_SPEC_H
