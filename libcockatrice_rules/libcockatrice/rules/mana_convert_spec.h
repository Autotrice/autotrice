// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_MANA_CONVERT_SPEC_H
#define COCKATRICE_RULES_MANA_CONVERT_SPEC_H

#include "card_script.h"
#include "cost_payment.h"
#include "restricted_mana.h"
#include "valid_selector.h"

#include <QString>
#include <QStringList>

namespace rules
{

/**
 * MANA-CONVERT: "you may spend mana as though it were mana of any color":
 * `S:Mode$ ManaConvert | ManaConversion$ AnyType->AnyColor [| ValidPlayer$ You] [| ValidCard$ <selector>]
 * [| ValidSA$ Spell|Activated|Spell,Activated]`.
 *
 * Without `ValidPlayer$` every player gets it. Without `ValidCard$` and `ValidSA$` it covers every cost its player
 * pays. `ManaConversion$` holds one or more `<from>-><to>` words; a `<-` word ("only as though it were colorless",
 * Celestial Dawn) takes ways to spend mana away (`restricts`), which the payment planner honours. A host outside the
 * battlefield (a conspiracy) stays manual.
 */
struct ManaConvertStatic
{
    bool present = false;
    ManaConversion conversion;
    bool restricts = false;   ///< the line also limits how mana may be spent
    bool youOnly = false;     ///< ValidPlayer$ You; else every player
    bool spells = true;       ///< covers casting spells
    bool activated = true;    ///< covers activating abilities
    bool specialCosts = true; ///< neither ValidSA$ nor ValidCard$: any other cost too (morph, foretell)
    bool hasSelector = false; ///< ValidCard$ was given
    /// ValidCard$ named `YouDontOwn` (taken out of the selector, which can't read it): the card must be owned by
    /// someone other than the payer. Only answered where the facts know the owner.
    bool notOwned = false;
    /// ValidCard$ `<selector>.IsRemembered` (taken out of the selector): the spell must be a card the hosting Effect
    /// remembers. Only an Effect's static can answer it, and the caller says so by setting `rememberedChecked` on the
    /// purpose after finding the spell in the Effect's remembered cards.
    bool remembered = false;
    bool mayPlaySource =
        false;              ///< ValidSA$ `Spell.MayPlaySource`: cast through a play permission (always the remembered)
    ValidSelector affected; ///< ValidCard$: the spell, or the ability's source
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    /// Whether every reason the line is unsupported leaves which kinds of payment it covers (ValidSA$) as read.
    [[nodiscard]] bool scopeRead() const;

    /// Whether the line covers a payment for @p purpose made by its host's controller (@p byController) or another
    /// player. The purpose's facts must be read from the host: `youControl` and `isSource` (`Card.Self`) are its own.
    /// An unsupported line still answers `No` for a kind of payment its readable ValidSA$ rules out, else `Unknown`.
    [[nodiscard]] Match covers(const SpendPurpose &purpose, bool byController) const;

    static ManaConvertStatic parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
