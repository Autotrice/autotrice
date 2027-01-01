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
        for (const ScriptAbility &s : face.statics) {
            fresh->abilityGrants.append(AbilityGrant::parse(s, face));
            fresh->abilityChanges.append(AbilityChangeSpec::of(face, s));
            fresh->lifeStatics.append(LifeStatic::parse(s));
            if (s.kind == QLatin1String("Mode") && s.api == QLatin1String("Continuous")) {
                fresh->typeGrants.append(TypeGrant::parse(s, face.svars));
                fresh->ptStatics.append(PtStatic::parse(s, face.svars));
                fresh->colorStatics.append(ColorStatic::parse(s, face.svars));
                fresh->keywordGrantsPlain.append(KeywordGrant::parse(s, face.svars, false));
                fresh->keywordGrantsBattlefield.append(KeywordGrant::parse(s, face.svars, true));
                fresh->loseAbilities.append(LoseAbilitiesStatic::parse(s, face.svars));
            } else {
                fresh->typeGrants.append(TypeGrant{});
                fresh->ptStatics.append(PtStatic{});
                fresh->colorStatics.append(ColorStatic{});
                fresh->keywordGrantsPlain.append(KeywordGrant{});
                fresh->keywordGrantsBattlefield.append(KeywordGrant{});
                fresh->loseAbilities.append(LoseAbilitiesStatic{});
            }
        }
    }
    fresh->abilityFacts = AbilityFacts::ofFace(face);
    fresh->source = face;
    fresh->source.specCache.clear();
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

AbilityFacts cachedAbilityFacts(const CardFace &face)
{
    return parsedSpecsPtr(face)->abilityFacts;
}

} // namespace rules
