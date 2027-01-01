// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_KEYWORD_DIAGNOSIS_H
#define COCKATRICE_RULES_KEYWORD_DIAGNOSIS_H

#include "alt_cast_spec.h"
#include "attach_spec.h"
#include "etb_counter.h"
#include "script_support.h"

#include <QString>
#include <QStringList>

namespace rules
{

/// One `K:` line while the keyword checks judge it.
struct KeywordLine
{
    KeywordLine(const CardFace &cardFace, const QString &text, KeywordSupport &result)
        : face(cardFace), line(text), entry(result), alt(AltCastSpec::parse(text)),
          etb(EtbCounter::parse(text, cardFace.svars))
    {
    }

    /// Appends @p reasons as `keyword:<family>.<reason>`.
    void prefixed(const QStringList &reasons)
    {
        for (const QString &r : reasons) {
            entry.reasons.append(
                r.startsWith(QLatin1String("keyword:")) ? r : QStringLiteral("keyword:%1.%2").arg(entry.family, r));
        }
    }

    const CardFace &face;
    const QString &line;
    KeywordSupport &entry;
    AttachSpec::Enchant enchant;
    AttachSpec::Equip equip;
    QString reason; ///< A shape the line's own family parser could not read.
    const AltCastSpec alt;
    const EtbCounter etb;
};

} // namespace rules

#endif // COCKATRICE_RULES_KEYWORD_DIAGNOSIS_H
