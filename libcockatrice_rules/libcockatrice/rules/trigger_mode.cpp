#include "trigger_mode.h"

#include "triggers/event_params.h"

#include <utility>

namespace rules
{

namespace
{

/// Mode$ DungeonCompleted: a player completed a dungeon. ValidPlayer$ names who (You, Opponent or any player, the
/// default). TriggerZones$ lets a graveyard or command zone card watch too (Dungeon Crawler waits in a graveyard).
/// The venture handler notes the event once per completion, after the dungeon left and the completed list got the
/// name, so the trigger sees the new state.
void parseDungeonCompleted(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::DungeonCompleted;
    eventparams::checkParams(trigger, spec, QStringLiteral("DungeonCompleted"),
                             {"ValidPlayer", "Execute", "TriggerZones", "OptionalDecider"});
    if (eventparams::watchZonesSupported(trigger.param(QStringLiteral("TriggerZones")))) {
        spec.unsupported.removeAll(QStringLiteral("trigger-param:DungeonCompleted.TriggerZones"));
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:DungeonCompleted.TriggerZones"));
    }
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:DungeonCompleted.ValidPlayer"));
    }
}

bool dungeonCompletedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.player == TriggerSpec::PlayerFilter::Any ||
           (spec.player == TriggerSpec::PlayerFilter::You) == context.subjectIsController;
}

void registerDungeonCompletedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("DungeonCompleted");
    mode.apis = {QStringLiteral("DungeonCompleted")};
    mode.parse = parseDungeonCompleted;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::DungeonCompleted;
    rule.matches = dungeonCompletedMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("Whenever a player completes a dungeon.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace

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
    registerDungeonCompletedTrigger(*this);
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
