// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CRAFT_SPEC_H
#define COCKATRICE_RULES_CRAFT_SPEC_H

#include "card_script.h"
#include "cost.h"
#include "valid_selector.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * What a `K:Craft` line says (KW-CRAFT, CR 702.167): the mana cost, the materials it exiles and how many.
 * Parsing only: nothing here exiles or transforms. Forge's shape is
 * `Craft:<mana cost> [XMin<N>] ExileCtrlOrGrave<<amount>/<selector>[/<description>]>...[:<materials>:<count>]`.
 * `ExileCtrlOrGrave` picks from permanents the crafter controls and cards in their graveyard; other material
 * cost words (`ExileFromGrave`) are another shape and stay manual.
 */
struct CraftSpec
{
    /// One `ExileCtrlOrGrave<...>` material requirement.
    struct Material
    {
        QString amountText; ///< the first field as written (`1`, `2`, `X`)
        bool amountIsX = false;
        int amount = 0;       ///< the fixed count when !amountIsX
        int xMin = 1;         ///< the least X (Forge's `XMin<N>`, 1 when absent)
        QString selectorText; ///< the second field (`Creature.Other`), before any description
        ValidSelector selector;
        QString description; ///< the third field (`red instant and/or sorcery cards`)
        QString raw;         ///< the whole `ExileCtrlOrGrave<...>` token
    };

    bool present = false;
    QString manaCost; ///< the cost text before the first material (`2 B B`)
    Cost cost;
    QList<Material> materials;
    QString materialsDescription; ///< the text after the first trailing `:` (Forge flavour text)
    QString countDescription;     ///< the text after the second trailing `:`
    QStringList reasons;          ///< unsupported pieces, empty when isSupported()

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    /// The least number of materials the ability must exile (sum over materials).
    [[nodiscard]] int minimum() const;

    /// The whole `K:Craft` line (`Craft:...`), or the body of an `AB$ Craft` ability's `Craft$` parameter.
    static CraftSpec parse(const QString &text);

    /// The first Craft keyword of @p face, if any.
    static CraftSpec parseFace(const CardFace &face);

    /// The synthetic activated ability a Craft keyword stands for:
    /// `AB$ Craft | Cost$ <mana> | SorcerySpeed$ True | Craft$ <body> | SpellDescription$ Craft ...`.
    ScriptAbility asAbility() const;
};

} // namespace rules

#endif
