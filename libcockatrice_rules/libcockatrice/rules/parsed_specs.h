// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PARSED_SPECS_H
#define COCKATRICE_RULES_PARSED_SPECS_H

#include "ability_change.h"
#include "ability_facts.h"
#include "ability_grant.h"
#include "cant_action_static.h"
#include "card_script.h"
#include "combat_restriction.h"
#include "goad_static.h"
#include "keyword_grant.h"
#include "life_static.h"
#include "lose_abilities.h"
#include "mana_ability.h"
#include "pt_static.h"
#include "replacement_spec.h"
#include "static_condition.h"
#include "trigger_spec.h"

#include <QList>
#include <memory>

namespace rules
{

/// The `T:`, `R:` and `S:` lines of one CardFace in parsed form, in the order of CardFace::triggers,
/// CardFace::replacements and CardFace::statics. Built the first time a face is asked for and kept on the face, so
/// per-command watcher, replacement and static scans do not parse the same strings again.
///
/// The specs keep a copy of the face they were read from and are rebuilt once sameFaceContent() says the face no longer
/// matches it (any edit to any line, not only one that changes how many lines there are) or once
/// EffectRegistry::generation() moves. A copy of a CardFace shares the specs until it is edited.
struct ParsedSpecs
{
    QList<TriggerSpec> triggers;
    QList<ReplacementSpec> replacements;
    QList<TypeGrant> typeGrants;
    QList<PtStatic> ptStatics;
    QList<ColorStatic> colorStatics;
    QList<LifeStatic> lifeStatics; ///< one per static line, parsed from every line
    QList<KeywordGrant> keywordGrantsPlain;
    QList<KeywordGrant> keywordGrantsBattlefield;
    QList<LoseAbilitiesStatic> loseAbilities;
    QList<AbilityGrant> abilityGrants;
    QList<std::shared_ptr<const AbilityChangeSpec>> abilityChanges; ///< null for a line that changes no abilities
    /// Sparse per-face caches (empty unless at least one static line on the face matches the mode/key).
    QList<CombatRestriction> combatRestrictions;
    QList<CombatRestriction> combatRestrictionsNoSvars;
    QList<KeywordRemoval> keywordRemovals;
    QList<NameStatic> nameStatics;
    QList<GoadStatic> goadStatics;
    QList<AddColorStatic> addColorStatics;
    QList<CantDrawStatic> cantDraws;
    QList<DrawFromBottomStatic> drawFromBottoms;
    QList<CantSacrificeStatic> cantSacrifices;
    QList<CantPhaseStatic> cantPhases;
    QList<CantPutCounterStatic> cantPutCounters;
    QList<CantBecomeMonarchStatic> cantBecomeMonarchs;
    QList<CantBeCopiedStatic> cantBeCopieds;
    QList<CantDiscardStatic> cantDiscards;
    QList<IgnoreLegendRuleStatic> ignoreLegendRules;
    QList<CantModeCardStatic> cantCrews;
    QList<CantModeCardStatic> cantTransforms;
    QList<Cost> abilityCosts;
    bool hasNonManaTapAbility = false;
    AbilityFacts abilityFacts; ///< AbilityFacts::ofFace
    CardFace source;           ///< the face these specs were read from (shares its data while the face is not edited)
    quint64 registryGeneration = 0; ///< EffectRegistry::generation() when they were read
};

/// The parsed lines of @p face. Safe from several game threads. The pointer keeps the specs alive on its own: a
/// rebuild after the face changes replaces the face's copy but never frees one a caller still holds.
std::shared_ptr<const ParsedSpecs> parsedSpecs(const CardFace &face);

/// TriggerSpec::parse(@p line) for a line that is an element of face.triggers, served from the cache; any other
/// ScriptAbility is parsed directly. The pointer keeps the cache entry alive across rebuilds (#4650).
std::shared_ptr<const TriggerSpec> cachedTriggerSpec(const CardFace &face, const ScriptAbility &line);
/// ReplacementSpec::parse(@p face, @p line), likewise.
ReplacementSpec cachedReplacementSpec(const CardFace &face, const ScriptAbility &line);
/// Static parsers for a line matching an element of face.statics, served from the cache; any other ScriptAbility
/// (e.g. a Station-granted or Effect static) is parsed directly. Returned pointers keep the cache entry alive across
/// rebuilds (#4650) and are non-null (sparse misses point to an immortal empty instance).
std::shared_ptr<const TypeGrant> cachedTypeGrant(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const PtStatic> cachedPtStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const ColorStatic> cachedColorStatic(const CardFace &face, const ScriptAbility &line);
/// Small value type (40 B): returned by value to avoid refcount traffic.
LifeStatic cachedLifeStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const KeywordGrant>
cachedKeywordGrant(const CardFace &face, const ScriptAbility &line, bool battlefieldStatic = false);
std::shared_ptr<const LoseAbilitiesStatic> cachedLoseAbilitiesStatic(const CardFace &face, const ScriptAbility &line);
/// AbilityGrant::parse(@p line, @p face), likewise.
std::shared_ptr<const AbilityGrant> cachedAbilityGrant(const CardFace &face, const ScriptAbility &line);
/// AbilityChangeSpec::of(@p face, @p line), likewise: null for a line that changes no abilities.
std::shared_ptr<const AbilityChangeSpec> cachedAbilityChange(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const CombatRestriction>
cachedCombatRestriction(const CardFace &face, const ScriptAbility &line, bool withSvars = true);
std::shared_ptr<const KeywordRemoval> cachedKeywordRemoval(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const NameStatic> cachedNameStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const GoadStatic> cachedGoadStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const AddColorStatic> cachedAddColorStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const CantDrawStatic> cachedCantDrawStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const DrawFromBottomStatic> cachedDrawFromBottomStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const CantSacrificeStatic> cachedCantSacrificeStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const CantPhaseStatic> cachedCantPhaseStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const CantPutCounterStatic> cachedCantPutCounterStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const CantBecomeMonarchStatic> cachedCantBecomeMonarchStatic(const CardFace &face,
                                                                             const ScriptAbility &line);
std::shared_ptr<const CantBeCopiedStatic> cachedCantBeCopiedStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const CantDiscardStatic> cachedCantDiscardStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const IgnoreLegendRuleStatic> cachedIgnoreLegendRuleStatic(const CardFace &face,
                                                                           const ScriptAbility &line);
std::shared_ptr<const CantModeCardStatic> cachedCantCrewStatic(const CardFace &face, const ScriptAbility &line);
std::shared_ptr<const CantModeCardStatic> cachedCantTransformStatic(const CardFace &face, const ScriptAbility &line);
/// True when @p face has an `AB$` ability other than `Mana` / `ManaReflected` whose `Cost$` contains `T`.
bool cachedHasNonManaTapAbility(const CardFace &face);
/// Cost::parse(@p line.param("Cost")) for an `AB$` element of face.abilities, served from the cache.
std::shared_ptr<const Cost> cachedAbilityCost(const CardFace &face, const ScriptAbility &line);

/// AbilityFacts::ofFace(@p face), served from the cache. Small value type (48 B).
AbilityFacts cachedAbilityFacts(const CardFace &face);

} // namespace rules

#endif
