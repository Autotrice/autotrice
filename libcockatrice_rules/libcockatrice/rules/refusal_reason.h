// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_REFUSAL_REASON_H
#define COCKATRICE_RULES_REFUSAL_REASON_H

#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>

namespace rules
{

/// Why one link can't be automated (#4656). `toString()` is the text the coverage dump, the gap log and the client
/// read, written `kind:api.key detail` with the empty parts left out.
struct RefusalReason
{
    enum class Category : quint8
    {
        Targets,
        Defined,
        Param,
        Expr,
        Cost,
        Condition,
        Zone,
        Player,
        Unsupported, ///< `api:<api>`: no registry entry reads the effect
        Other,       ///< any other text, kept whole in `detail`
    };
    Category category = Category::Other;
    QString api;    ///< `ChangeZone`; empty for a reason that names no API
    QString key;    ///< `Defined`, `TgtPrompt`; empty for a whole-ability refusal
    QString detail; ///< free text after the key, with its leading space

    [[nodiscard]] QString toString() const;
    /// Parses a reason written as text. `fromLegacy(s).toString() == s` for every @p s.
    static RefusalReason fromLegacy(const QString &s);
    static RefusalReason unsupportedApi(const QString &api);
    bool operator==(const RefusalReason &) const = default;
};

/// The reasons one check raised, in the order raised.
struct CheckResult
{
    QList<RefusalReason> refusals;

    [[nodiscard]] QStringList legacyStrings() const;
    /// Adds @p reason unless the same category, API and key (and detail) is already there.
    void refuse(RefusalReason reason);
    void refuse(const QStringList &reasons);
    /// Removes the reason of this category and key, keeping the others in order. A family check calls it to take back
    /// a reason a shared reader raised that the family answers itself; true when one was removed.
    bool settle(RefusalReason::Category category, QStringView key);
};

} // namespace rules

#endif
