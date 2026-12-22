// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CANT_REGENERATE_H
#define COCKATRICE_RULES_CANT_REGENERATE_H

#include "card_script.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QStringList>

namespace rules
{

/**
 * `S:Mode$ CantRegenerate | ValidCard$ <selector>`: permanents ValidCard$ names (judged from the static's source:
 * `Self`, `Other`, `YouCtrl`, ...) can't be regenerated while the static applies, so a regeneration shield on them
 * is not used and they are destroyed. A missing ValidCard$ means any permanent. Pure parse; the server reads the
 * board each time a regeneration shield would be used. A param, zone, selector or condition it can't read is a
 * reason, and the card stays manual.
 */
struct CantRegenerateStatic
{
    bool present = false;
    ValidSelector card; ///< ValidCard$: what can't be regenerated
    bool hasCard = false;
    StaticCondition condition; ///< IsPresent$ / CheckSVar$ gates
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    static CantRegenerateStatic parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
