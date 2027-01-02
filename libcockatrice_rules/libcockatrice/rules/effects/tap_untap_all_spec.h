// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_TAP_UNTAP_ALL_SPEC_H
#define COCKATRICE_RULES_EFFECTS_TAP_UNTAP_ALL_SPEC_H

#include "../card_script.h"
#include "../target_spec.h"
#include "../valid_selector.h"

#include <QMap>
#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ TapAll` / `UntapAll` / `TapOrUntapAll` / `TaporUntapAll` link,
/// shared by checkSupport() and tap_untap_all_handler.cpp.
struct TapUntapAllSpec
{
    enum class Kind
    {
        TapAll,
        UntapAll,
        TapOrUntapAll
    };

    Kind kind = Kind::TapAll;
    bool hasValidCards = false;
    QString validCardsRaw;
    ValidSelector validCards;
    bool hasValidTgts = false;
    TargetSpec validTgts;
    bool hasDefined = false;
    QString defined; ///< trimmed Defined$ player selector (read by the server handler when present)
    ScriptAbility::FlagState controllerUntaps = ScriptAbility::FlagState::Absent;
    ScriptAbility::FlagState tapperController = ScriptAbility::FlagState::Absent;
    ScriptAbility::FlagState rememberTapped = ScriptAbility::FlagState::Absent;
    ScriptAbility::FlagState rememberUntapped = ScriptAbility::FlagState::Absent;

    [[nodiscard]] bool isTapOrUntapAll() const
    {
        return kind == Kind::TapOrUntapAll;
    }

    static TapUntapAllSpec
    parse(const ScriptAbility &link, const QMap<QString, QString> *svars = nullptr, bool allowCombatRefs = false);
    static std::shared_ptr<const TapUntapAllSpec>
    cached(const ScriptAbility &link, const QMap<QString, QString> *svars = nullptr, bool allowCombatRefs = false);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_TAP_UNTAP_ALL_SPEC_H
