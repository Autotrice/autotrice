// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LOSE_ABILITIES_H
#define COCKATRICE_RULES_LOSE_ABILITIES_H

#include "card_script.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QMap>
#include <QStringList>

namespace rules
{

/**
 * LOSE-ABILITIES: `S:Mode$ Continuous | RemoveAllAbilities$ True` ("loses all abilities").
 *
 * Layer 6: removes all printed abilities (keywords, activated, triggered, static, replacement) of each
 * affected battlefield permanent, and removes granted abilities/keywords whose timestamp is not strictly
 * later than the removal's.
 *
 * Other keys allowed on the same line: `Affected$` / `AffectedDefined$`, `StaticCondition` gate keys,
 * `Secondary$`, and `AddPower$` / `AddToughness$` / `SetPower$` / `SetToughness$` (judged by PtStatic).
 * Anything else (type changes, `EffectZone$` other than Battlefield, `RemoveAllAbilities$` != `True`) leaves
 * the line unsupported with stable coverage reasons (`static-param:Continuous.RemoveAllAbilities`, ...).
 */
struct LoseAbilitiesStatic
{
    bool present = false;
    /// `AffectedZone$ Graveyard`: the line removes abilities from cards in graveyards, not from permanents.
    bool graveyard = false;
    ValidSelector affected;
    StaticCondition condition;
    QStringList unsupported;

    [[nodiscard]] bool supported() const
    {
        return present && unsupported.isEmpty();
    }

    /// The battlefield form. A line whose `AffectedZone$` names another zone is not present here.
    static LoseAbilitiesStatic parse(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});

    /// The `AffectedZone$ Graveyard` form (Yixlid Jailer): present only for exactly that zone, and only with the
    /// selector and gate keys (nothing layered beside it). Kept apart from `parse` so the battlefield readers never
    /// treat a graveyard line as removing abilities from a permanent.
    static LoseAbilitiesStatic parseGraveyard(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});
};

/// CR 208.5: parses a printed `PT:` string when a layer 7a `*/*` CDA was stripped by a removal in layer 6:
/// each `*` side becomes 0 (`*/*` -> 0/0, `1+*` -> 1, `*/3` -> 0/3). Returns false for unreadable forms.
bool parseStrippedCdaPt(const QString &pt, int &power, int &toughness);

} // namespace rules

#endif
