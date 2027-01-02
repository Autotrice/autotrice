// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DESIGNATION_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DESIGNATION_SPEC_H

#include "../card_script.h"
#include "../rules_primitives.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed fields for `Venture`, `TakeInitiative`, `BecomeMonarch`, and dungeon room SVars read by
/// `designation_handler.cpp`.
struct DesignationSpec
{
    bool hasValidTgts = false;
    QString defined;
    bool undercity = false;

    QString roomName;
    QString spellDescription;
    QStringList nextRooms;

    static DesignationSpec parse(const ScriptAbility &ability)
    {
        DesignationSpec spec;
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.undercity = ability.param(QStringLiteral("Undercity")).trimmed() == QLatin1String("True");
        spec.roomName = ability.param(QStringLiteral("RoomName")).trimmed();
        spec.spellDescription = ability.param(QStringLiteral("SpellDescription")).trimmed();
        spec.nextRooms = splitTrimmed(ability.param(QStringLiteral("NextRoom")), QLatin1Char(','));
        return spec;
    }

    static std::shared_ptr<const DesignationSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<DesignationSpec>(ability, &DesignationSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DESIGNATION_SPEC_H
