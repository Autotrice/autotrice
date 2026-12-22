// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CANT_ATTACH_H
#define COCKATRICE_RULES_CANT_ATTACH_H

#include "card_script.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QStringList>

namespace rules
{

/**
 * CANTATTACH: `S:Mode$ CantAttach | ValidCard$ <attacher> | Target$ <host>`. A permanent or Aura spell ValidCard$
 * names can't become attached to a permanent Target$ names ("can't be enchanted by other Auras", "can't be
 * equipped", "can be attached only to a creature with power 3 or greater"). A missing ValidCard$ or Target$ means
 * any. Both selectors are judged from the static's source: `Self`, `Other`, `EnchantedBy` and `YouCtrl` refer to it.
 * Pure parse; the server reads the board on every attach, so nothing is stored. A param, selector or condition it
 * can't read is a reason: the static is then judged only by the parts it can read, and when those don't rule the
 * attach out the player attaches by hand. `ValidCardToTarget$` (judged only while the Aura is being cast) is one.
 */
struct CantAttachStatic
{
    bool present = false;
    ValidSelector card; ///< ValidCard$: what can't be attached
    bool hasCard = false;
    ValidSelector target; ///< Target$: what it can't be attached to
    bool hasTarget = false;
    ValidSelector cardToTarget; ///< ValidCardToTarget$ (read, never enough on its own: a reason)
    bool hasCardToTarget = false;
    StaticCondition condition; ///< IsPresent$ / CheckSVar$ gates
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    static CantAttachStatic parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
