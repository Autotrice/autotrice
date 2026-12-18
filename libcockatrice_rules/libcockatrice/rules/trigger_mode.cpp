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

/// Mode$ Attached: a card (an Aura, Equipment or Fortification) became attached to a permanent. ValidSource$ judges
/// the card that attached, ValidTarget$ the permanent it attached to. The server notes the event when an attach
/// really moves the card onto a host (Server_AbstractPlayer::cmdAttachCard), so a manual attach, an Attach or Equip
/// resolve and a card entering attached are all covered.
void parseAttached(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Attached;
    eventparams::checkParams(trigger, spec, QStringLiteral("Attached"),
                             {"ValidSource", "ValidTarget", "Execute", "TriggerZones", "OptionalDecider"});
    const QString source = trigger.param(QStringLiteral("ValidSource")).trimmed();
    if (!source.isEmpty()) {
        spec.anyAttachedSource = false;
        spec.validSource = ValidSelector::parse(source);
        if (!spec.validSource.isSupported()) {
            spec.unsupported.append(QStringLiteral("trigger-valid:") + source);
        }
    }
    const QString target = trigger.param(QStringLiteral("ValidTarget")).trimmed();
    if (!target.isEmpty()) {
        spec.anyAttachedTarget = false;
        spec.validCard = ValidSelector::parse(target);
        if (!spec.validCard.isSupported()) {
            spec.unsupported.append(QStringLiteral("trigger-valid:") + target);
        }
    }
    // "an Aura you control becomes attached to a nonland permanent an opponent controls with mana value less than or
    // equal to that Aura's mana value": comparing the host with the source is not read yet.
    if (trigger.has(QStringLiteral("TargetRelativeToSource"))) {
        spec.unsupported.append(QStringLiteral("trigger-param:Attached.TargetRelativeToSource"));
    }
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
    spec.execute = trigger.param(QStringLiteral("Execute")).trimmed();
}

/// ValidSource$ is judged on the card that attached (`facts`, isSource set when the watcher is that card), ValidTarget$
/// on the host (`attachedTarget`, isSource set when the watcher is the host).
bool attachedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (!spec.anyAttachedSource && spec.validSource.matches(context.facts) != Match::Yes) {
        return false;
    }
    if (!spec.anyAttachedTarget && spec.validCard.matches(context.attachedTarget) != Match::Yes) {
        return false;
    }
    return true;
}

void registerAttachedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Attached");
    mode.apis = {QStringLiteral("Attached")};
    mode.parse = parseAttached;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Attached;
    rule.matches = attachedMatches;
    rule.defaultText = QStringLiteral("Whenever a permanent becomes attached.");
    mode.events.append(rule);
    registry.add(mode);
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
    registerAttachedTrigger(*this);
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
