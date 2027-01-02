// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRIGGERS_EVENT_PARAMS_H
#define COCKATRICE_RULES_TRIGGERS_EVENT_PARAMS_H

// Parameter handling the event trigger modes (Drawn, Taps, LifeGained, BecomesTarget) share.

#include "../rules_primitives.h"
#include "../script_support.h"
#include "../trigger_spec.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <initializer_list>

namespace rules
{
namespace eventparams
{

/// Facts about the player a filter names, beyond who they are relative to the watcher. Each mode fills what its
/// event knows; a filter naming something the event did not describe accepts nothing (it is never guessed).
struct PlayerFacts
{
    bool isController = false;               ///< the watcher's controller
    bool isTurnPlayer = false;               ///< the turn player (`+Active` / `+!Active`)
    bool isMonarch = false;                  ///< `Player.isMonarch`
    bool isEnchantedPlayer = false;          ///< `Player.EnchantedBy`
    bool controlsEnchanted = false;          ///< `Player.EnchantedController`
    bool isRemembered = false;               ///< `Player.IsRemembered`
    bool controlsRememberedCard = false;     ///< `Player.controlsCard.IsRemembered`
    bool controlsRememberedCreature = false; ///< `Player.controlsCreature.IsRemembered_GE1`
    bool isChosen = false;                   ///< `Player.Chosen`: the player the watcher chose
    bool isCardOwner = false; ///< `Player.CardOwner`: owns the card the event (or delayed trigger) is about
};

/// Which player words a caller's matcher can judge. Base: You / Opponent / any player (and the Active forms when the
/// caller passes @p active). Event: also the property words a player-subject event fills from PlayerFacts
/// (`Player.isMonarch`, `Player.EnchantedBy`, `Opponent.EnchantedBy`, `Player.IsRemembered`,
/// `Player.controlsCard.IsRemembered`). Phase: every word, `Player.EnchantedController` too (only the phase's turn
/// player is described that far). A mode whose matcher reads only the base words must not accept a property word:
/// it would match nothing in a real game and still be counted automated.
enum class PlayerWords
{
    Base,
    Event,
    Cast, ///< Event, plus `Player.Chosen` (a SpellCast's caster is read against the watcher's chosen player)
    Phase
};

/// Reads a Forge player expression into a filter; false when it names more than the words the filter can judge.
/// `Player.Other` is every player but the watcher's controller, the same as `Opponent`.
/// `Player.Active` / `ActivePlayer` / `Opponent.Active` / `+Active` / `+!Active` narrow to (or away from) the turn
/// player; when @p active is given it records that as 1 / -1 (0 for either), and when it is not the caller cannot
/// judge the qualifier, so the word is refused as before.
/// The property words (@p words above) are read only for a caller whose matcher judges them. A `controls<Type>...`
/// qualifier is a permanent the player must control: read into @p controls when the caller can scan the player's
/// board, refused otherwise.
inline bool playerFilter(const QString &text,
                         TriggerSpec::PlayerFilter &out,
                         int *active = nullptr,
                         ValidSelector *controls = nullptr,
                         PlayerWords words = PlayerWords::Base,
                         bool *notRemembered = nullptr)
{
    QStringList parts = text.trimmed().split(QLatin1Char('+'));
    QString base = parts.takeFirst().trimmed();
    int activeValue = 0;
    if (base == QLatin1String("Player.Active") || base == QLatin1String("ActivePlayer") ||
        base == QLatin1String("Player.ActivePlayer")) {
        base = QStringLiteral("Player");
        activeValue = 1;
    } else if (base == QLatin1String("Player.!Active") || base == QLatin1String("NotActivePlayer")) {
        // Price of Glory writes `Activator$ Player.!Active`: any player, when it is not their turn.
        base = QStringLiteral("Player");
        activeValue = -1;
    } else if (base == QLatin1String("Opponent.Active")) {
        base = QStringLiteral("Opponent");
        activeValue = 1;
    } else if (base == QLatin1String("Opponent.!Active")) {
        base = QStringLiteral("Opponent");
        activeValue = -1;
    }
    for (const QString &raw : parts) {
        const QString qualifier = raw.trimmed();
        if (qualifier == QLatin1String("Active")) {
            activeValue = 1;
        } else if (qualifier == QLatin1String("!Active")) {
            activeValue = -1;
        } else if (notRemembered && qualifier == QLatin1String("!IsRemembered")) {
            // `Player.Other+!IsRemembered`: the player was not remembered by the source (Hold the Perimeter).
            *notRemembered = true;
        } else if (controls && qualifier.startsWith(QLatin1String("controls"))) {
            // `controls<Type>` (controlsArtifact.namedWedding Ring): the player controls such a permanent.
            const ValidSelector selector = ValidSelector::parse(qualifier.mid(8));
            if (!selector.isSupported()) {
                return false;
            }
            *controls = selector;
        } else {
            return false; // a qualifier this reader cannot judge
        }
    }
    if (activeValue != 0) {
        if (!active) {
            return false;
        }
        *active = activeValue;
    }
    if (base.isEmpty() || base == QLatin1String("Player")) {
        out = TriggerSpec::PlayerFilter::Any;
    } else if (base == QLatin1String("You")) {
        out = TriggerSpec::PlayerFilter::You;
    } else if (base == QLatin1String("Opponent") || base == QLatin1String("Player.Opponent") ||
               base == QLatin1String("Player.Other")) {
        out = TriggerSpec::PlayerFilter::Opponent;
    } else if (base == QLatin1String("Player.CardOwner") && words == PlayerWords::Phase) {
        // Only the phase's matcher fills the card-owner fact (a delayed trigger's carried card).
        out = TriggerSpec::PlayerFilter::CardOwner;
    } else if ((base == QLatin1String("Player.Chosen") || base == QLatin1String("ChosenPlayer")) &&
               words == PlayerWords::Event) {
        // The player the watcher chose (ChoosePlayer). The server keeps no chosen player on a permanent (only
        // RememberChosen$ remembers one), so it cannot judge this: the trigger stays manual instead of never firing.
        return false;
    } else if (words == PlayerWords::Base || ((words == PlayerWords::Event || words == PlayerWords::Cast) &&
                                              base == QLatin1String("Player.EnchantedController"))) {
        return false; // a property word this caller's matcher never judges
    } else if (base == QLatin1String("Player.isMonarch")) {
        out = TriggerSpec::PlayerFilter::Monarch;
    } else if (base == QLatin1String("Player.EnchantedBy")) {
        out = TriggerSpec::PlayerFilter::EnchantedPlayer;
    } else if (base == QLatin1String("Opponent.EnchantedBy")) {
        out = TriggerSpec::PlayerFilter::EnchantedOpponent;
    } else if (base == QLatin1String("Player.EnchantedController")) {
        out = TriggerSpec::PlayerFilter::EnchantedController;
    } else if (base == QLatin1String("Player.Chosen") && (words == PlayerWords::Phase || words == PlayerWords::Cast)) {
        out = TriggerSpec::PlayerFilter::Chosen;
    } else if (base == QLatin1String("Player.IsRemembered") || base == QLatin1String("Player.IsTriggerRemembered")) {
        out = TriggerSpec::PlayerFilter::Remembered;
    } else if (base == QLatin1String("Player.controlsCard.IsRemembered") ||
               base == QLatin1String("Player.controlsCard.IsTriggerRemembered")) {
        out = TriggerSpec::PlayerFilter::ControlsRememberedCard;
    } else if (base == QLatin1String("Player.controlsCreature.IsRemembered_GE1")) {
        out = TriggerSpec::PlayerFilter::ControlsRememberedCreature;
    } else {
        return false;
    }
    return true;
}

/// Whether an event player @p filter (and @p active, as playerFilter read them) accepts is the one described:
/// @p facts says who it is (controller, turn player, designation ...). A filter naming a fact the event did not
/// describe accepts nothing.
inline bool
playerAccepts(TriggerSpec::PlayerFilter filter, int active, const PlayerFacts &facts, bool notRemembered = false)
{
    if (notRemembered && facts.isRemembered) {
        return false;
    }
    if ((active > 0 && !facts.isTurnPlayer) || (active < 0 && facts.isTurnPlayer)) {
        return false;
    }
    switch (filter) {
        case TriggerSpec::PlayerFilter::Any:
            return true;
        case TriggerSpec::PlayerFilter::You:
            return facts.isController;
        case TriggerSpec::PlayerFilter::Opponent:
            return !facts.isController;
        case TriggerSpec::PlayerFilter::Monarch:
            return facts.isMonarch;
        case TriggerSpec::PlayerFilter::EnchantedPlayer:
            return facts.isEnchantedPlayer;
        case TriggerSpec::PlayerFilter::EnchantedOpponent:
            return facts.isEnchantedPlayer && !facts.isController;
        case TriggerSpec::PlayerFilter::EnchantedController:
            return facts.controlsEnchanted;
        case TriggerSpec::PlayerFilter::Remembered:
            return facts.isRemembered;
        case TriggerSpec::PlayerFilter::ControlsRememberedCard:
            return facts.controlsRememberedCard;
        case TriggerSpec::PlayerFilter::ControlsRememberedCreature:
            return facts.controlsRememberedCreature;
        case TriggerSpec::PlayerFilter::Chosen:
            return facts.isChosen;
        case TriggerSpec::PlayerFilter::CardOwner:
            return facts.isCardOwner;
    }
    return false;
}

/// The player facts with only the base words known, for a mode that has nothing more to say.
inline bool playerAccepts(TriggerSpec::PlayerFilter filter, int active, bool isController, bool isTurnPlayer)
{
    PlayerFacts facts;
    facts.isController = isController;
    facts.isTurnPlayer = isTurnPlayer;
    return playerAccepts(filter, active, facts);
}

/// Whether @p spec's player filter accepts a player @p facts describes. A `controls<Type>...` qualifier is judged
/// against @p controlled (the player's permanents as facts); an event that did not list them accepts nothing.
inline bool
playerFilterAccepts(const TriggerSpec &spec, const PlayerFacts &facts, const QList<CardFacts> &controlled = {})
{
    if (!spec.playerControls.source.isEmpty()) {
        bool found = false;
        for (const CardFacts &card : controlled) {
            if (spec.playerControls.matches(card) == Match::Yes) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    return playerAccepts(spec.player, spec.playerActive, facts, spec.playerNotRemembered);
}

/// `CheckDefinedPlayer$`: the word names a designation the server tracks (the monarch, the initiative, the
/// player with the most life), read beside the gate by serverrules::phaseGateHolds. False for any other condition
/// (a type count, a remembered player ...), which keeps its `trigger-param:<mode>.CheckDefinedPlayer` reason.
inline bool designationCondition(const QString &text,
                                 TriggerSpec::DesignationCondition &out,
                                 QString *type = nullptr,
                                 const QString &mode = QString())
{
    static const QHash<QString, TriggerSpec::DesignationCondition> designations = {
        {QStringLiteral("You.isMonarch"), TriggerSpec::DesignationCondition::YouAreMonarch},
        {QStringLiteral("Opponent.isMonarch"), TriggerSpec::DesignationCondition::OpponentIsMonarch},
        {QStringLiteral("You.hasInitiative"), TriggerSpec::DesignationCondition::YouHaveInitiative},
        {QStringLiteral("You.withMostLife"), TriggerSpec::DesignationCondition::YouHaveMostLife},
        {QStringLiteral("You.committedCrimeThisTurn"), TriggerSpec::DesignationCondition::YouCommittedCrimeThisTurn},
        {QStringLiteral("TriggeredDefender.withMostLife"), TriggerSpec::DesignationCondition::DefenderHasMostLife}};
    const QString trimmed = text.trimmed();
    const auto found = designations.constFind(trimmed);
    if (found != designations.constEnd()) {
        out = *found;
        return true;
    }
    // The attacking player's opponents that the declaration leaves alone: only the AttackersDeclared event knows
    // the attacker and the players it attacked.
    if (trimmed == QLatin1String("Player.OpponentOf TriggeredAttackingPlayer+!Defending")) {
        if (mode != QLatin1String("AttackersDeclared")) {
            return false;
        }
        out = TriggerSpec::DesignationCondition::AttackerHasUnattackedOpponent;
        return true;
    }
    // `Player.withMostType<Type>Only`: one player controls strictly more of that type than each other player. The
    // type is a plain word (Wizard, Creature, ...): a selector with properties would need the same board scan but
    // is not what the cards write.
    static const QString prefix = QStringLiteral("Player.withMostType");
    static const QString suffix = QStringLiteral("Only");
    static const QRegularExpression plainWord(QStringLiteral("^[A-Za-z][A-Za-z'-]*$"));
    if (trimmed.startsWith(prefix) && trimmed.endsWith(suffix)) {
        const QString named = trimmed.mid(prefix.size(), trimmed.size() - prefix.size() - suffix.size());
        if (plainWord.match(named).hasMatch()) {
            out = TriggerSpec::DesignationCondition::PlayerWithMostType;
            if (type) {
                *type = named;
            }
            return true;
        }
    }
    return false;
}

/// Reads `CheckDefinedPlayer$` when a mode's own loop skipped the key: a designation the server judges goes to
/// TriggerSpec::designation; any other word records `trigger-param:<mode>.CheckDefinedPlayer`.
inline void readDesignation(const ScriptAbility &trigger, TriggerSpec &spec)
{
    if (!trigger.has(QStringLiteral("CheckDefinedPlayer"))) {
        return;
    }
    const QString reason = QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".CheckDefinedPlayer");
    TriggerSpec::DesignationCondition designation = TriggerSpec::DesignationCondition::None;
    QString type;
    if (designationCondition(trigger.param(QStringLiteral("CheckDefinedPlayer")), designation, &type, spec.mode)) {
        spec.designation = designation;
        spec.designationType = type;
    } else if (!spec.unsupported.contains(reason)) {
        spec.unsupported.append(reason);
    }
}

/// The player a trigger-level key names, from its Forge word: `You` is the watcher's controller,
/// `TriggeredCardController` the controller of the card the event is about, `TriggeredSourceController` the
/// controller of the object that dealt the damage, `TriggeredPlayer` the player the event happened to (a phase's
/// turn player), `TriggeredActivator` who cast the spell or tapped the permanent and `TriggeredOriginalController`
/// the controller a permanent had before it changed hands. False for any other word.
inline bool triggerPlayer(const QString &text, TriggerSpec::TriggerPlayer &out)
{
    static const QHash<QString, TriggerSpec::TriggerPlayer> players = {
        {QStringLiteral("You"), TriggerSpec::TriggerPlayer::Watcher},
        {QStringLiteral("TriggeredCardController"), TriggerSpec::TriggerPlayer::TriggeredCardController},
        {QStringLiteral("TriggeredSourceController"), TriggerSpec::TriggerPlayer::TriggeredSourceController},
        {QStringLiteral("TriggeredPlayer"), TriggerSpec::TriggerPlayer::TriggeredPlayer},
        {QStringLiteral("TriggeredActivator"), TriggerSpec::TriggerPlayer::TriggeredActivator},
        {QStringLiteral("TriggeredOriginalController"), TriggerSpec::TriggerPlayer::TriggeredOriginalController}};
    const auto found = players.constFind(text.trimmed());
    if (found == players.constEnd()) {
        return false;
    }
    out = *found;
    return true;
}

/// Resolves `OptionalDecider$` for @p mode into @p decider; false when it names a player this reader can't judge.
inline bool
resolveOptionalDecider(const ScriptAbility &trigger, const QString &mode, TriggerSpec::TriggerPlayer &decider)
{
    // Combat words: the attacking player of an attack event, and the controller of the enchanted attacker an Aura
    // watches (AttackerUnblocked's subject). Both are the controller of the card the event is about.
    const QString word = trigger.param(QStringLiteral("OptionalDecider")).trimmed();
    const bool attackWord = word == QLatin1String("TriggeredAttackingPlayer") &&
                            (mode == QLatin1String("AttackersDeclared") ||
                             mode == QLatin1String("AttackersDeclaredOneTarget") || mode == QLatin1String("Attacks"));
    const bool enchantedWord =
        word == QLatin1String("EnchantedController") && mode == QLatin1String("AttackerUnblocked");
    if (attackWord || enchantedWord) {
        decider = TriggerSpec::TriggerPlayer::TriggeredCardController;
        return true;
    }
    // The original controller of a permanent is no decider of a may.
    return triggerPlayer(word, decider) && decider != TriggerSpec::TriggerPlayer::TriggeredOriginalController;
}

/// Reads `OptionalDecider$` into spec.optionalDecider (who decides the may). Callers that use checkParams() pass
/// `skipOptionalDecider = true` so the reason is only added when this returns false.
inline bool readOptionalDecider(const ScriptAbility &trigger, TriggerSpec &spec)
{
    if (!trigger.has(QStringLiteral("OptionalDecider"))) {
        return true;
    }
    TriggerSpec::TriggerPlayer decider = TriggerSpec::TriggerPlayer::Watcher;
    if (!resolveOptionalDecider(trigger, spec.mode, decider)) {
        return false;
    }
    spec.optionalDecider = decider;
    spec.optional = true;
    return true;
}

/// Reads `TriggerController$` into spec.triggerController (whose the trigger is). Only the words in @p allowed are
/// read: by default `TriggeredCardController`, the controller of the card the event is about. A mode whose event
/// names another player passes the words it can judge (Phase: `TriggeredPlayer`; ChangesController:
/// `TriggeredOriginalController`). Callers that use checkParams() pass `skipTriggerController = true` so the reason is
/// only added when this returns false.
inline bool readTriggerController(const ScriptAbility &trigger,
                                  TriggerSpec &spec,
                                  std::initializer_list<TriggerSpec::TriggerPlayer> allowed = {
                                      TriggerSpec::TriggerPlayer::TriggeredCardController})
{
    if (!trigger.has(QStringLiteral("TriggerController"))) {
        return true;
    }
    TriggerSpec::TriggerPlayer controller = TriggerSpec::TriggerPlayer::Watcher;
    if (!triggerPlayer(trigger.param(QStringLiteral("TriggerController")), controller)) {
        return false;
    }
    bool accepted = false;
    for (const TriggerSpec::TriggerPlayer word : allowed) {
        accepted = accepted || word == controller;
    }
    if (!accepted) {
        return false;
    }
    spec.triggerController = controller;
    return true;
}

/// `Phase$` as Cockatrice phase numbers: a comma list of steps, each a name or an `A->B` range (first to last, in
/// turn order), as Forge writes them. "Main" names both main phases. An open range (`Upkeep->`) runs to the end
/// step. Untap (0) has no priority, so @p priorityOnly refuses it: only a line the server runs there (a static) has
/// a number. Cleanup (11) is refused too unless @p cleanupRuns: the server then waits there for the step's triggers.
/// False when a name is unknown or a range runs backwards.
inline bool parsePhaseSteps(const QString &text, bool priorityOnly, QList<int> &out, bool cleanupRuns = false)
{
    // Forge's own step names, plus the joined spellings its scripts also use ("BeginCombat").
    static const QHash<QString, int> numbers = {{"Untap", 0},
                                                {"Upkeep", 1},
                                                {"Draw", 2},
                                                {"Main1", 3},
                                                {"Precombat Main", 3},
                                                {"Begin Combat", 4},
                                                {"BeginCombat", 4},
                                                {"Declare Attackers", 5},
                                                {"Declare Blockers", 6},
                                                {"First Strike Damage", 7},
                                                {"Combat Damage", 7},
                                                {"End Combat", 8},
                                                {"EndCombat", 8},
                                                {"Main2", 9},
                                                {"Postcombat Main", 9},
                                                {"End of Turn", 10},
                                                {"End Of Turn", 10},
                                                {"Cleanup", 11}};
    out.clear();
    for (const QString &part : text.split(QLatin1Char(','))) {
        const QStringList ends = part.split(QStringLiteral("->"));
        if (ends.size() > 2) {
            return false;
        }
        const auto number = [&](const QString &name, bool last) -> int {
            const QString step = name.trimmed();
            if (step == QLatin1String("Main")) {
                return last ? 9 : 3; // a bare "Main" is both mains; in a range it is the first main
            }
            const auto found = numbers.constFind(step);
            return found == numbers.constEnd() ? -1 : *found;
        };
        const int first = number(ends.first(), false);
        // "Upkeep->": from that step to the end of the turn.
        const int last = ends.size() == 2 ? (ends.last().trimmed().isEmpty() ? 10 : number(ends.last(), true)) : first;
        if (first < 0 || last < first) {
            return false;
        }
        for (int phase = first; phase <= last; ++phase) {
            if ((phase == 0 || (phase == 11 && !cleanupRuns)) && priorityOnly) {
                return false; // no priority in these steps: only a line the server runs has a number
            }
            if (!out.contains(phase)) {
                out.append(phase);
            }
        }
        // "Main": both main phases, also when it stands alone.
        if (ends.size() == 1 && ends.first().trimmed() == QLatin1String("Main") && !out.contains(9)) {
            out.append(9);
        }
    }
    return !out.isEmpty();
}

/// True when every zone of a `TriggerZones$` list is one a watcher can sit in: the battlefield, a graveyard, exile,
/// the command zone, or the hidden and transient zones a card can carry a static trigger from (hand, library, stack);
/// TriggerSpec::watchZones carries the zones themselves.
inline bool watchZonesSupported(const QString &triggerZones)
{
    static const QSet<QString> zones = {
        QStringLiteral("Battlefield"), QStringLiteral("Graveyard"), QStringLiteral("Exile"), QStringLiteral("Command"),
        QStringLiteral("Hand"),        QStringLiteral("Library"),   QStringLiteral("Stack")};
    for (const QString &raw : triggerZones.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (!zones.contains(raw.trimmed())) {
            return false;
        }
    }
    return true;
}

/// Every parameter outside @p known keeps a `trigger-param:<mode>.<key>` reason; "Secondary" is bookkeeping.
/// OptionalDecider$ You is declining the offered token, anything else needs a prompt unless @p skipOptionalDecider is
/// set (the caller validates it via readOptionalDecider). TriggerZones$ must name zones a watcher can sit in.
inline void checkParams(const ScriptAbility &trigger,
                        TriggerSpec &spec,
                        const QString &mode,
                        const QSet<QString> &known,
                        bool skipOptionalDecider = false,
                        bool skipTriggerController = false)
{
    for (const auto &param : trigger.params) {
        const QString &key = param.first;
        if (isIgnoredParam(key) || key == QLatin1String("Secondary")) {
            continue;
        }
        if (key == QLatin1String("CheckDefinedPlayer") && !known.contains(key)) {
            continue; // readDesignation() validates and records it below.
        }
        if (skipOptionalDecider && key == QLatin1String("OptionalDecider")) {
            continue; // Caller validates via readOptionalDecider().
        }
        if (skipTriggerController && key == QLatin1String("TriggerController")) {
            continue; // Caller validates via readTriggerController().
        }
        const bool badDecider =
            key == QLatin1String("OptionalDecider") && param.second.trimmed() != QLatin1String("You");
        const bool badZones = key == QLatin1String("TriggerZones") && !watchZonesSupported(param.second.trimmed());
        if (!known.contains(key) || badDecider || badZones) {
            spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QLatin1Char('.') + key);
        }
    }
    if (!known.contains(QStringLiteral("CheckDefinedPlayer"))) {
        readDesignation(trigger, spec);
    }
}

/// The combat-reference properties a trigger selector may name but no server path fills a fact for yet (goad,
/// enlist, the attack requirement: CardFacts::combat goadedKnown / enlistedKnown / hadToAttackKnown). The matcher
/// answers them Unknown in every real game, so a trigger reading one would be counted automated and never offered:
/// it keeps a reason until the facts are filled.
/// @p goadFilled: the caller judges facts that carry `IsGoaded` from the server's goad fill: battlefield attackers
/// (Attacks, AttackersDeclared), and damage sources (DamageDone), whose goad buffs and statics are read the same way.
inline QStringList unfilledCombatProps(const ValidSelector &selector, bool goadFilled = false)
{
    static const QSet<QString> unfilled = {QStringLiteral("IsGoaded"), QStringLiteral("enlisted"),
                                           QStringLiteral("enlistedThisCombat"),
                                           QStringLiteral("hadToAttackThisCombat")};
    static const QRegularExpression separators(QStringLiteral("[,.+]"));
    QStringList out;
    for (const QString &raw : selector.source.split(separators, Qt::SkipEmptyParts)) {
        QString token = raw.trimmed();
        if (token.startsWith(QLatin1Char('!'))) {
            token = token.mid(1); // the negation of an Unknown answer is Unknown too
        }
        // `goadFilled`: the caller's facts carry `IsGoaded` (a damage source's facts do, from the goad buffs and
        // statics).
        if (goadFilled && token == QLatin1String("IsGoaded")) {
            continue;
        }
        if (unfilled.contains(token) && !out.contains(token)) {
            out.append(token);
        }
    }
    return out;
}

/// Appends the reasons for a card selector to @p out, in the same `valid:<prop>` shape the effect parsers emit: one
/// per failing property, so a property that blocks several parameters groups under one tag. An empty selector names
/// no property: it gets its own `valid:(none)` tag. A combat-reference property no fact fills (unfilledCombatProps)
/// is named too, after the unreadable ones.
inline void appendSelectorReasons(const ValidSelector &selector, QStringList &out, bool goadFilled = false)
{
    if (selector.source.isEmpty()) {
        out.append(QStringLiteral("valid:(none)"));
        return;
    }
    QStringList parts = selector.unsupported;
    parts.append(unfilledCombatProps(selector, goadFilled));
    for (const QString &part : parts) {
        const QString reason = QStringLiteral("valid:") + part;
        if (!out.contains(reason)) {
            out.append(reason);
        }
    }
}

/// A card selector the server can judge: supported, and not about the trigger's own attachments.
inline ValidSelector cardSelector(const QString &text, TriggerSpec &spec, const QString &key)
{
    Q_UNUSED(key); // the failing property is what the reason names now; naming the parameter is not done here
    // a trigger's card selector reads the combat-reference forms the facts can answer
    // (gotBlockedThisTurn, blockingSource, ...). A form no server fact fills yet (IsGoaded, enlisted,
    // hadToAttackThisCombat) keeps its reason through appendSelectorReasons, so the trigger is reported manual.
    const ValidSelector selector = ValidSelector::parse(text.trimmed(), {.allowCombatRefs = true});
    appendSelectorReasons(selector, spec.unsupported);
    return selector;
}

/// The shared shape of an event about a card that only takes ValidCard$: sets the event, checks the common parameters,
/// records `Card.Self` and reads the selector. OptionalDecider$ is checked but left for the event's caller.
inline void
simpleCardEvent(const ScriptAbility &trigger, TriggerSpec &spec, TriggerSpec::Event event, const QString &mode)
{
    spec.event = event;
    checkParams(trigger, spec, mode, {"ValidCard", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
}

/// Fills @p out from a Forge zone list; an empty list or "Any" leaves it empty (every zone). An `Ante` entry is
/// skipped when the list names another zone: the ante zone holds no cards (CR 407, an optional variant). A list of
/// only Ante stays unsupported, since an empty @p out would mean every zone.
inline void parseZones(const QString &text, const QString &key, QStringList &out, TriggerSpec &spec)
{
    const QStringList entries = text.split(QLatin1Char(','), Qt::SkipEmptyParts);
    bool hasOtherZone = false;
    for (const QString &raw : entries) {
        if (raw.trimmed() != QLatin1String("Ante")) {
            hasOtherZone = true;
        }
    }
    for (const QString &raw : entries) {
        const QString forge = raw.trimmed();
        if (forge == QLatin1String("Any")) {
            out.clear();
            return;
        }
        if (forge == QLatin1String("Ante") && hasOtherZone) {
            continue;
        }
        const QString zone = forgeZoneToServerZone(forge);
        if (zone.isEmpty()) {
            spec.unsupported.append(QStringLiteral("trigger-zone:") + key + QLatin1Char('.') + forge);
        } else if (!out.contains(zone)) {
            out.append(zone);
        }
    }
}

/// Parses optional PlayerTurn$ True / OpponentTurn$ True into @p spec.turn.
inline void parseTurnFilter(const ScriptAbility &trigger, TriggerSpec &spec, const QString &mode)
{
    const bool yourTurn = trigger.param(QStringLiteral("PlayerTurn")).trimmed() == QLatin1String("True");
    const bool theirTurn = trigger.param(QStringLiteral("OpponentTurn")).trimmed() == QLatin1String("True");
    if ((trigger.has(QStringLiteral("PlayerTurn")) && !yourTurn) ||
        (trigger.has(QStringLiteral("OpponentTurn")) && !theirTurn) || (yourTurn && theirTurn)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".Turn"));
    } else if (yourTurn) {
        spec.turn = TriggerSpec::TurnFilter::YourTurn;
    } else if (theirTurn) {
        spec.turn = TriggerSpec::TurnFilter::OpponentTurn;
    }
}

/// `ValidCause$ SpellAbility[.YouCtrl|.OppCtrl]`: the spell or ability that caused the event, judged by its
/// controller (read into spec.validCauseSpellAbility / validCausePlayer). Any other cause is left unread and recorded
/// as `trigger-param:<mode>.ValidCause`, keeping the trigger manual. Nothing happens when the key is absent.
inline void readValidCause(const ScriptAbility &trigger, TriggerSpec &spec, const QString &mode)
{
    if (!trigger.has(QStringLiteral("ValidCause"))) {
        return;
    }
    const QStringList parts = trigger.param(QStringLiteral("ValidCause")).trimmed().split(QLatin1Char('.'));
    const QString who = parts.size() == 2 ? parts[1] : QString();
    if (parts.size() > 2 || parts.first() != QLatin1String("SpellAbility") ||
        (!who.isEmpty() && who != QLatin1String("YouCtrl") && who != QLatin1String("OppCtrl"))) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".ValidCause"));
        return;
    }
    spec.validCauseSpellAbility = true;
    spec.validCausePlayer = who == QLatin1String("YouCtrl")   ? TriggerSpec::PlayerFilter::You
                            : who == QLatin1String("OppCtrl") ? TriggerSpec::PlayerFilter::Opponent
                                                              : TriggerSpec::PlayerFilter::Any;
}

} // namespace eventparams
} // namespace rules

#endif
