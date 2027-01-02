// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EFFECT_SPEC_CACHE_H
#define COCKATRICE_RULES_EFFECTS_EFFECT_SPEC_CACHE_H

#include "../card_script.h"

#include <QMap>
#include <QString>
#include <array>
#include <cstddef>
#include <memory>

namespace rules::detail
{

/// Bounded per-thread cache of parsed effect `*Spec` objects keyed by ScriptAbility content.
/// Returning `std::shared_ptr<const Spec>` keeps previously returned specs valid even after the
/// ring slot is overwritten, matching ParsedSpecs' lifetime model without requiring locks.
template <class Spec, class ParseFn>
std::shared_ptr<const Spec> cachedLinkSpec(const ScriptAbility &link, ParseFn parse)
{
    struct Slot
    {
        ScriptAbility link;
        std::shared_ptr<const Spec> spec;
    };
    constexpr std::size_t kSlots = 8;
    static thread_local std::array<Slot, kSlots> cacheSlots{};
    static thread_local std::size_t nextSlot = 0;

    for (const Slot &slot : cacheSlots) {
        if (slot.spec && slot.link == link) {
            return slot.spec;
        }
    }
    auto parsed = std::make_shared<Spec>(parse(link));
    Slot &target = cacheSlots[nextSlot % kSlots];
    ++nextSlot;
    target.link = link;
    target.spec = parsed;
    return parsed;
}

/// Variant of cachedLinkSpec for specs whose parse also reads the face's SVar map (and an optional
/// boolean parse flag such as `allowCombatRefs`).
template <class Spec, class ParseFn>
std::shared_ptr<const Spec>
cachedLinkSpecWithSVars(const ScriptAbility &link, const QMap<QString, QString> *svars, bool option, ParseFn parse)
{
    struct Slot
    {
        ScriptAbility link;
        bool hasSVars = false;
        QMap<QString, QString> svars;
        bool option = false;
        std::shared_ptr<const Spec> spec;
    };
    constexpr std::size_t kSlots = 8;
    static thread_local std::array<Slot, kSlots> cacheSlots{};
    static thread_local std::size_t nextSlot = 0;

    const bool hasSVars = svars != nullptr;
    for (const Slot &slot : cacheSlots) {
        if (slot.spec && slot.option == option && slot.hasSVars == hasSVars && slot.link == link &&
            (!hasSVars || slot.svars == *svars)) {
            return slot.spec;
        }
    }
    auto parsed = std::make_shared<Spec>(parse(link, svars, option));
    Slot &target = cacheSlots[nextSlot % kSlots];
    ++nextSlot;
    target.link = link;
    target.hasSVars = hasSVars;
    target.svars = hasSVars ? *svars : QMap<QString, QString>{};
    target.option = option;
    target.spec = parsed;
    return parsed;
}

} // namespace rules::detail

#endif // COCKATRICE_RULES_EFFECTS_EFFECT_SPEC_CACHE_H
