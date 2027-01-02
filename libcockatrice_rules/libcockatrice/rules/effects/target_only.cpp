// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// TargetOnly: the support side. The resolve side is game/effects/target_only_handler.cpp in the network library.

#include "../ability_grant.h"
#include "../animate_spec.h"
#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../rules_primitives.h"
#include "../target_spec.h"
#include "effect_spec_cache.h"
#include "target_only_spec.h"

namespace rules
{

namespace
{

bool validTgtsNamesAnyPlayer(const QString &validTgts)
{
    for (const QString &alternative : validTgts.trimmed().split(QLatin1Char(','))) {
        const QString part = alternative.trimmed();
        if (part == QLatin1String("Player") || part == QLatin1String("Opponent") || part == QLatin1String("You") ||
            part == QLatin1String("Any") || part.startsWith(QLatin1String("Player.")) ||
            part.startsWith(QLatin1String("Opponent.")) || part.startsWith(QLatin1String("You."))) {
            return true;
        }
    }
    return false;
}

} // namespace

TargetOnlySpec TargetOnlySpec::parse(const ScriptAbility &ability)
{
    TargetOnlySpec spec;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));
    spec.targetsAnyPlayer = validTgtsNamesAnyPlayer(spec.validTgtsRaw);

    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    if (spec.hasDefined) {
        spec.definedRaw = ability.param(QStringLiteral("Defined")).trimmed();
        spec.defined = DefinedSpec::parse(spec.definedRaw);
        spec.definedIsBareYou = PlayerSpec::parse(spec.definedRaw).kind == PlayerSpec::Kind::You;
    }

    spec.hasChoices = ability.has(QStringLiteral("Choices"));
    spec.choices = ability.param(QStringLiteral("Choices")).trimmed();

    spec.hasOrigin = ability.has(QStringLiteral("Origin"));
    spec.origin = ability.param(QStringLiteral("Origin")).trimmed();

    spec.hasTgtZone = ability.has(QStringLiteral("TgtZone"));
    spec.targetZones = TargetZones::parse(ability);

    spec.hasRememberTargets = ability.has(QStringLiteral("RememberTargets"));
    spec.rememberTargets = ability.param(QStringLiteral("RememberTargets")).trimmed();

    spec.hasRememberObjects = ability.has(QStringLiteral("RememberObjects"));
    spec.rememberObjects = ability.param(QStringLiteral("RememberObjects")).trimmed();

    spec.hasImprintCards = ability.has(QStringLiteral("ImprintCards"));
    spec.imprintCards = ability.param(QStringLiteral("ImprintCards")).trimmed();

    spec.hasStaticAbilities = ability.has(QStringLiteral("staticAbilities"));
    if (spec.hasStaticAbilities) {
        spec.staticAbilitiesRaw = ability.param(QStringLiteral("staticAbilities"));
        spec.staticAbilityNames = splitTrimmed(spec.staticAbilitiesRaw.trimmed(), QLatin1Char(','));
        spec.staticAbilityRawCount = spec.staticAbilitiesRaw.split(QLatin1Char(',')).size();
    }
    return spec;
}

std::shared_ptr<const TargetOnlySpec> TargetOnlySpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<TargetOnlySpec>(ability, TargetOnlySpec::parse);
}

namespace
{

/// `TargetOnly` chooses targets and does nothing else: the links after it read them as `Defined$ Targeted` /
/// `ParentTarget` or act on their own arrows. It is automated when it is a plain targeted link; a target in another
/// zone
/// (`TgtZone$ Graveyard`, `Exile`, `Stack`) is listed and checked in that zone; other zones and `Origin$` stay manual.
/// `RememberObjects$ Targeted` / `ThisTargetedCard` remember this link's own card targets, like `RememberTargets$`;
/// `ImprintCards$` keeps the same targets as imprinted, read by a later link as `Defined$ Imprinted`.
QStringList checkTargetOnly(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts",
                                          "TargetMin",
                                          "TargetMax",
                                          "TargetUnique",
                                          "TargetsWithSameController",
                                          "TargetsWithDifferentControllers",
                                          "RememberTargets",
                                          "RememberObjects",
                                          "ImprintCards",
                                          "TgtZone",
                                          "staticAbilities"};
    const std::shared_ptr<const TargetOnlySpec> targetSpec = TargetOnlySpec::cached(ability);
    // `Defined$` is judged below (the server's definedresolver reads it) and `Origin$` too (the zone the target is
    // picked in); the generic checks for them are for other APIs.
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &p) {
        return p.first == QLatin1String("Defined") || p.first == QLatin1String("Origin");
    });
    // `Choices$ Player` next to a player target (Curious Herd: `ValidTgts$ Opponent |
    // Choices$ Player`) picks nothing the link would act on: TargetOnly only reads its targets, and the target is
    // already the player. Any other Choices value would name a card to choose that nothing here chooses, so it stays
    // manual.
    if (targetSpec->hasChoices && targetSpec->choices == QLatin1String("Player") && targetSpec->targetsAnyPlayer) {
        rest.params.removeIf([](const QPair<QString, QString> &p) { return p.first == QLatin1String("Choices"); });
    }
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    // `staticAbilities$ A` gives each target the combat-mode static (MustAttack, CantBlock ...) SVar
    // A holds until end of turn (Norritt). It is the Animate reader's judgment of the same line, narrowed to statics
    // the combat readers take from the buff: no P/T, keywords or SVar-naming lines, which a target-only link has no
    // way to apply.
    if (targetSpec->hasStaticAbilities) {
        const QMap<QString, QString> none;
        ScriptAbility probe;
        probe.kind = ability.kind;
        probe.api = QStringLiteral("Animate");
        probe.params.append({QStringLiteral("Defined"), QStringLiteral("Targeted")});
        probe.params.append({QStringLiteral("staticAbilities"), targetSpec->staticAbilitiesRaw});
        const AnimateSpec spec = AnimateSpec::parse(probe, svars ? *svars : none);
        reasons.append(spec.unsupported);
        if (spec.statics.isEmpty() || !spec.keywords.isEmpty() || spec.hasPower || spec.hasToughness ||
            spec.addsPtStatic || spec.livePt || spec.staticsNameSvars ||
            spec.statics.size() != targetSpec->staticAbilityRawCount || !targetSpec->hasValidTgts) {
            reasons.append(QStringLiteral("grants:staticAbilities"));
        } else {
            for (const QString &name : spec.statics) {
                if (!isGrantedCombatMode(ScriptAbility::parse(svars ? svars->value(name) : QString()).api)) {
                    reasons.append(QStringLiteral("grants:staticAbilities"));
                }
            }
        }
    }
    if (!targetSpec->hasValidTgts) {
        // With no ValidTgts$ the link names its cards by `Defined$`, read as the server's definedresolver does:
        // Self, Targeted (an earlier link's card), Remembered or TriggeredCard. A bare `You` names a player: nothing to
        // pick or remember, so it is a no-op. Any other form stays manual.
        if (!targetSpec->hasDefined) {
            reasons.append(QStringLiteral("targets:none"));
        } else {
            const auto kind = targetSpec->defined.kind;
            if (!targetSpec->definedIsBareYou && kind != DefinedSpec::Self && kind != DefinedSpec::Targeted &&
                kind != DefinedSpec::Remembered && kind != DefinedSpec::Triggered) {
                reasons.append(QStringLiteral("defined:TargetOnly.%1").arg(targetSpec->defined.form));
            }
        }
    }
    // Origin$ names the zone the target is in. The handler picks it in TgtZone$'s zones (the battlefield by
    // default), so Origin$ is read only when it says the same: the default, or one of the written target zones.
    if (targetSpec->hasOrigin) {
        const TargetZones &zones = targetSpec->targetZones;
        const bool agreesWithZones = zones.written && zones.unsupported.isEmpty() && zones.has(targetSpec->origin);
        const bool battlefieldDefault = targetSpec->origin == QLatin1String("Battlefield") && !zones.written;
        if (!agreesWithZones && !battlefieldDefault) {
            reasons.append(QStringLiteral("targets:TargetOnly.Origin"));
        }
    }
    // The target is chosen in the zones the shared TgtZone$ reader knows (Battlefield, Graveyard,
    // Exile, Stack); any other zone stays manual.
    if (targetSpec->hasTgtZone && !targetZonesSupported(ability)) {
        reasons.append(QStringLiteral("targets:TargetOnly.TgtZone"));
    }
    if (targetSpec->hasRememberTargets && targetSpec->rememberTargets != QLatin1String("True") &&
        targetSpec->rememberTargets != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:TargetOnly.RememberTargets"));
    }
    // `RememberObjects$` keeps this link's own targets: `Targeted` / `ThisTargetedCard` (cards, and the players a
    // player target made) and `TargetedController` (the player whose zone the target is in). Other values name
    // objects the link doesn't hold.
    const QString &objects = targetSpec->rememberObjects;
    const bool untargeted = !targetSpec->hasValidTgts;
    if (targetSpec->hasRememberObjects &&
        (objects != QLatin1String("Targeted") && objects != QLatin1String("ThisTargetedCard") &&
         objects != QLatin1String("TargetedController"))) {
        reasons.append(QStringLiteral("param:TargetOnly.RememberObjects"));
    } else if (targetSpec->hasRememberObjects && ((untargeted && targetSpec->definedIsBareYou) ||
                                                  (untargeted && objects == QLatin1String("TargetedController")))) {
        // A bare `You` with no `ValidTgts$` names a player to pick nothing from: there is nothing to remember. A
        // `Defined$` card is not a target, so there is no targeted controller to remember either.
        reasons.append(QStringLiteral("param:TargetOnly.RememberObjects"));
    }
    // The imprinted set holds cards only: a player target (or a bare `You`) has none to keep.
    const QString &imprints = targetSpec->imprintCards;
    if (targetSpec->hasImprintCards &&
        ((imprints != QLatin1String("Targeted") && imprints != QLatin1String("ThisTargetedCard") &&
          !(imprints == QLatin1String("TargetedSource") && targetSpec->hasValidTgts)) ||
         targetSpec->targetsAnyPlayer || (untargeted && targetSpec->definedIsBareYou))) {
        reasons.append(QStringLiteral("param:TargetOnly.ImprintCards"));
    }
    return reasons;
}

} // namespace

void registerTargetOnlyChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkTargetOnly);
    // checkTargetOnly judges Defined$ against the forms target_only_handler reads; the rest stay manual.
    check.readsDefined = [](const ScriptAbility &, const QString &) { return false; };
    registry.add(QStringLiteral("TargetOnly"), check);
}

} // namespace rules
