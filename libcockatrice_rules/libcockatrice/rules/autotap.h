// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_AUTOTAP_H
#define COCKATRICE_RULES_AUTOTAP_H

#include "cost.h"
#include "cost_payment.h"

#include <QList>
#include <QString>
#include <QStringList>

/**
 * Pure C++ auto-tap solver (Slice 1 of the Autotrice Auto-Tap system).
 * Plans which untapped permanents to tap and which floating mana to spend in order to pay an effective cost.
 * Zero card-name branching; relies purely on generic mana/cost/conversion rules.
 */
namespace rules
{

struct AutoTapOption
{
    int abilityIndex = 0;
    QString abilityKey;  ///< non-empty for granted abilities (AddAbility$)
    ManaPool fixed;      ///< deterministic mana produced (post-bonus & post-replacement)
    int chooseCount = 0; ///< how many mana choices to pick from chooseMask
    int chooseMask = 0;  ///< bitmask over ManaPool indices 0..5 (WUBRGC)
    /// TapsForMana reflectProduced bonus (e.g. Mirari's Wake / Dictate of Karametra) on a choose ability:
    /// each chosen mana produces (1 + reflectBonusCopies) total mana of the chosen color.
    int reflectBonusCopies = 0;
    /// How many `bonus:<letter>` entries must be appended to `choice` for the reflect bonus (0 if auto-resolved).
    int reflectBonusChoiceCount = 0;
    /// TapsForMana Produced$ Any bonus: extra WUBRG picks appended as `bonus:<letter>` to `choice`.
    int anyColorBonusPicks = 0;

    int lifeLoss = 0;                 ///< lifeCost + selfDamage + tapTrigDmg (0 = Tier 0 costless)
    int drawbackScore = 0;            ///< soft drawbacks (exert, doesntUntap, counterCost, activationLimit)
    bool restricted = false;          ///< RestrictValid$ matched Yes for SpendPurpose
    bool grantsUsefulKeyword = false; ///< AddsKeywords$ applies to this spell
    bool grantsUnusedKeyword = false; ///< AddsKeywords$ exists but does not apply
    bool sorcerySpeedOnly = false;
    QString warning; ///< human-readable warning when tapped (e.g. "Adarkar Wastes deals 1 damage to you")

    [[nodiscard]] int totalProduced() const
    {
        return fixed.total() + chooseCount * (1 + reflectBonusCopies) + anyColorBonusPicks;
    }
    [[nodiscard]] bool isCostless() const
    {
        return lifeLoss == 0 && drawbackScore == 0;
    }
};

struct AutoTapPermanent
{
    int cardId = -1;
    QString cardName;
    bool isLand = false;
    bool isCreature = false;
    bool isBasic = false;
    bool isSnow = false;
    bool hasNonManaTapAbility = false;
    QList<AutoTapOption> options; ///< mutually exclusive mana abilities on this permanent
};

struct AutoTapFloating
{
    ManaPool restricted; ///< floating restricted mana answering Yes for SpendPurpose (spend first)
    ManaPool temporary;  ///< unrestricted non-persistent floating mana (spend second)
    ManaPool persistent; ///< unrestricted persistent floating mana (spend third)

    [[nodiscard]] ManaPool total() const;
};

struct AutoTapStep
{
    int cardId = -1;
    QString cardName;
    int abilityIndex = 0;
    QString abilityKey;
    QStringList choice; ///< exact Command_PayCost.Source.choice entries
    QString produced;   ///< letters added (e.g. "G", "CC", "BG")
    int lifeLoss = 0;
    bool restricted = false;
    QString warning;
};

struct AutoTapPlan
{
    bool feasible = false;
    QList<AutoTapStep> steps;
    ManaPool spend;       ///< exact pool spend (floating + newly tapped) to pass as Command_PayCost.payment
    int life = 0;         ///< cost life (PayLife + Phyrexian life)
    int tapLifeLoss = 0;  ///< total life lost from tapping Tier 1 sources
    ManaPool excess;      ///< unspent mana produced by tapped sources left floating
    QStringList warnings; ///< warnings from Tier 1 taps and floating excess
};

AutoTapPlan planAutoTap(const Cost &effectiveCost,
                        const AutoTapFloating &floating,
                        const QList<AutoTapPermanent> &permanents,
                        const ManaConversion &conversion = {},
                        int availableLife = 40,
                        bool canLoseLife = true,
                        bool allowCostedTaps = true,
                        int maxPayableLife = -1);

} // namespace rules

#endif
