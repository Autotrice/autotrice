// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LINK_BUILDER_H
#define COCKATRICE_RULES_LINK_BUILDER_H

#include "card_script.h"

#include <QString>

namespace rules
{

/// Builds a link the server makes up itself (a continuation, a carrier, a follow-on effect), so no server code writes
/// or re-reads ability text. Parameters keep the order they are added in.
class LinkBuilder
{
public:
    LinkBuilder(const QString &kind, const QString &api);
    static LinkBuilder db(const QString &api)
    {
        return {QStringLiteral("DB"), api};
    }

    LinkBuilder &param(const QString &key, const QString &value);
    LinkBuilder &param(const QString &key, int value)
    {
        return param(key, QString::number(value));
    }
    /// `SubAbility$`: the SVar of the link that follows this one.
    LinkBuilder &sub(const QString &name);

    /// The link as a script line.
    [[nodiscard]] QString text() const;
    /// The link as CardScript reads that line: aliases, implicit Self and Forecast timing applied.
    [[nodiscard]] ScriptAbility build() const;

private:
    QString line;
};

} // namespace rules

#endif // COCKATRICE_RULES_LINK_BUILDER_H
