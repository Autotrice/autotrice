// Mode$ AbilityCast: a player activated an ability. ValidActivatingPlayer$ is who activated it.
//
// `ValidSA$ Activated.Exhaust` listens for its own event, which exhaust mana abilities raise too.
//
// The other supported forms listen for AbilityActivated, raised for every activated ability the server puts on a stack
// through activateAbility (never a mana ability); ValidCard$ is judged against the ability's source as it was then:
//  - `Activated.Loyalty`, `Activated.Boast`, `Activated.PowerUp`: abilities only a permanent has.
//  - `SpellAbility.!ManaAbility` / `Activated.!ManaAbility`, only with a ValidCard$ that keeps to the battlefield
//    (`inZoneBattlefield` in every alternative): cycling, unearth and the like take other paths and raise no event.
// No ValidSA$, or one that includes mana abilities or reads the cost, keeps the trigger manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

/// Takes `inZoneBattlefield` / `inRealZoneBattlefield` out of every alternative of @p text; @p everywhere says whether
/// each alternative had one.
QString withoutBattlefield(const QString &text, bool &everywhere)
{
    everywhere = !text.trimmed().isEmpty();
    QStringList alternatives;
    for (const QString &raw : text.split(QLatin1Char(','))) {
        const QString part = raw.trimmed();
        const int dot = part.indexOf(QLatin1Char('.'));
        QStringList props = dot < 0 ? QStringList() : part.mid(dot + 1).split(QLatin1Char('+'));
        const qsizetype before = props.size();
        props.removeAll(QStringLiteral("inZoneBattlefield"));
        props.removeAll(QStringLiteral("inRealZoneBattlefield"));
        everywhere = everywhere && props.size() < before;
        const QString type = dot < 0 ? part : part.left(dot);
        alternatives.append(props.isEmpty() ? type : type + QLatin1Char('.') + props.join(QLatin1Char('+')));
    }
    return alternatives.join(QLatin1Char(','));
}

void parseAbilityCast(const ScriptAbility &trigger, TriggerSpec &spec)
{
    const QString ability = trigger.param(QStringLiteral("ValidSA")).trimmed();
    const bool exhaust = ability == QLatin1String("Activated.Exhaust");
    spec.event = exhaust ? TriggerSpec::Event::ExhaustActivated : TriggerSpec::Event::AbilityActivated;
    QSet<QString> known = {"ValidActivatingPlayer", "ValidSA", "Execute", "TriggerZones", "OptionalDecider"};
    if (!exhaust) {
        known.insert(QStringLiteral("ValidCard"));
    }
    eventparams::checkParams(trigger, spec, QStringLiteral("AbilityCast"), known);
    if (eventparams::watchZonesSupported(trigger.param(QStringLiteral("TriggerZones")))) {
        // The event is about a player, so a graveyard or command zone watcher judges it like a permanent.
        spec.unsupported.removeAll(QStringLiteral("trigger-param:AbilityCast.TriggerZones"));
    }
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidActivatingPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:AbilityCast.ValidActivatingPlayer"));
    }
    if (exhaust) {
        return;
    }
    bool battlefield = false;
    const QString card = trigger.param(QStringLiteral("ValidCard")).trimmed();
    const QString selector = withoutBattlefield(card, battlefield);
    spec.activationFromBattlefield = battlefield;
    if (card.contains(QLatin1String("ZoneBattlefield")) && !battlefield) {
        // One alternative keeps to the battlefield and another doesn't: one flag can't say both.
        spec.unsupported.append(QStringLiteral("trigger-param:AbilityCast.ValidCard"));
    }
    spec.validCard = eventparams::cardSelector(card.isEmpty() ? QStringLiteral("Card") : selector, spec,
                                               QStringLiteral("ValidCard"));
    static const QStringList kinds = {"Loyalty", "Boast", "PowerUp"};
    const QString kind = ability.startsWith(QLatin1String("Activated.")) ? ability.mid(10) : QString();
    if (kinds.contains(kind)) {
        spec.activationKind = kind;
    } else if (ability != QLatin1String("SpellAbility.!ManaAbility") &&
               ability != QLatin1String("Activated.!ManaAbility")) {
        spec.unsupported.append(QStringLiteral("trigger-param:AbilityCast.ValidSA"));
    } else if (!battlefield) {
        // Abilities activated from a hand or a graveyard count as well, and not all of them raise the event.
        spec.unsupported.append(QStringLiteral("trigger-param:AbilityCast.ValidSA"));
    }
}

bool exhaustMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.player == TriggerSpec::PlayerFilter::Any ||
           (spec.player == TriggerSpec::PlayerFilter::You) == context.subjectIsController;
}

bool activationMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    // The facts' controller is the player who activated the ability.
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.facts.youControl) {
        return false;
    }
    if (spec.requiresXCost && !context.activationKinds.contains(QStringLiteral("XCost"))) {
        return false;
    }
    if (!spec.activationKind.isEmpty() && !context.activationKinds.contains(spec.activationKind)) {
        return false;
    }
    if (spec.activationFromBattlefield && context.originZone != QLatin1String("table")) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerAbilityCastTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("AbilityCast");
    mode.apis = {QStringLiteral("AbilityCast")};
    mode.parse = parseAbilityCast;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::ExhaustActivated;
    rule.matches = exhaustMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("When an exhaust ability is activated.");
    mode.events.append(rule);
    TriggerEventRule activated;
    activated.event = TriggerSpec::Event::AbilityActivated;
    activated.matches = activationMatches;
    activated.defaultText = QStringLiteral("When an ability is activated.");
    mode.events.append(activated);
    registry.add(mode);
}

} // namespace rules
