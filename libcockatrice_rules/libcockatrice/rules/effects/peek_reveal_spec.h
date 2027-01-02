// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PEEK_REVEAL_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PEEK_REVEAL_SPEC_H

#include "../card_script.h"
#include "../count_expr.h"
#include "../player_spec.h"
#include "../target_spec.h"
#include "../valid_selector.h"

#include <QMap>
#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/// Parsed form of a `DB$ PeekAndReveal` / `SP$ PeekAndReveal` link, shared by
/// checkPeekAndReveal() and peek_reveal_handler.cpp.
struct PeekRevealSpec
{
    bool hasPeekAmount = false;
    QString peekAmountRaw;
    std::optional<int> fixedPeekAmount;
    std::optional<CountExpr> peekAmountExpr;
    bool peekAmountComputedOk = false;

    bool hasDefined = false;
    QString defined;      ///< trimmed `Defined$`, empty when absent
    QString definedOrYou; ///< `Defined$` trimmed, defaulting to "You" when absent
    PlayerSpec definedPlayer;

    bool hasValidTgts = false;
    QString validTgtsRaw;
    TargetSpec validTgts;

    bool hasNoPeek = false;
    QString noPeekRaw;
    bool noPeekFlag = false;

    bool hasNoReveal = false;
    QString noRevealRaw;
    bool noRevealFlag = false;

    bool hasRememberPeeked = false;
    QString rememberPeekedRaw;
    bool rememberPeekedFlag = false;

    bool hasRememberRevealed = false;
    QString rememberRevealedRaw;
    bool rememberRevealedFlag = false;

    bool hasRevealOptional = false;
    QString revealOptionalRaw;
    bool revealOptionalFlag = false;

    bool hasImprintRevealed = false;
    QString imprintRevealedRaw;
    bool imprintRevealedFlag = false;

    bool hasRevealValid = false;
    QString revealValidRaw;
    ValidSelector revealValidSelector;

    static PeekRevealSpec parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const PeekRevealSpec> cached(const ScriptAbility &ability,
                                                        const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PEEK_REVEAL_SPEC_H
