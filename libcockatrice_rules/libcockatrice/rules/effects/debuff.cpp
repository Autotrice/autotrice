// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Debuff: the support side. The resolve side is game/effects/debuff_handler.cpp in the network library.
//
// "Target creature loses flying until end of turn." A permanent (the ability's own when `Defined$` is Self or absent,
// one target, an earlier link's target, or the attacker of a trigger) loses keywords until end of turn, until the
// controller's next turn, or, with `Duration$ Permanent`, until it leaves the battlefield. Every reader of a
// battlefield permanent's keywords goes through the effective keyword list (combatKeywordsOf / keywordsSoFar), which
// drops a Debuff's removeKeywords after every grant, so a keyword the server names can be lost even when it is read
// outside combat (Indestructible, Hexproof, protection, banding). The parameterised families keep the parameter their
// readers parse.

#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../protection_spec.h"
#include "../rules_primitives.h"
#include "../target_spec.h"
#include "debuff_spec.h"
#include "effect_spec_cache.h"

#include <algorithm>

namespace rules
{

DebuffSpec DebuffSpec::parse(const ScriptAbility &ability)
{
    DebuffSpec spec;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    }
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    spec.definedRaw = ability.param(QStringLiteral("Defined")).trimmed();
    if (spec.hasDefined) {
        spec.defined = DefinedSpec::parse(spec.definedRaw);
    }
    spec.keywords = splitTrimmed(ability.param(QStringLiteral("Keywords")), QStringLiteral(" & "));
    spec.hasAllSuffixKeywords = ability.has(QStringLiteral("AllSuffixKeywords"));
    const QString prefix = QLatin1String(kAllSuffixPrefix);
    for (const QString &suffix : splitTrimmed(ability.param(QStringLiteral("AllSuffixKeywords")), QLatin1Char('&'))) {
        if (!suffix.isEmpty()) {
            spec.keywords.append(prefix + suffix);
            spec.hasAnySuffixKeyword = true;
        }
    }
    spec.duration = ability.param(QStringLiteral("Duration")).trimmed();
    spec.untilYourNextTurn = spec.duration == QLatin1String("UntilYourNextTurn");
    spec.permanent = spec.duration == QLatin1String("Permanent");
    spec.validDuration = spec.duration.isEmpty() || spec.duration == QLatin1String("UntilEndOfTurn") ||
                         spec.untilYourNextTurn || spec.permanent;
    return spec;
}

std::shared_ptr<const DebuffSpec> DebuffSpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<DebuffSpec>(ability, DebuffSpec::parse);
}

namespace
{

/// Whether the server applies the loss of @p keyword. A keyword with a reader of its own is removable; a family is
/// removable when its readers parse the parameter (a landwalk type text, a protection quality, a hexproof quality,
/// "bands with other").
bool keywordCanBeLost(const QString &keyword)
{
    static const QSet<QString> named = {
        // Combat keywords (combatKeywordsOf, server_combat.cpp).
        "Flying", "Reach", "Defender", "First Strike", "Double Strike", "Trample", "Shadow", "Deathtouch", "Lifelink",
        "Menace", "Vigilance", "Haste", "Infect",
        // Read outside combat: Indestructible (isIndestructible), Hexproof (targetKeywordVerdict), Banding
        // (hasBandingKeyword), Flanking (combat advisory).
        "Indestructible", "Banding", "Flanking",
        // A Pump's prevention keyword, read by effectPreventsDamage, which honors the loss.
        "Prevent all damage that would be dealt to CARDNAME.", "Prevent all damage that would be dealt by CARDNAME.",
        "Prevent all damage that would be dealt to and dealt by CARDNAME.",
        "Prevent all combat damage that would be dealt to CARDNAME.",
        "Prevent all combat damage that would be dealt by CARDNAME.",
        "Prevent all combat damage that would be dealt to and dealt by CARDNAME."};
    if (named.contains(keyword)) {
        return true;
    }
    // `Landwalk:<ValidLand>`: the combat advisory matches the type text against the defender's lands.
    if (keyword.startsWith(QLatin1String("Landwalk:"))) {
        return !keyword.mid(9).trimmed().isEmpty();
    }
    // `Protection from <quality>` / `Protection:<ValidCard>`: protectedFrom reads the parsed quality.
    if (ProtectionSpec::parse(keyword).present) {
        return true;
    }
    // `Hexproof[:<quality>]`: the targeting check reads the quality with the ValidSelector code.
    if (keyword == QLatin1String("Hexproof") || keyword.startsWith(QLatin1String("Hexproof:"))) {
        return true;
    }
    // `Bands with other[:<type>]`: hasBandingKeyword reads the family.
    return keyword == QLatin1String("Bands with other") || keyword.startsWith(QLatin1String("Bands with other:"));
}

QStringList checkDebuff(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin",         "TargetMax",
                                          "Keywords",  "AllSuffixKeywords", "Duration"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    const std::shared_ptr<const DebuffSpec> spec = DebuffSpec::cached(ability);
    if (spec->hasValidTgts) {
        if (spec->hasDefined) {
            reasons.append(QStringLiteral("targets:Debuff.defined"));
        } else if (spec->validTgts.players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (spec->hasDefined) {
        // The server resolves every card-valued memory form for Debuff (Remembered, Enchanted, ChosenCard,
        // Sacrificed, Imprinted, Triggered*...): only a form it can't read, or one naming players, stays manual.
        if (!spec->defined.isSupported() || spec->defined.hasPlayerPart() ||
            !spec->defined.reasons(QStringLiteral("Debuff"), false).isEmpty()) {
            reasons.append(QStringLiteral("defined:Debuff"));
        }
    }
    if (spec->keywords.isEmpty()) {
        reasons.append(QStringLiteral("param:Debuff.Keywords"));
    }
    if (spec->hasAllSuffixKeywords && !spec->hasAnySuffixKeyword) {
        reasons.append(QStringLiteral("param:Debuff.AllSuffixKeywords"));
    }
    const QString prefix = QLatin1String(DebuffSpec::kAllSuffixPrefix);
    for (const QString &keyword : spec->keywords) {
        // An AllSuffixKeywords marker is matched against the target's live keywords by the shared removal matcher.
        if (!keyword.startsWith(prefix) && !keywordCanBeLost(keyword)) {
            reasons.append(QStringLiteral("keyword:Debuff.%1").arg(keyword));
        }
    }
    if (!spec->validDuration) {
        reasons.append(QStringLiteral("duration:Debuff.%1").arg(spec->duration));
    }
    return reasons;
}

/// ExchangePower: the source permanent and one target permanent swap powers (CR 701.12) until end of combat. The
/// server runs only the one-target form with a known duration: no second target, no `BasePower$`, no other duration.
QStringList checkExchangePower(const ScriptAbility &ability, bool playerChosen)
{
    const QSet<QString> allowed = {"ValidTgts", "Defined", "Duration"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self")) {
        reasons.append(QStringLiteral("param:ExchangePower.Defined"));
    }
    if (ability.param(QStringLiteral("Duration")).trimmed() != QLatin1String("UntilEndOfCombat")) {
        reasons.append(QStringLiteral("param:ExchangePower.Duration"));
    }
    if (!ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("param:ExchangePower.ValidTgts"));
    } else {
        // `Creature.blockedBySource` (the creature this one blocks) reads the source's combat entry.
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")), false, true);
        if (spec.players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
        for (const QString &part : spec.unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    return reasons;
}

} // namespace

void registerDebuffChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkDebuff);
    check.changesBoard = true;
    registry.add(QStringLiteral("Debuff"), check);
    EffectCheck power;
    power.check = listCheck(checkExchangePower);
    power.changesBoard = true;
    registry.add(QStringLiteral("ExchangePower"), power);
}

} // namespace rules
