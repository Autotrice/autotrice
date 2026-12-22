// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_GOAD_STATIC_H
#define COCKATRICE_RULES_GOAD_STATIC_H

#include "card_script.h"
#include "keyword_grant.h"
#include "script_support.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QMap>
#include <QStringList>

namespace rules
{

/**
 * GOAD-STATIC: `S:Mode$ Continuous | Goad$ True` ("enchanted creature ... is goaded"). The affected creatures are
 * goaded by the static's controller for as long as the static applies; the server reads the line on every combat check
 * and stores nothing. Only `Goad$ True` is read: the other keys on the line (P/T, keywords) are their own readers'.
 */
struct GoadStatic
{
    bool present = false; ///< a Continuous static with Goad$ on the battlefield
    ValidSelector affected;
    StaticCondition condition; ///< the `Condition$` / `IsPresent$` gate; not conditional for a plain line
    QStringList unsupported;   ///< stable reasons (`static-param:...`, `valid:...`, `affected:...`)

    [[nodiscard]] bool supported() const
    {
        return present && unsupported.isEmpty();
    }

    static GoadStatic parse(const ScriptAbility &ability, const QMap<QString, QString> &svars = {})
    {
        GoadStatic result;
        if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
            !ability.has(QStringLiteral("Goad"))) {
            return result;
        }
        // A static that works on cards in another zone does not change what is on the battlefield.
        if (ability.has(QStringLiteral("AffectedZone")) &&
            ability.param(QStringLiteral("AffectedZone")).trimmed() != QLatin1String("Battlefield")) {
            return result;
        }
        result.present = true;
        if (ability.param(QStringLiteral("Goad")).trimmed() != QLatin1String("True")) {
            result.unsupported.append(QStringLiteral("static-param:Continuous.Goad"));
        }
        // Only a line hosted on the battlefield (the default) is read.
        if (ability.has(QStringLiteral("EffectZone")) &&
            ability.param(QStringLiteral("EffectZone")).trimmed() != QLatin1String("Battlefield")) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:EffectZone")));
        }
        result.condition = StaticCondition::parse(ability);
        if (result.condition.conditional) {
            result.unsupported.append(result.condition.reasons);
            if (result.condition.isSupported()) {
                result.unsupported.append(result.condition.unmeasurable(svars));
            }
        }
        const QString selector = continuousAffectedSelector(ability, result.unsupported);
        if (!selector.isEmpty()) {
            result.affected = ValidSelector::parse(selector);
            for (const QString &part : result.affected.unsupported) {
                result.unsupported.append(QStringLiteral("valid:") + part);
            }
        }
        result.unsupported.removeDuplicates();
        return result;
    }
};

} // namespace rules

#endif
