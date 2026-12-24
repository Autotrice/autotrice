// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "commander_party.h"

namespace rules::party
{

namespace
{

// The catalog lives in commander_party_data.cpp; this file is the lookup.
const QList<PartyRulesetDef> &catalog()
{
    return rulesets();
}

} // namespace

const PartyRulesetDef *findRuleset(const QString &id)
{
    for (const PartyRulesetDef &ruleset : catalog()) {
        if (ruleset.id == id) {
            return &ruleset;
        }
    }
    return nullptr;
}

QStringList rulesetIds()
{
    QStringList ids;
    for (const PartyRulesetDef &ruleset : catalog()) {
        ids.append(ruleset.id);
    }
    return ids;
}

} // namespace rules::party
