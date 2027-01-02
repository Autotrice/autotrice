// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "refusal_reason.h"

#include "check_context.h"

#include <algorithm>
#include <array>
#include <utility>

namespace rules
{
namespace
{
constexpr std::array<std::pair<RefusalReason::Category, const char *>, 10> kKinds{{
    {RefusalReason::Category::Targets, "targets"},
    {RefusalReason::Category::Defined, "defined"},
    {RefusalReason::Category::Param, "param"},
    {RefusalReason::Category::TriggerParam, "trigger-param"},
    {RefusalReason::Category::Expr, "expr"},
    {RefusalReason::Category::Cost, "cost"},
    {RefusalReason::Category::Condition, "condition"},
    {RefusalReason::Category::Zone, "zone"},
    {RefusalReason::Category::Player, "player"},
    {RefusalReason::Category::Unsupported, "api"},
}};
} // namespace

RefusalReason RefusalReason::fromLegacy(const QString &s)
{
    RefusalReason reason;
    const qsizetype colon = s.indexOf(QLatin1Char(':'));
    for (const auto &[category, kind] : kKinds) {
        if (colon < 0 || QStringView(s).left(colon) != QLatin1String(kind)) {
            continue;
        }
        QString rest = s.mid(colon + 1);
        if (const qsizetype space = rest.indexOf(QLatin1Char(' ')); space >= 0) {
            reason.detail = rest.mid(space);
            rest.truncate(space);
        }
        reason.category = category;
        if (category == Category::Unsupported) {
            reason.api = rest;
        } else if (const qsizetype dot = rest.indexOf(QLatin1Char('.')); dot > 0 && dot + 1 < rest.size()) {
            reason.api = rest.left(dot);
            reason.key = rest.mid(dot + 1);
        } else {
            reason.key = rest;
        }
        return reason;
    }
    reason.detail = s;
    return reason;
}

RefusalReason RefusalReason::unsupportedApi(const QString &api)
{
    return {Category::Unsupported, api, {}, {}};
}

QString RefusalReason::toString() const
{
    for (const auto &[c, kind] : kKinds) {
        if (c != category) {
            continue;
        }
        QString out = QLatin1String(kind) + QLatin1Char(':') + api;
        if (!api.isEmpty() && !key.isEmpty()) {
            out += QLatin1Char('.');
        }
        return out + key + detail;
    }
    return detail;
}

QStringList CheckResult::legacyStrings() const
{
    QStringList out;
    out.reserve(refusals.size());
    for (const RefusalReason &reason : refusals) {
        out.append(reason.toString());
    }
    return out;
}

void CheckResult::refuse(RefusalReason reason)
{
    if (!(answered && answered(reason)) && !refusals.contains(reason)) {
        refusals.append(std::move(reason));
    }
}

void CheckResult::refuse(const QStringList &reasons)
{
    for (const QString &text : reasons) {
        RefusalReason reason = RefusalReason::fromLegacy(text);
        if (!(answered && answered(reason))) {
            refusals.append(std::move(reason));
        }
    }
}

void CheckResult::raise(const QString &reason)
{
    refusals.append(RefusalReason::fromLegacy(reason));
}

void CheckResult::settle(const RefusalReason &reason)
{
    const QString text = reason.toString();
    refusals.removeIf([&](const RefusalReason &raised) { return raised.toString() == text; });
}

bool CheckResult::contains(const RefusalReason &reason) const
{
    const QString text = reason.toString();
    return std::any_of(refusals.cbegin(), refusals.cend(),
                       [&](const RefusalReason &raised) { return raised.toString() == text; });
}

} // namespace rules
