#include "effect_registry.h"

#include "effects/seek_make_card.h"

namespace rules
{

// API-SMALL-1: declared here, not in effect_registry.h, which an open PR owns (move them next to their siblings later).
void registerDebuffChecks(EffectRegistry &registry);
void registerFlashbackGrantChecks(EffectRegistry &registry);
void registerFogChecks(EffectRegistry &registry);
void registerGoadChecks(EffectRegistry &registry);
void registerCharmMemoryChecks(EffectRegistry &registry);    // CHARM-CHOICE-TAIL
void registerAlterAttributeChecks(EffectRegistry &registry); // ALTER-ATTRIBUTE
void registerMustBlockChecks(EffectRegistry &registry);
void registerLearnChecks(EffectRegistry &registry);
void registerConniveChecks(EffectRegistry &registry);       // API-SMALL-3
void registerDetainChecks(EffectRegistry &registry);        // API-SMALL-4
void registerEndureChecks(EffectRegistry &registry);        // API-SMALL-3
void registerProtectionAllChecks(EffectRegistry &registry); // API-SMALL-3
void registerEachDamageChecks(EffectRegistry &registry);
void registerRemoveFromCombatChecks(EffectRegistry &registry);
void registerRepeatChecks(EffectRegistry &registry); // ALTER-REPEAT
void registerAddPhaseChecks(EffectRegistry &registry); // API-ADD-PHASE

EffectRegistry::EffectRegistry()
{
    // One line per built-in family; each family's checks live in its own file under effects/.
    registerTapUntapChecks(*this);
    registerTapUntapAllChecks(*this);
    registerPhasesChecks(*this);
    registerManaChecks(*this);
    registerProliferateChecks(*this);
    registerDiceChecks(*this);
    registerAmassChecks(*this);
    registerManifestChecks(*this);
    registerProtectionChecks(*this);
    registerZoneAllChecks(*this);
    registerAttachChecks(*this);
    registerExploreChecks(*this);
    registerChooseChecks(*this);
    registerLibraryLookChecks(*this);
    registerDigUntilChecks(*this);
    registerDiscoverChecks(*this);
    registerSeekChecks(*this);
    registerMakeCardChecks(*this);
    registerCascadeChecks(*this);
    registerSetStateChecks(*this);
    registerZoneChecks(*this);
    registerFixedTokensChecks(*this);
    registerGainControlChecks(*this);
    registerFightChecks(*this);
    registerTargetOnlyChecks(*this);
    registerEffectStaticChecks(*this);
    registerFlashbackGrantChecks(*this);
    registerDelayedTriggerChecks(*this);
    registerRegenerateChecks(*this);
    registerPreventDamageChecks(*this);
    registerAnimateChecks(*this);
    registerCounterPickChecks(*this);
    registerCounterDefinedChecks(*this);
    registerMultiplyCounterChecks(*this);
    registerCopyPermanentChecks(*this);
    registerCopySpellChecks(*this);
    registerChangeTargetsChecks(*this);
    registerImmediateTriggerChecks(*this);
    registerAttackExertChecks(*this);
    registerPlayChecks(*this);
    registerRepeatEachChecks(*this);
    registerRepeatChecks(*this);
    registerBranchChecks(*this);
    registerShuffleChecks(*this);
    registerDiscardUnlessChecks(*this);
    registerPeekAndRevealChecks(*this);
    registerRearrangeTopChecks(*this);
    registerLifeEndChecks(*this);
    registerVentureChecks(*this);
    registerDebuffChecks(*this);
    registerFogChecks(*this);
    registerGoadChecks(*this);
    registerCharmMemoryChecks(*this);
    registerExtraTurnChecks(*this);
    registerAlterAttributeChecks(*this); // ALTER-ATTRIBUTE
    registerMustBlockChecks(*this);
    registerConniveChecks(*this);       // API-SMALL-3
    registerDetainChecks(*this);        // API-SMALL-4
    registerEndureChecks(*this);        // API-SMALL-3
    registerProtectionAllChecks(*this); // API-SMALL-3
    registerLearnChecks(*this);
    registerEachDamageChecks(*this);
    registerRemoveFromCombatChecks(*this);
    registerAddPhaseChecks(*this); // API-ADD-PHASE
}

EffectRegistry &EffectRegistry::instance()
{
    static EffectRegistry registry;
    return registry;
}

void EffectRegistry::add(const QString &api, EffectCheck check)
{
    checks.insert(api, std::move(check));
}

void EffectRegistry::remove(const QString &api)
{
    checks.remove(api);
}

const EffectCheck *EffectRegistry::find(const QString &api) const
{
    const auto it = checks.constFind(api);
    return it == checks.constEnd() ? nullptr : &it.value();
}

QStringList EffectRegistry::apis() const
{
    return checks.keys();
}

} // namespace rules
