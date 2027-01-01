// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "link_builder.h"

namespace rules
{

LinkBuilder::LinkBuilder(const QString &kind, const QString &api) : line(kind + QStringLiteral("$ ") + api)
{
}

LinkBuilder &LinkBuilder::param(const QString &key, const QString &value)
{
    line += QStringLiteral(" | ") + key + QStringLiteral("$ ") + value;
    return *this;
}

LinkBuilder &LinkBuilder::sub(const QString &name)
{
    return param(QStringLiteral("SubAbility"), name);
}

QString LinkBuilder::text() const
{
    return line;
}

ScriptAbility LinkBuilder::build() const
{
    return ScriptAbility::parse(line);
}

} // namespace rules
