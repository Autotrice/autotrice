// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#pragma once

#include <QList>
#include <QString>

namespace rules
{

/// One option of `Protection | Gains$ Choice`: the key the prompt returns, its label and the keyword the grant stores.
struct ProtectionChoice
{
    QString key;
    QString label;
    QString keyword;
};

/// Reads `Choices$`: `AnyColor`, `colorless`, `CardType` (every card type) or one card type, in any order and case.
/// An unknown word or an empty list gives false. The support check and the resolve handler both read it here.
bool parseProtectionChoices(const QString &list, QList<ProtectionChoice> &out);

} // namespace rules
