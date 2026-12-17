#include "trigger_mode.h"

#include <utility>

namespace rules
{

TriggerModeRegistry::TriggerModeRegistry()
{
    // One line per mode; each mode's parsing and matching live in its own file under triggers/.
    registerChangesZoneTrigger(*this);
    registerPhaseTrigger(*this);
    registerAttacksTrigger(*this);
    registerAttackersDeclaredTrigger(*this);
    registerAttackerBlockedTrigger(*this);
    registerAttackerBlockedByCreatureTrigger(*this);
    registerAttackerUnblockedTrigger(*this);
    registerSpellCastTrigger(*this);
    registerDamageDoneTrigger(*this);
    registerDrawnTrigger(*this);
    registerTapsTrigger(*this);
    registerUntapsTrigger(*this);
    registerLifeGainedTrigger(*this);
    registerLifeLostTrigger(*this);
    registerFinalChapterTrigger(*this);
    registerBecomesTargetTrigger(*this);
    registerChangesZoneAllTrigger(*this);
    registerDiscardedTrigger(*this);
    registerCycledTrigger(*this);
    registerAbilityCastTrigger(*this);
    registerBlocksTrigger(*this);
    registerSacrificedTrigger(*this);
    registerTapsForManaTrigger(*this);
    registerTurnFaceUpTrigger(*this);
    registerUnlockDoorTrigger(*this);
    registerCommitCrimeTrigger(*this);
    registerFullyUnlockTrigger(*this);
    registerBecomeMonstrousTrigger(*this);
    registerAlwaysTrigger(*this);
    registerLibraryLookTriggers(*this);
    registerLandPlayedTrigger(*this);
    registerCounterAddedOnceTrigger(*this);
    registerRingTemptsTrigger(*this);
    registerTransformedTrigger(*this);
    registerCounterAddedTrigger(*this);
    registerClashedTrigger(*this);
    registerRolledDieTrigger(*this);
    registerFlippedCoinTrigger(*this);
    registerExploitedTrigger(*this);
    registerTokenCreatedTriggers(*this);
    registerManaExpendTrigger(*this);
}

TriggerModeRegistry &TriggerModeRegistry::instance()
{
    static TriggerModeRegistry registry;
    return registry;
}

void TriggerModeRegistry::add(TriggerMode mode)
{
    entries.append(std::move(mode));
}

const TriggerMode *TriggerModeRegistry::find(const QString &api) const
{
    for (const TriggerMode &mode : entries) {
        if (mode.apis.contains(api)) {
            return &mode;
        }
    }
    return nullptr;
}

const TriggerEventRule *TriggerModeRegistry::ruleFor(TriggerSpec::Event event) const
{
    for (const TriggerMode &mode : entries) {
        for (const TriggerEventRule &rule : mode.events) {
            if (rule.event == event) {
                return &rule;
            }
        }
    }
    return nullptr;
}

} // namespace rules
