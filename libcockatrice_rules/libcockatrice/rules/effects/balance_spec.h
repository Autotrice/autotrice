// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_BALANCE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_BALANCE_SPEC_H

#include "../card_script.h"
#include "../valid_selector.h"

#include <QMap>
#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ Balance` link, shared by checkSupport() and balance_handler.cpp.
struct BalanceSpec
{
    enum class Zone
    {
        Battlefield,
        Hand,
        Invalid
    };

    bool hasZone = false;
    Zone zone = Zone::Battlefield;
    bool hasValid = false;
    QString validRaw;
    ValidSelector validSelector; ///< parsed with SVars when hasValid && zone != Zone::Hand

    static BalanceSpec parse(const ScriptAbility &link, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const BalanceSpec> cached(const ScriptAbility &link,
                                                     const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_BALANCE_SPEC_H
