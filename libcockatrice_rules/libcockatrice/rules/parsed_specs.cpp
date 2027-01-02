// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "parsed_specs.h"

#include "effect_registry.h"
#include "script_support.h"

#include <QReadLocker>
#include <QReadWriteLock>
#include <QWriteLocker>
#include <functional>

namespace rules
{

namespace
{
bool specsMatchFace(const std::shared_ptr<const ParsedSpecs> &slot, const CardFace &face)
{
    return slot && slot->registryGeneration == EffectRegistry::instance().generation() &&
           sameFaceContent(slot->source, face);
}

/// Index of @p line within @p list when it is one of its elements (same address), else -1.
int indexIn(const QList<ScriptAbility> &list, const ScriptAbility &line)
{
    if (list.isEmpty()) {
        return -1;
    }
    const ScriptAbility *base = list.constData();
    const ScriptAbility *ptr = &line;
    const std::less<const ScriptAbility *> less;
    if (less(ptr, base) || !less(ptr, base + list.size())) {
        return -1;
    }
    return int(ptr - base);
}

/// Index of @p line within @p list by pointer identity first, then by exact value match (handles copies made by
/// helpers like liveStaticsOf).
int indexInOrEqual(const QList<ScriptAbility> &list, const ScriptAbility &line)
{
    if (const int direct = indexIn(list, line); direct >= 0) {
        return direct;
    }
    for (int i = 0; i < list.size(); ++i) {
        const ScriptAbility &entry = list.at(i);
        if (entry.kind == line.kind && entry.api == line.api && entry.params == line.params) {
            return i;
        }
    }
    return -1;
}

/// Parses every line of @p face. Runs with no lock held: a parse reaches checkSupport and memoryUseOf, which take
/// their own locks, and a cold parse must not stall every other game thread.
std::shared_ptr<const ParsedSpecs> build(const CardFace &face)
{
    auto fresh = std::make_shared<ParsedSpecs>();
    // Read before parsing, so a registration made meanwhile leaves these specs stale rather than current.
    fresh->registryGeneration = EffectRegistry::instance().generation();
    fresh->triggers.reserve(face.triggers.size());
    for (const ScriptAbility &t : face.triggers) {
        TriggerSpec spec = TriggerSpec::parse(t);
        // Bookkeeping with nothing to run (the leaver's imprints die with the old object): never an offer.
        if (spec.unsupported.isEmpty() && !spec.staticCleanup && selfLeaveClearsImprintTrigger(face, t)) {
            spec.staticCleanup = true;
        }
        fresh->triggers.append(std::move(spec));
    }
    fresh->replacements.reserve(face.replacements.size());
    for (const ScriptAbility &r : face.replacements) {
        fresh->replacements.append(ReplacementSpec::parse(face, r));
    }
    const auto storeSparse = [](qsizetype size, auto &list, qsizetype index, auto &&value) {
        if (list.isEmpty()) {
            list.resize(size);
        }
        list[index] = std::forward<decltype(value)>(value);
    };
    const qsizetype abilityCount = face.abilities.size();
    for (qsizetype i = 0; i < abilityCount; ++i) {
        const ScriptAbility &ab = face.abilities.at(i);
        if (ab.kind == QLatin1String("AB") && ab.has(QStringLiteral("Cost"))) {
            Cost cost = Cost::parse(ab.param(QStringLiteral("Cost")));
            if (ab.api != QLatin1String("Mana") && ab.api != QLatin1String("ManaReflected") && cost.tap) {
                fresh->hasNonManaTapAbility = true;
            }
            storeSparse(abilityCount, fresh->abilityCosts, i, std::move(cost));
        }
    }
    const qsizetype staticCount = face.statics.size();
    if (staticCount > 0) {
        fresh->typeGrants.reserve(staticCount);
        fresh->ptStatics.reserve(staticCount);
        fresh->colorStatics.reserve(staticCount);
        fresh->lifeStatics.reserve(staticCount);
        fresh->keywordGrantsPlain.reserve(staticCount);
        fresh->keywordGrantsBattlefield.reserve(staticCount);
        fresh->loseAbilities.reserve(staticCount);
        fresh->abilityGrants.reserve(staticCount);
        fresh->abilityChanges.reserve(staticCount);
        const auto storeStatic = [staticCount, &storeSparse](auto &list, qsizetype index, auto &&value) {
            storeSparse(staticCount, list, index, std::forward<decltype(value)>(value));
        };
        for (qsizetype i = 0; i < staticCount; ++i) {
            const ScriptAbility &s = face.statics.at(i);
            fresh->abilityGrants.append(AbilityGrant::parse(s, face));
            fresh->abilityChanges.append(AbilityChangeSpec::of(face, s));
            fresh->lifeStatics.append(LifeStatic::parse(s));
            const bool isMode = s.kind == QLatin1String("Mode");
            const bool isContinuous = isMode && s.api == QLatin1String("Continuous");
            if (isContinuous) {
                fresh->typeGrants.append(TypeGrant::parse(s, face.svars));
                fresh->ptStatics.append(PtStatic::parse(s, face.svars));
                fresh->colorStatics.append(ColorStatic::parse(s, face.svars));
                fresh->keywordGrantsPlain.append(KeywordGrant::parse(s, face.svars, false));
                fresh->keywordGrantsBattlefield.append(KeywordGrant::parse(s, face.svars, true));
                fresh->loseAbilities.append(LoseAbilitiesStatic::parse(s, face.svars));
                if (s.has(QStringLiteral("RemoveKeyword")) || s.has(QStringLiteral("CantHaveKeyword"))) {
                    if (KeywordRemoval spec = KeywordRemoval::parse(s); spec.present) {
                        storeStatic(fresh->keywordRemovals, i, std::move(spec));
                    }
                }
                if (s.has(QStringLiteral("SetName"))) {
                    if (NameStatic spec = NameStatic::parse(s); spec.present) {
                        storeStatic(fresh->nameStatics, i, std::move(spec));
                    }
                }
                if (s.has(QStringLiteral("Goad"))) {
                    if (GoadStatic spec = GoadStatic::parse(s, face.svars); spec.present) {
                        storeStatic(fresh->goadStatics, i, std::move(spec));
                    }
                }
            } else {
                fresh->typeGrants.append(TypeGrant{});
                fresh->ptStatics.append(PtStatic{});
                fresh->colorStatics.append(ColorStatic{});
                fresh->keywordGrantsPlain.append(KeywordGrant{});
                fresh->keywordGrantsBattlefield.append(KeywordGrant{});
                fresh->loseAbilities.append(LoseAbilitiesStatic{});
            }
            if (s.api == QLatin1String("Continuous") && s.has(QStringLiteral("AddColor"))) {
                if (AddColorStatic spec = AddColorStatic::parse(s, face.svars); spec.present) {
                    storeStatic(fresh->addColorStatics, i, std::move(spec));
                }
            }
            if (isMode && (s.api != QLatin1String("Continuous") || s.has(QStringLiteral("AddHiddenKeyword")) ||
                           s.has(QStringLiteral("DeclaresAttackers")) || s.has(QStringLiteral("DeclaresBlockers")))) {
                CombatRestriction noSvars = CombatRestriction::parse(s);
                if (noSvars.kind != CombatRestriction::None || !noSvars.reasons.isEmpty()) {
                    storeStatic(fresh->combatRestrictionsNoSvars, i, std::move(noSvars));
                    storeStatic(fresh->combatRestrictions, i, CombatRestriction::parse(s, face.svars));
                }
            }
            if (isMode) {
                if (s.api == QLatin1String("CantDraw")) {
                    if (CantDrawStatic spec = CantDrawStatic::parse(s); spec.present) {
                        storeStatic(fresh->cantDraws, i, std::move(spec));
                    }
                } else if (s.api == QLatin1String("DrawFromBottom")) {
                    if (DrawFromBottomStatic spec = DrawFromBottomStatic::parse(s); spec.present) {
                        storeStatic(fresh->drawFromBottoms, i, std::move(spec));
                    }
                } else if (s.api == QLatin1String("CantSacrifice") || s.api == QLatin1String("CantExile")) {
                    if (CantSacrificeStatic spec = CantSacrificeStatic::parse(s); spec.present) {
                        storeStatic(fresh->cantSacrifices, i, std::move(spec));
                    }
                } else if (s.api == QLatin1String("CantPhaseIn") || s.api == QLatin1String("CantPhaseOut")) {
                    if (CantPhaseStatic spec = CantPhaseStatic::parse(s); spec.present) {
                        storeStatic(fresh->cantPhases, i, std::move(spec));
                    }
                } else if (s.api == QLatin1String("CantPutCounter")) {
                    if (CantPutCounterStatic spec = CantPutCounterStatic::parse(s); spec.present) {
                        storeStatic(fresh->cantPutCounters, i, std::move(spec));
                    }
                } else if (s.api == QLatin1String("CantBecomeMonarch")) {
                    if (CantBecomeMonarchStatic spec = CantBecomeMonarchStatic::parse(s); spec.present) {
                        storeStatic(fresh->cantBecomeMonarchs, i, std::move(spec));
                    }
                } else if (s.api == QLatin1String("CantBeCopied")) {
                    if (CantBeCopiedStatic spec = CantBeCopiedStatic::parse(s); spec.present) {
                        storeStatic(fresh->cantBeCopieds, i, std::move(spec));
                    }
                } else if (s.api == QLatin1String("CantDiscard")) {
                    if (CantDiscardStatic spec = CantDiscardStatic::parse(s); spec.present) {
                        storeStatic(fresh->cantDiscards, i, std::move(spec));
                    }
                } else if (s.api == QLatin1String("IgnoreLegendRule")) {
                    if (IgnoreLegendRuleStatic spec = IgnoreLegendRuleStatic::parse(s); spec.present) {
                        storeStatic(fresh->ignoreLegendRules, i, std::move(spec));
                    }
                }
            }
            if (s.api.contains(QLatin1String("CantCrew"))) {
                if (CantModeCardStatic spec = CantModeCardStatic::parse(s, QLatin1String("CantCrew")); spec.present) {
                    storeStatic(fresh->cantCrews, i, std::move(spec));
                }
            }
            if (s.api.contains(QLatin1String("CantTransform"))) {
                if (CantModeCardStatic spec = CantModeCardStatic::parse(s, QLatin1String("CantTransform"));
                    spec.present) {
                    storeStatic(fresh->cantTransforms, i, std::move(spec));
                }
            }
        }
    }
    fresh->abilityFacts = AbilityFacts::ofFace(face);
    fresh->source = copyFaceContent(face);
    return fresh;
}

std::shared_ptr<const ParsedSpecs> parsedSpecsPtr(const CardFace &face)
{
    {
        QReadLocker locker(&specCacheLock());
        if (specsMatchFace(face.specCache.parsed, face)) {
            return face.specCache.parsed;
        }
    }
    std::shared_ptr<const ParsedSpecs> fresh = build(face);
    QWriteLocker locker(&specCacheLock());
    std::shared_ptr<const ParsedSpecs> &slot = face.specCache.parsed;
    // Another thread may have parsed the same face meanwhile: keep its copy, so every caller shares one.
    if (!specsMatchFace(slot, face)) {
        slot = std::move(fresh);
    }
    return slot;
}
} // namespace

std::shared_ptr<const ParsedSpecs> parsedSpecs(const CardFace &face)
{
    return parsedSpecsPtr(face);
}

TriggerSpec cachedTriggerSpec(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexIn(face.triggers, line);
    if (index < 0) {
        return TriggerSpec::parse(line);
    }
    TriggerSpec spec = parsedSpecsPtr(face)->triggers.at(index);
    // An as-enters cost line (`Static$ True`, pays a Cost$, puts counters on itself) is an ordinary enters offer.
    if (spec.staticCleanup && staticEntersCostTrigger(face, line)) {
        spec.staticCleanup = false;
    }
    return spec;
}

ReplacementSpec cachedReplacementSpec(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexIn(face.replacements, line);
    return index >= 0 ? parsedSpecsPtr(face)->replacements.at(index) : ReplacementSpec::parse(face, line);
}

TypeGrant cachedTypeGrant(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.statics, line);
    return index >= 0 ? parsedSpecsPtr(face)->typeGrants.at(index) : TypeGrant::parse(line, face.svars);
}

PtStatic cachedPtStatic(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.statics, line);
    return index >= 0 ? parsedSpecsPtr(face)->ptStatics.at(index) : PtStatic::parse(line, face.svars);
}

ColorStatic cachedColorStatic(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.statics, line);
    return index >= 0 ? parsedSpecsPtr(face)->colorStatics.at(index) : ColorStatic::parse(line, face.svars);
}

LifeStatic cachedLifeStatic(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.statics, line);
    return index >= 0 ? parsedSpecsPtr(face)->lifeStatics.at(index) : LifeStatic::parse(line);
}

KeywordGrant cachedKeywordGrant(const CardFace &face, const ScriptAbility &line, bool battlefieldStatic)
{
    const int index = indexInOrEqual(face.statics, line);
    if (index < 0) {
        return KeywordGrant::parse(line, face.svars, battlefieldStatic);
    }
    const std::shared_ptr<const ParsedSpecs> specs = parsedSpecsPtr(face);
    return battlefieldStatic ? specs->keywordGrantsBattlefield.at(index) : specs->keywordGrantsPlain.at(index);
}

LoseAbilitiesStatic cachedLoseAbilitiesStatic(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.statics, line);
    return index >= 0 ? parsedSpecsPtr(face)->loseAbilities.at(index) : LoseAbilitiesStatic::parse(line, face.svars);
}

AbilityGrant cachedAbilityGrant(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.statics, line);
    return index >= 0 ? parsedSpecsPtr(face)->abilityGrants.at(index) : AbilityGrant::parse(line, face);
}

std::shared_ptr<const AbilityChangeSpec> cachedAbilityChange(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.statics, line);
    return index >= 0 ? parsedSpecsPtr(face)->abilityChanges.at(index) : AbilityChangeSpec::of(face, line);
}

template <class T, class Parse>
T cachedSparseStatic(const CardFace &face,
                     const ScriptAbility &line,
                     const QList<T> ParsedSpecs::*member,
                     Parse &&parse)
{
    const int index = indexInOrEqual(face.statics, line);
    if (index < 0) {
        return parse();
    }
    const std::shared_ptr<const ParsedSpecs> specs = parsedSpecsPtr(face);
    const QList<T> &list = (*specs).*member;
    return list.isEmpty() ? T{} : list.at(index);
}

CombatRestriction cachedCombatRestriction(const CardFace &face, const ScriptAbility &line, bool withSvars)
{
    const auto member = withSvars ? &ParsedSpecs::combatRestrictions : &ParsedSpecs::combatRestrictionsNoSvars;
    return cachedSparseStatic(face, line, member, [&] {
        return withSvars ? CombatRestriction::parse(line, face.svars) : CombatRestriction::parse(line);
    });
}

KeywordRemoval cachedKeywordRemoval(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::keywordRemovals, [&] { return KeywordRemoval::parse(line); });
}

NameStatic cachedNameStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::nameStatics, [&] { return NameStatic::parse(line); });
}

GoadStatic cachedGoadStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::goadStatics,
                              [&] { return GoadStatic::parse(line, face.svars); });
}

AddColorStatic cachedAddColorStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::addColorStatics,
                              [&] { return AddColorStatic::parse(line, face.svars); });
}

CantDrawStatic cachedCantDrawStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::cantDraws, [&] { return CantDrawStatic::parse(line); });
}

DrawFromBottomStatic cachedDrawFromBottomStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::drawFromBottoms,
                              [&] { return DrawFromBottomStatic::parse(line); });
}

CantSacrificeStatic cachedCantSacrificeStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::cantSacrifices,
                              [&] { return CantSacrificeStatic::parse(line); });
}

CantPhaseStatic cachedCantPhaseStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::cantPhases, [&] { return CantPhaseStatic::parse(line); });
}

CantPutCounterStatic cachedCantPutCounterStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::cantPutCounters,
                              [&] { return CantPutCounterStatic::parse(line); });
}

CantBecomeMonarchStatic cachedCantBecomeMonarchStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::cantBecomeMonarchs,
                              [&] { return CantBecomeMonarchStatic::parse(line); });
}

CantBeCopiedStatic cachedCantBeCopiedStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::cantBeCopieds, [&] { return CantBeCopiedStatic::parse(line); });
}

CantDiscardStatic cachedCantDiscardStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::cantDiscards, [&] { return CantDiscardStatic::parse(line); });
}

IgnoreLegendRuleStatic cachedIgnoreLegendRuleStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::ignoreLegendRules,
                              [&] { return IgnoreLegendRuleStatic::parse(line); });
}

CantModeCardStatic cachedCantCrewStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::cantCrews,
                              [&] { return CantModeCardStatic::parse(line, QLatin1String("CantCrew")); });
}

CantModeCardStatic cachedCantTransformStatic(const CardFace &face, const ScriptAbility &line)
{
    return cachedSparseStatic(face, line, &ParsedSpecs::cantTransforms,
                              [&] { return CantModeCardStatic::parse(line, QLatin1String("CantTransform")); });
}

AbilityFacts cachedAbilityFacts(const CardFace &face)
{
    return parsedSpecsPtr(face)->abilityFacts;
}

bool cachedHasNonManaTapAbility(const CardFace &face)
{
    return parsedSpecsPtr(face)->hasNonManaTapAbility;
}

Cost cachedAbilityCost(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.abilities, line);
    if (index < 0 || line.kind != QLatin1String("AB")) {
        return Cost::parse(line.param(QStringLiteral("Cost")));
    }
    const std::shared_ptr<const ParsedSpecs> specs = parsedSpecsPtr(face);
    return specs->abilityCosts.isEmpty() ? Cost{} : specs->abilityCosts.at(index);
}

} // namespace rules
