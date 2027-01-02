// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_REFUSAL_REASON_H
#define COCKATRICE_RULES_REFUSAL_REASON_H

#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <functional>

namespace rules
{

/// Why one link can't be automated. `toString()` is the text the coverage dump, the gap log and the client
/// read, written `kind:api.key detail` with the empty parts left out.
struct RefusalReason
{
    enum class Category : quint8
    {
        Targets,
        Defined,
        Param,
        TriggerParam,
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
    static RefusalReason param(const QString &api, const QString &key)
    {
        return {Category::Param, api, key, {}};
    }
    /// `trigger-param:<mode>.<key>`; an empty @p mode writes `trigger-param:<key>`.
    static RefusalReason triggerParam(const QString &mode, const QString &key)
    {
        return {Category::TriggerParam, mode, key, {}};
    }
    /// `defined:<api>.<form>`; an empty @p api writes `defined:<form>`.
    static RefusalReason defined(const QString &api, const QString &form)
    {
        return {Category::Defined, api, form, {}};
    }
    static RefusalReason expr(const QString &api, const QString &key)
    {
        return {Category::Expr, api, key, {}};
    }
    bool operator==(const RefusalReason &) const = default;
};

/// Takes @p reason back from a list a shared reader filled, because the caller answers it itself. A reason is matched
/// on the text it writes, so on its category, API and key.
inline void settle(QStringList &list, const RefusalReason &reason)
{
    list.removeAll(reason.toString());
}

/// settle() for the reasons a rule names by shape rather than by one text. A predicate can take back anything, so
/// RefusalGuard pins how many calls each file holds.
template <class Predicate> void settleIf(QStringList &list, Predicate handled)
{
    list.removeIf(handled);
}

/// The reasons one check raised, in the order raised.
struct CheckResult
{
    QList<RefusalReason> refusals;
    /// Set by the caller that knows more than the check (the offered trigger, an earlier link's target): true for a
    /// reason that context answers, which refuse() then never records.
    std::function<bool(const RefusalReason &)> answered;

    [[nodiscard]] QStringList legacyStrings() const;
    /// Adds @p reason unless the context answers it or the same reason is already there.
    void refuse(RefusalReason reason);
    /// Adds every reason of @p reasons the context doesn't answer, as written.
    void refuse(const QStringList &reasons);
    /// Adds a reason the context itself raises, so `answered` isn't asked.
    void raise(const QString &reason);
    /// Removes every reason written as @p reason, keeping the others in order.
    void settle(const RefusalReason &reason);
    [[nodiscard]] bool contains(const RefusalReason &reason) const;
};

} // namespace rules

#endif
