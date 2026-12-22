// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef RULES_EFFECTS_ALTER_ATTRIBUTE_H
#define RULES_EFFECTS_ALTER_ATTRIBUTE_H

#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * PREPARED-2 (CR 723.2, 614.12): a creature that enters prepared, `K:ETBReplacement:Other:<SVar>` where the SVar is a
 * plain `DB$ AlterAttribute | Attributes$ Prepared` (a `SpellDescription$` is only text). The server gives the
 * permanent the designation as it enters (server_etb_counters.cpp), when it has a prepare spell. Any other param
 * (`Condition*`, `Defined$`, `SubAbility$`, ...) is listed in `unsupported` as
 * `keyword:ETBReplacement.prepared.<param>` and the line stays manual.
 */
struct EtbPrepared
{
    bool present = false; ///< the line is an ETBReplacement:Other whose SVar is `AlterAttribute | Attributes$ Prepared`
    QStringList unsupported;

    bool isValid() const
    {
        return present && unsupported.isEmpty();
    }

    /// Parses one `K:` value (everything after "K:"); not present for any other keyword.
    static EtbPrepared parse(const QString &keyword, const QMap<QString, QString> &svars);
};

} // namespace rules

#endif
