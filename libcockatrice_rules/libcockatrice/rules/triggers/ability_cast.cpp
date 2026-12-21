// Mode$ AbilityCast: a player activated an ability. ValidActivatingPlayer$ is who activated it.
//
// `ValidSA$ Activated.Exhaust` listens for its own event, which exhaust mana abilities raise too.
//
// The other supported forms listen for AbilityActivated, raised for every activated ability the server puts on a stack
// (activateAbility, cycling, unearth); ValidCard$ is judged against the ability's source as it was then:
//  - `Activated.Loyalty`, `Activated.Boast`, `Activated.PowerUp`: abilities only a permanent has.
//  - `SpellAbility.!ManaAbility` / `Activated.!ManaAbility`, from any zone, optionally with `hasTapCost` /
//    `!hasTapCost`, `Exhaust`, `SacrificedToPay` or `CountersRemovedToPayGE2` (read from the cost as written).
//  - `Activated.hasTapCost` / `Activated.!hasTapCost` and no ValidSA$ at all: mana abilities count too, and the server
//    raises the event for them from the tap (kind "ManaAbility"), in the same undo unit.
// A ValidSA$ the server can't read keeps the trigger manual.

#include "../trigger_mode.h"
#include "../trigger_spellcast.h"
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

/// `ValidSAonCard$ Activated[.YouCtrl|.OppCtrl]`: Forge matches the ability against the card it is on, so `YouCtrl`
/// compares the activator with that card's controller (not the watcher's). One alternative; anything else is manual.
void parseSAonCard(const QString &text, TriggerSpec &spec)
{
    const QString part = text.trimmed();
    const int dot = part.indexOf(QLatin1Char('.'));
    const QString base = dot < 0 ? part : part.left(dot);
    int control = 0;
    bool valid = base == QLatin1String("Activated") && !part.contains(QLatin1Char(','));
    for (const QString &prop : dot < 0 ? QStringList() : part.mid(dot + 1).split(QLatin1Char('+'))) {
        if (prop == QLatin1String("YouCtrl") && control == 0) {
            control = 1;
        } else if (prop == QLatin1String("OppCtrl") && control == 0) {
            control = -1;
        } else {
            valid = false;
        }
    }
    if (valid) {
        spec.activationSourceController = control; // bare `Activated`: any controller
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:AbilityCast.ValidSAonCard"));
    }
}

void parseAbilityCast(const ScriptAbility &trigger, TriggerSpec &spec)
{
    const QString ability = trigger.param(QStringLiteral("ValidSA")).trimmed();
    const bool exhaust = ability == QLatin1String("Activated.Exhaust");
    spec.event = exhaust ? TriggerSpec::Event::ExhaustActivated : TriggerSpec::Event::AbilityActivated;
    QSet<QString> known = {"ValidActivatingPlayer", "ValidSA", "Execute", "TriggerZones", "OptionalDecider"};
    if (!exhaust) {
        known.unite({QStringLiteral("ValidCard"), QStringLiteral("ValidSAonCard"), QStringLiteral("HasXManaCost"),
                     QStringLiteral("TargetsValid"), QStringLiteral("IsSingleTarget")});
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
    static const QStringList alsoKinds = {"Exhaust", "SacrificedToPay", "CountersRemovedToPayGE2"};
    // `Activated[.<props>]` / `SpellAbility.<props>`: a kind, `!ManaAbility`, `hasTapCost` / `!hasTapCost`, a few cost
    // facts and who controls the ability (`YouCtrl` / `OppCtrl`, the activating player, narrowing
    // ValidActivatingPlayer$) are judged; any other prop stays manual. No ValidSA$ at all means any ability, mana
    // abilities included (Forge's default).
    const int dot = ability.indexOf(QLatin1Char('.'));
    const QString base = dot < 0 ? ability : ability.left(dot);
    QString kind;
    bool notMana = false;
    int tapCost = 0;
    QStringList also;
    bool valid = ability.isEmpty() || base == QLatin1String("Activated") || base == QLatin1String("SpellAbility");
    TriggerSpec::PlayerFilter controller = TriggerSpec::PlayerFilter::Any;
    for (const QString &prop : dot < 0 ? QStringList() : ability.mid(dot + 1).split(QLatin1Char('+'))) {
        if (kinds.contains(prop) && base == QLatin1String("Activated") && kind.isEmpty()) {
            kind = prop;
        } else if (alsoKinds.contains(prop) && !also.contains(prop)) {
            also.append(prop);
        } else if (prop == QLatin1String("!ManaAbility")) {
            notMana = true;
        } else if (prop == QLatin1String("hasTapCost") || prop == QLatin1String("!hasTapCost")) {
            valid = valid && tapCost == 0;
            tapCost = prop == QLatin1String("hasTapCost") ? 1 : -1;
        } else if (prop == QLatin1String("YouCtrl") || prop == QLatin1String("OppCtrl")) {
            controller =
                prop == QLatin1String("YouCtrl") ? TriggerSpec::PlayerFilter::You : TriggerSpec::PlayerFilter::Opponent;
        } else {
            valid = false;
        }
    }
    if (valid && controller != TriggerSpec::PlayerFilter::Any) {
        if (spec.player == TriggerSpec::PlayerFilter::Any || spec.player == controller) {
            spec.player = controller;
        } else {
            valid = false; // ValidActivatingPlayer$ and the prop disagree
        }
    }
    if (valid && !kind.isEmpty()) {
        spec.activationKind = kind;
        spec.activationTapCost = tapCost;
        spec.activationAlsoKinds = also;
    } else if (valid && ability.isEmpty()) {
        spec.activationIncludesMana = true;
    } else if (valid && notMana) {
        spec.activationTapCost = tapCost;
        spec.activationAlsoKinds = also;
    } else if (valid && base == QLatin1String("SpellAbility")) {
        // Bare `SpellAbility[.YouCtrl|.OppCtrl]`: a spell ability is never a mana ability.
        spec.activationTapCost = tapCost;
        spec.activationAlsoKinds = also;
    } else if (valid && base == QLatin1String("Activated")) {
        // Bare `Activated[.YouCtrl|.OppCtrl]`: any activated ability, mana abilities included (as with no ValidSA$).
        spec.activationTapCost = tapCost;
        spec.activationAlsoKinds = also;
        spec.activationIncludesMana = true;
    } else if (valid && tapCost != 0 && also.isEmpty()) {
        // `Activated.hasTapCost`: a mana ability is an activated ability too.
        spec.activationTapCost = tapCost;
        spec.activationIncludesMana = true;
    } else {
        // Without a kind the ability must be known not to be a mana ability, or be any ability at all.
        spec.unsupported.append(QStringLiteral("trigger-param:AbilityCast.ValidSA"));
    }
    if (trigger.has(QStringLiteral("ValidSAonCard"))) {
        parseSAonCard(trigger.param(QStringLiteral("ValidSAonCard")), spec);
    }
    // `HasXManaCost$ True`: {X} in the ability's cost (the activation kinds carry "XCost").
    if (trigger.has(QStringLiteral("HasXManaCost"))) {
        if (trigger.param(QStringLiteral("HasXManaCost")).trimmed() == QLatin1String("True")) {
            spec.requiresXCost = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:AbilityCast.HasXManaCost"));
        }
    }
    // `TargetsValid$` / `IsSingleTarget$`: judged when a target of the ability is chosen (an arrow), not at activation.
    if (trigger.has(QStringLiteral("TargetsValid"))) {
        spec.targetsValid = TargetsFilter::parse(trigger.param(QStringLiteral("TargetsValid")).trimmed());
        spec.hasTargetsValid = true;
        if (!spec.targetsValid.isSupported()) {
            spec.unsupported.append(QStringLiteral("trigger-param:AbilityCast.TargetsValid"));
        }
    }
    if (trigger.has(QStringLiteral("IsSingleTarget"))) {
        if (trigger.param(QStringLiteral("IsSingleTarget")).trimmed() == QLatin1String("True")) {
            spec.singleTarget = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:AbilityCast.IsSingleTarget"));
        }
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
    const bool mana = context.activationKinds.contains(QStringLiteral("ManaAbility"));
    if (mana && !spec.activationIncludesMana) {
        return false; // only a watcher that names no kind or ValidSA hears a mana ability
    }
    if (spec.activationTapCost != 0 &&
        context.activationKinds.contains(QStringLiteral("TapCost")) != (spec.activationTapCost > 0)) {
        return false;
    }
    for (const QString &also : spec.activationAlsoKinds) {
        if (!context.activationKinds.contains(also)) {
            return false;
        }
    }
    // `ValidSAonCard$ YouCtrl` / `OppCtrl`: the activator controls the card the ability is on.
    if (spec.activationSourceController != 0 &&
        (spec.activationSourceController > 0) != context.activatorIsSourceController) {
        return false;
    }
    // `TargetsValid$` / `IsSingleTarget$` wait for a target (an ability with none never matches); the rest judge the
    // activation itself.
    const bool wantsTarget = spec.hasTargetsValid || spec.singleTarget;
    if (wantsTarget != context.spellTargetEvent) {
        return false;
    }
    if (wantsTarget) {
        if (spec.hasTargetsValid && spec.targetsValid.matches(context.spellTarget) != Match::Yes) {
            return false;
        }
        // Targets are chosen one at a time, so an ability that could still take another stays manual.
        if (spec.singleTarget && !context.spellOnlyTarget) {
            return false;
        }
        // Once per ability: an earlier matching (or unsure) target means the trigger was already offered (or stays
        // manual).
        for (const SpellTargetFacts &prior : context.priorTargets) {
            if (!spec.hasTargetsValid || spec.targetsValid.matches(prior) != Match::No) {
                return false;
            }
        }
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
