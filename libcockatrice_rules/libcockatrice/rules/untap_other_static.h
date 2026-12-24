// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_UNTAP_OTHER_STATIC_H
#define COCKATRICE_RULES_UNTAP_OTHER_STATIC_H

#include "card_script.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QStringList>

namespace rules
{

/**
 * `S:Mode$ UntapOtherPlayer | ValidCard$ <selector> [| ValidPlayer$ Opponent] [| IsPresent$ <condition>]`: "untap
 * <those permanents> during each other player's untap step". The selector is judged from the source controller's side
 * (`YouCtrl`). Without `ValidPlayer$` it runs in every other player's untap step; `ValidPlayer$ Opponent` only in an
 * opponent's. A `StaticCondition` gate is judged on the board during that untap step (Quest for Renewal's
 * `IsPresent$ Card.Self+counters_GE4_QUEST`).
 *
 * A source in the command zone, an unread gate, or a selector the server can't read keeps the line unsupported.
 */
struct UntapOtherStatic
{
    bool present = false; ///< a Mode$ UntapOtherPlayer line
    ValidSelector valid;
    bool opponentOnly = false;
    StaticCondition condition; ///< the `IsPresent$` / `CheckSVar$` gate; not conditional when none
    QStringList reasons; ///< stable reasons (`param:...`, `valid:...`, `zone:...`)

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    static UntapOtherStatic parse(const ScriptAbility &ability);
};

/// The hidden keyword a `Continuous` static uses to hold a permanent through its controller's next untap step
/// (Exhaustion, Imaginary Threats, Icebreaker Kraken), with or without Forge's `HIDDEN ` prefix.
[[nodiscard]] bool isNoUntapHiddenKeyword(const QString &keyword);

/**
 * `S:Mode$ Continuous | AffectedZone$ Battlefield | Affected$ <selector> | AddHiddenKeyword$ This card doesn't untap
 * during your next untap step.` (or `DontUntap$ True`): the affected permanents skip their controller's next untap
 * step. The server holds them for that step (Server_Game::holdUntapRestricted), then releases them, so the hold
 * lasts exactly one untap step and expires with the Effect's duration like every other static.
 *
 * The selector is judged by the line's holder (an Effect remembers the player it targeted, so
 * `Creature.RememberedPlayerCtrl` is the remembered player's creatures). A `CheckSVar$` / `IsPresent$` gate
 * StaticCondition reads is accepted; a non-battlefield AffectedZone, an unreadable selector or gate keeps the line
 * unsupported with a stable reason.
 */
struct UntapHoldStatic
{
    bool present = false; ///< a Continuous line holding permanents through the untap step
    ValidSelector affected;
    StaticCondition condition; ///< the `CheckSVar$` / `IsPresent$` gate; not conditional for a plain hold
    QStringList reasons;       ///< stable reasons (`zone:...`, `valid:...`, `param:...`, `keyword:...`)

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    static UntapHoldStatic parse(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});
};

} // namespace rules

#endif
