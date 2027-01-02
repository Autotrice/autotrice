// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PUT_STICKER_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PUT_STICKER_SPEC_H

#include "../card_script.h"

#include <QLatin1String>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ PutSticker` link, shared by checkSupport() and put_sticker_handler.cpp.
struct PutStickerSpec
{
    enum class Kind
    {
        Any,
        Name,
        Art,
        Ability,
        PT,
        Invalid
    };

    bool definedIsSelf = false;
    Kind kind = Kind::Any;
    ScriptAbility::FlagState optional = ScriptAbility::FlagState::Absent;

    [[nodiscard]] bool isOptional() const
    {
        return optional == ScriptAbility::FlagState::True;
    }

    static QLatin1String kindName(Kind value);
    static PutStickerSpec parse(const ScriptAbility &link);
    static std::shared_ptr<const PutStickerSpec> cached(const ScriptAbility &link);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PUT_STICKER_SPEC_H
