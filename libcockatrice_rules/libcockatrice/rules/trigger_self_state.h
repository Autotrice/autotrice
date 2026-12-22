// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRIGGER_SELF_STATE_H
#define COCKATRICE_RULES_TRIGGER_SELF_STATE_H

// TRIGGER-VALID-SADDLE: the two `ValidCard$` terms that read a card's own history rather than its characteristics,
// `IsSaddled` (CR 702.171, the Mount was saddled this turn) and `wasCastByYou` (the permanent was cast, not put onto
// the battlefield). They live in trigger code, not in ValidSelector: TriggerSelfState::strip() lifts them out of a
// single-alternative selector ("Card.Self+IsSaddled" becomes "Card.Self") and matches() judges them against the
// synthetic markers the server adds to CardFacts::keywords (serverrules::factsOf).

#include "valid_selector.h"

#include <QString>
#include <QStringList>

namespace rules
{

struct TriggerSelfState
{
    /// Markers in CardFacts::keywords. They start with '#', which no printed keyword does.
    static QString saddledMarker()
    {
        return QStringLiteral("#Saddled");
    }
    static QString castMarker()
    {
        return QStringLiteral("#WasCast");
    }

    bool saddled = false;   ///< `IsSaddled`
    bool castByYou = false; ///< `wasCastByYou`

    [[nodiscard]] bool any() const
    {
        return saddled || castByYou;
    }

    /// Removes `IsSaddled` and `wasCastByYou` from @p valid when it is one alternative (no comma), records them and
    /// returns the selector text left. Any other shape is returned unchanged, so it is judged (or refused) by
    /// ValidSelector as before.
    static QString strip(const QString &valid, TriggerSelfState &out)
    {
        out = {};
        const QString text = valid.trimmed();
        if (text.contains(QLatin1Char(','))) {
            return valid;
        }
        const qsizetype dot = text.indexOf(QLatin1Char('.'));
        const QString head = dot < 0 ? text : text.left(dot);
        QStringList kept;
        bool stripped = false;
        for (const QString &prop :
             (dot < 0 ? QString() : text.mid(dot + 1)).split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
            if (prop == QLatin1String("IsSaddled")) {
                out.saddled = stripped = true;
            } else if (prop == QLatin1String("wasCastByYou")) {
                out.castByYou = stripped = true;
            } else {
                kept.append(prop);
            }
        }
        if (!stripped) {
            return valid;
        }
        return kept.isEmpty() ? head : head + QLatin1Char('.') + kept.join(QLatin1Char('+'));
    }

    /// True unless a recorded term fails for @p facts. `wasCastByYou` also needs the card under the watcher's
    /// controller (the caster is whoever controls the spell as it resolves).
    [[nodiscard]] bool matches(const CardFacts &facts) const
    {
        if (saddled && !facts.keywords.contains(saddledMarker())) {
            return false;
        }
        return !castByYou || (facts.youControl && facts.keywords.contains(castMarker()));
    }
};

} // namespace rules

#endif
