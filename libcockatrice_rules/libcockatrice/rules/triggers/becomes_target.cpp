// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ BecomesTarget: a permanent became the target of a spell or ability on a stack (an arrow from a stack card).
// Mode$ BecomesTargetOnce: the same event, offered once per command however many targets matched
// (TriggerSpec::BatchScope::Watcher).
// ValidTarget$ is judged against the permanent; ValidSource$ only for who controls the source (SpellAbility.YouCtrl
// or .OppCtrl), whether it is a spell (Spell[.YouCtrl|.OppCtrl]) and, for `Ability[.YouCtrl|.OppCtrl]`, that it is an
// ability rather than a spell. A player as target (`You`, `Opponent`, `Player`, alone or with a card selector) is
// judged by who it is (TriggerContext::targetIsPlayer); `inZoneBattlefield` is dropped because the permanent is
// judged live on the battlefield. A FirstTime$ other than True and any Valiant$ other than True keep the trigger
// manual. Valiant$ True (first time each turn it is targeted by a spell or ability you control; FirstTime$ True is
// the same for any source) is a once-a-turn limit, counted per offer like ActivationLimit$ 1 (a declined offer gives
// its use back, a small deviation). Any other ValidSource$ form (an Aura spell, a source card's type or name, an
// ability's target count or keyword) is not in the facts an offer carries: it stays manual. A spell's own types
// (`Spell.Aura`, `Instant,Sorcery`) are: the server hands the spell card's facts over (TriggerContext::sourceCard).

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

/// A ValidSource$ that names a spell's own card type or subtype: `Spell.<props>` or a list of card types.
bool spellTypeSource(const QString &source)
{
    static const QSet<QString> types = {"Instant", "Sorcery",      "Creature", "Artifact", "Enchantment",
                                        "Land",    "Planeswalker", "Battle",   "Aura",     "Equipment"};
    for (const QString &raw : source.split(QLatin1Char(','))) {
        const QString term = raw.trimmed();
        if (term.startsWith(QLatin1String("Spell."))) {
            // Self / Other name the watcher: not judged here.
            static const QRegularExpression refs(QStringLiteral("Self|Other|Remembered|Imprinted|Chosen|Targeted"));
            if (term.size() <= 6 || refs.match(term).hasMatch()) {
                return false;
            }
            continue;
        }
        if (!types.contains(term.section(QLatin1Char('.'), 0, 0))) {
            return false;
        }
    }
    return !source.isEmpty();
}

/// A ValidSource$ naming an ability on the stack by kind (`Activated`, `Triggered`, `Ability`) with host-card props.
bool stackAbilitySource(const QString &source)
{
    if (source.contains(QLatin1Char(','))) {
        return false;
    }
    const QString base = source.section(QLatin1Char('.'), 0, 0);
    return base == QLatin1String("Activated") || base == QLatin1String("Triggered") || base == QLatin1String("Ability");
}

void parseBecomesTarget(const ScriptAbility &trigger, TriggerSpec &spec, bool once)
{
    using Filter = TriggerSpec::PlayerFilter;
    spec.event = TriggerSpec::Event::BecomesTarget;
    if (once) {
        spec.batchScope = TriggerSpec::BatchScope::Watcher;
    }
    const QString mode = once ? QStringLiteral("BecomesTargetOnce") : QStringLiteral("BecomesTarget");
    QSet<QString> known = {"ValidTarget", "ValidSource", "Execute", "TriggerZones", "OptionalDecider"};
    if (trigger.param(QStringLiteral("Valiant")).trimmed() == QLatin1String("True")) {
        known.insert(QStringLiteral("Valiant"));
        spec.activationLimit = 1;
    }
    // FirstTime$ True is the same once-a-turn limit for any source (the Valiant caveat below applies).
    if (trigger.param(QStringLiteral("FirstTime")).trimmed() == QLatin1String("True")) {
        known.insert(QStringLiteral("FirstTime"));
        spec.activationLimit = 1;
    }
    eventparams::checkParams(trigger, spec, mode, known);
    const QString target = trigger.param(QStringLiteral("ValidTarget")).trimmed();
    // Player terms (`You`, `Player`, `Opponent`) are judged against a targeted player; the rest is the card selector.
    QStringList cardTerms;
    bool you = false;
    bool opponent = false;
    bool anyPlayer = false;
    for (const QString &raw : target.split(QLatin1Char(','))) {
        const QString term = raw.trimmed();
        if (term == QLatin1String("You")) {
            you = true;
        } else if (term == QLatin1String("Opponent")) {
            opponent = true;
        } else if (term == QLatin1String("Player")) {
            anyPlayer = true;
        } else if (term == QLatin1String("Spell") || term.startsWith(QLatin1String("Spell."))) {
            // A spell on the stack becoming a target is not noted or offered by the server: stays manual.
            spec.unsupported.append(QStringLiteral("trigger-valid:ValidTarget.") + term);
        } else {
            // The subject is judged while it is still on the battlefield (subjectIsLive), so `inZoneBattlefield` holds.
            QString card = term;
            card.remove(QStringLiteral("+inZoneBattlefield")).remove(QStringLiteral(".inZoneBattlefield"));
            cardTerms.append(card);
        }
    }
    if (you || opponent || anyPlayer) {
        spec.targetsPlayers = true;
        spec.targetPlayerFilter = anyPlayer || (you && opponent) ? Filter::Any : you ? Filter::You : Filter::Opponent;
    }
    spec.targetsCards = !cardTerms.isEmpty() || !spec.targetsPlayers;
    spec.selfOnly = target == QLatin1String("Card.Self");
    if (spec.targetsCards) {
        spec.validCard =
            eventparams::cardSelector(cardTerms.join(QLatin1Char(',')), spec, QStringLiteral("ValidTarget"));
    }
    const QString source = trigger.param(QStringLiteral("ValidSource")).trimmed();
    if (source.isEmpty() || source == QLatin1String("SpellAbility")) {
        spec.activator = Filter::Any;
    } else if (source == QLatin1String("SpellAbility.YouCtrl")) {
        spec.activator = Filter::You;
    } else if (source == QLatin1String("SpellAbility.OppCtrl")) {
        spec.activator = Filter::Opponent;
    } else if (source == QLatin1String("Spell")) {
        spec.activator = Filter::Any;
        spec.sourceSpellOnly = true;
    } else if (source == QLatin1String("Spell.YouCtrl")) {
        spec.activator = Filter::You;
        spec.sourceSpellOnly = true;
    } else if (source == QLatin1String("Spell.OppCtrl")) {
        spec.activator = Filter::Opponent;
        spec.sourceSpellOnly = true;
    } else if (source == QLatin1String("Ability") || source == QLatin1String("Ability.YouCtrl") ||
               source == QLatin1String("Ability.OppCtrl")) {
        // An ability, judged by who controls it. validSource / anyAttachedSource are the spec's source-card filter
        // (Attached reads them too; one spec is one mode, so the two never share one).
        spec.anyAttachedSource = false;
        spec.validSource = ValidSelector::parse(source, false, false, false, false, false, true);
    } else if (stackAbilitySource(source)) {
        // `Activated`, `Triggered`, `Ability.Land+namedX+YouCtrl`, `Activated.Creature+Other+namedX`: an ability
        // on the stack whose host card the selector judges (the offer carries the host's facts).
        spec.anyAttachedSource = false;
        spec.validSource = ValidSelector::parse(source, false, false, false, false, false, true);
        if (!spec.validSource.isSupported()) {
            spec.unsupported.append(QStringLiteral("trigger-valid:ValidSource.") + source);
        }
    } else if (spellTypeSource(source)) {
        // `Spell.Aura`, `Spell.Creature+YouCtrl`, `Instant,Sorcery`: a spell whose own card the offer describes
        // (TriggerContext::sourceCard, set by the server for a spell source).
        spec.sourceSpellOnly = true;
        spec.anyAttachedSource = false;
        spec.validSource = ValidSelector::parse(source, false, false, false, false, true, true);
        if (!spec.validSource.isSupported()) {
            spec.unsupported.append(QStringLiteral("trigger-valid:ValidSource.") + source);
        }
    } else {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidSource.") + source);
    }
}

/// The targeting stack object as far as an offer describes it: the `Spell` / `Ability` bases and the controller.
/// A spell's card facts come with the offer when the server knew them; otherwise a selector reading types answers
/// Unknown (no offer).
CardFacts sourceFacts(const TriggerContext &context)
{
    CardFacts source;
    if (context.sourceCardKnown) {
        source = context.sourceCard;
    }
    source.onStackZone = true;
    source.abilityOnStack = !context.sourceIsSpell;
    source.activatedAbilityOnStack = source.abilityOnStack && context.sourceIsActivated;
    source.isSource = context.sourceIsWatcher;
    source.youControl = context.sourceIsController;
    return source;
}

bool targetMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    using Filter = TriggerSpec::PlayerFilter;
    if (spec.sourceSpellOnly && !context.sourceIsSpell) {
        return false;
    }
    if (spec.activator != Filter::Any &&
        (!context.sourceKnown || (spec.activator == Filter::You) != context.sourceIsController)) {
        return false;
    }
    // `Ability[.YouCtrl|.OppCtrl]`: an ability (not a spell) controlled by the named player.
    if (!spec.anyAttachedSource && spec.validSource.matches(sourceFacts(context)) != Match::Yes) {
        return false;
    }
    if (context.targetIsPlayer) {
        if (!spec.targetsPlayers) {
            return false;
        }
        switch (spec.targetPlayerFilter) {
            case Filter::You:
                return context.targetPlayerIsYou;
            case Filter::Opponent:
                return !context.targetPlayerIsYou;
            default:
                return true;
        }
    }
    return spec.targetsCards && spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerBecomesTargetTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("BecomesTarget");
    mode.apis = {QStringLiteral("BecomesTarget"), QStringLiteral("BecomesTargetOnce")};
    mode.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        parseBecomesTarget(trigger, spec, trigger.api == QLatin1String("BecomesTargetOnce"));
    };
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::BecomesTarget;
    rule.matches = targetMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When a permanent becomes the target of a spell or ability.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
