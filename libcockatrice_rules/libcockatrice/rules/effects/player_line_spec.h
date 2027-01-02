// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PLAYER_LINE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PLAYER_LINE_SPEC_H

#include "../card_script.h"
#include "../rules_primitives.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <array>
#include <memory>

namespace rules
{

/// Parsed form of a static, trigger, or ability link read by `server_player.cpp`.
struct PlayerLineSpec
{
    QString choicesRaw;
    QStringList choices;
    bool combatMana = false;
    bool persistentMana = false;
    QString subAbility;
    QString trueSubAbility;
    QString falseSubAbility;
    QString execute;
    bool firstForetell = false;
    QString type;
    QString validPlayer;
    QString validSpellRaw;

    [[nodiscard]] std::array<QString, 4> followUpSVars() const
    {
        return {subAbility, trueSubAbility, falseSubAbility, execute};
    }

    static PlayerLineSpec parse(const ScriptAbility &ability)
    {
        PlayerLineSpec spec;
        spec.choicesRaw = ability.param(QStringLiteral("Choices"));
        spec.choices = splitTrimmed(spec.choicesRaw, QLatin1Char(','));
        spec.combatMana = ability.param(QStringLiteral("CombatMana")).trimmed() == QLatin1String("True");
        spec.persistentMana = ability.param(QStringLiteral("PersistentMana")).trimmed() == QLatin1String("True");
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.trueSubAbility = ability.param(QStringLiteral("TrueSubAbility")).trimmed();
        spec.falseSubAbility = ability.param(QStringLiteral("FalseSubAbility")).trimmed();
        spec.execute = ability.param(QStringLiteral("Execute")).trimmed();
        spec.firstForetell = ability.param(QStringLiteral("FirstForetell")).trimmed() == QLatin1String("True");
        spec.type = ability.param(QStringLiteral("Type")).trimmed();
        spec.validPlayer = ability.param(QStringLiteral("ValidPlayer")).trimmed();
        spec.validSpellRaw = ability.param(QStringLiteral("ValidSpell"));
        return spec;
    }

    static std::shared_ptr<const PlayerLineSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<PlayerLineSpec>(ability, &PlayerLineSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PLAYER_LINE_SPEC_H
