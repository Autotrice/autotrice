// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef PAUSED_PICK_H
#define PAUSED_PICK_H

#include "branch_spec.h"
#include "card_script.h"
#include "count_expr.h"
#include "link_condition.h"
#include "link_facts.h"
#include "memory_spec.h"
#include "player_spec.h"
#include "repeat_each.h"
#include "target_spec.h"

#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

namespace rules
{

/// How a pick leaves the cards to a player when it resolves, shared by Discard `Mode$` rows and ChangeZone pick keys.
enum class PickRule
{
    Asks,                   ///< a player chooses cards at resolution
    Quiet,                  ///< nobody chooses, whatever the other parameters are
    QuietWithLiteralParams, ///< nobody chooses, but unpromptedPick takes it only with literal parameters (Random
                            ///< NumCards$)
};

/// One `Discard` `Mode$` row: the one table the support check, the server pick arm, unpromptedPick, pausedPick and
/// chosenPickAtResolve/discardModeAsks read. The literal-parameter flag on the row (PickRule::QuietWithLiteralParams)
/// is unpromptedPick's stricter rule, not a second list of modes.
struct DiscardModeRule
{
    const char *mode;
    PickRule rule;
    bool unprompted;    ///< unpromptedPick accepts this mode after an earlier effect
    bool paused;        ///< pausedPick may pause behind an earlier link
    bool casterChooses; ///< server arm: the effect's controller picks from the affected player's hand
    bool targetChooses; ///< server arm: the link's target picks from the affected player's revealed hand
    bool revealsHand;   ///< server arm: the hand is revealed to the table
    bool showsHand;     ///< server arm: the hand is shown to the chooser (look) or the table (reveal)
    bool wholeHand;     ///< server arm: Hand / RevealDiscardAll moves every matching card, no pick
    bool defined;       ///< server arm: Mode$ Defined moves the named card set
    bool random;        ///< server arm: the server draws the cards with its RNG
};

inline const QList<DiscardModeRule> &discardModeRules()
{
    static const QList<DiscardModeRule> table = {
        // mode,              rule,                               unprompted, paused, caster, target, reveals, shows,
        // whole, defined, random
        {"TgtChoose", PickRule::Asks, false, true, false, false, false, false, false, false, false},
        {"Hand", PickRule::Quiet, true, false, false, false, false, false, true, false, false},
        {"Random", PickRule::QuietWithLiteralParams, true, true, false, false, false, false, false, false, true},
        {"RevealYouChoose", PickRule::Asks, false, true, true, false, true, true, false, false, false},
        {"LookYouChoose", PickRule::Asks, false, false, true, false, false, true, false, false, false},
        {"YouChoose", PickRule::Asks, false, false, true, false, false, false, false, false, false},
        {"RevealDiscardAll", PickRule::Quiet, false, false, false, false, true, true, true, false, false},
        {"Defined", PickRule::Quiet, false, false, false, false, false, false, false, true, false},
        {"RevealTgtChoose", PickRule::Asks, false, true, false, true, true, true, false, false, false},
    };
    return table;
}

inline const DiscardModeRule *discardModeRule(const QString &mode)
{
    const QString trimmed = mode.trimmed();
    for (const DiscardModeRule &rule : discardModeRules()) {
        if (trimmed == QLatin1String(rule.mode)) {
            return &rule;
        }
    }
    return nullptr;
}

inline const DiscardModeRule *discardModeRule(const ScriptAbility &link)
{
    return discardModeRule(link.param(QStringLiteral("Mode")));
}

inline bool discardModeIs(const QString &mode, const char *expected)
{
    const DiscardModeRule *rule = discardModeRule(mode);
    return rule && QLatin1String(rule->mode) == QLatin1String(expected);
}

inline bool discardModeIs(const ScriptAbility &link, const char *expected)
{
    return discardModeIs(link.param(QStringLiteral("Mode")), expected);
}

/// One `ChangeZone` pick key row: a pick key asks a player to choose while a quiet key (`Hidden`, `AtRandom`) alone
/// does not. `ChangeType$` with `AtRandom$ True` still asks: the pick key is present even though the server draws.
struct ChangeZonePickKeyRule
{
    const char *key;
    PickRule rule;
};

inline const QList<ChangeZonePickKeyRule> &changeZonePickKeyRules()
{
    static const QList<ChangeZonePickKeyRule> table = {
        {"ChangeType", PickRule::Asks}, {"Chooser", PickRule::Asks},   {"ChooseFromDefined", PickRule::Asks},
        {"Hidden", PickRule::Quiet},    {"AtRandom", PickRule::Quiet},
    };
    return table;
}

/// Whether a `ChangeZone` link asks a player to pick cards when it resolves. `Hidden$` alone only says the move is not
/// announced, so it asks nobody.
inline bool changeZoneModeAsks(const ScriptAbility &link)
{
    if (link.api != QLatin1String("ChangeZone")) {
        return false;
    }
    for (const ChangeZonePickKeyRule &rule : changeZonePickKeyRules()) {
        if (rule.rule == PickRule::Asks && link.has(QLatin1String(rule.key))) {
            return true;
        }
    }
    return false;
}

/// F1-6 / F1-7: links that may appear around a Level 3 pause: each runs straight through without branching, voting,
/// dice, repeat or splicing. The parser and the resolver both read this list.
inline bool plainBeforePause(const QString &api)
{
    static const QSet<QString> apis = {
        "ChangeZone",
        "ChangeZoneAll",
        "Destroy",
        "DestroyAll",
        "Token",
        "DealDamage",
        "DamageAll",
        "Draw",
        "GainLife",
        "Tap",
        "LoseLife",
        "Untap",
        "Pump",
        "PumpAll",
        "Cleanup",
        "PutCounter",
        "PutCounterAll",
        "RemoveCounter",
        "Mill",
        // T8-651: a Dig moves its cards when its steps run (its picks are asked before any step runs), so a later
        // link that counts the cards it remembered is planned in the resumed segment, once they are where they go.
        "Dig",
        "Discard",
        "Sacrifice",
        "Scry",
        "Surveil",
        "DamageResolve",
        "Nothing",
        "TargetOnly",
        "BecomeMonarch",
        "TakeInitiative",
        "MakeCard",
        // T8-661: a Draft asks its pick when the chain is planned and conjures the card when its step runs, so a
        // chosen discard after it pauses until the drafted card is in hand.
        "Draft",
        "Seek",
        "CopySpellAbility",
        "CopyPermanent",
        // T8-593: the Goad / Animate that names the tokens a CopyPermanent remembered runs straight through.
        "Goad",
        "Animate",
        "ChooseCard",
        "ImmediateTrigger",
        // T8-512: a DigUntil after a shuffle reveals from the library the pause was made for.
        "DigUntil",
        // A Play that copies and casts a card makes a token the later links read (RememberPlayed): the resolver
        // pauses before them once it exists, like a Token link's.
        "Play",
    };
    return apis.contains(api);
}

/// #2900: links an optional Repeat's pass may hold. The resolver runs the pass and pauses before it asks "again?", so
/// each must run straight through. A Dig counts here: it moves its cards when it runs, and a pick it asks for is
/// answered before the pass runs.
inline bool plainInOptionalPass(const QString &api)
{
    return api == QLatin1String("Dig") || plainBeforePause(api);
}

/// #2900: `RepeatOptional$ True`: after each pass the caster is asked whether to run another. The resolver plans one
/// pass and pauses at the Repeat's marker, so the question comes after the pass has run.
inline bool isOptionalRepeat(const ScriptAbility &link)
{
    return link.api == QLatin1String("Repeat") &&
           link.param(QStringLiteral("RepeatOptional")).trimmed() == QLatin1String("True") &&
           link.param(QStringLiteral("Mandatory")).trimmed() != QLatin1String("True");
}

/// t8-1034: how many branches of the GenericChoice @p choice are an optional Repeat. The checker (script_support)
/// and the resolver (server_card_effects) both read this one copy, so they cannot drift apart.
inline int optionalRepeatBranchCount(const ScriptAbility &choice, const QMap<QString, QString> &svars)
{
    int count = 0;
    for (const QString &name : choice.param(QStringLiteral("Choices")).split(',', Qt::SkipEmptyParts)) {
        if (isOptionalRepeat(ScriptAbility::parse(svars.value(name.trimmed())))) {
            ++count;
        }
    }
    return count;
}

/// t8-1034: whether @p link is followed by a caster's GenericChoice one of whose branches is an optional Repeat (the
/// shape the resolver pauses between passes in). Only a Shuffle that opens such a chain keeps it plain.
inline bool opensOptionalRepeatChoice(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    const ScriptAbility next = ScriptAbility::parse(svars.value(link.param(QStringLiteral("SubAbility")).trimmed()));
    return next.isValid() && next.api == QLatin1String("GenericChoice") && optionalRepeatBranchCount(next, svars) > 0;
}

/// t8-818a: whether @p link, or any SVar link a branch of it names (SubAbility, the roll/coin/choice branch params,
/// Choices$), has targets of its own. A later Repeat pass expanded at the marker has no target pick for them.
inline bool
linkOrBranchTargets(const ScriptAbility &link, const QMap<QString, QString> &svars, QSet<QString> &seen, int depth = 0)
{
    if (link.has(QStringLiteral("ValidTgts"))) {
        return true;
    }
    if (depth > 16) {
        return false;
    }
    static const QStringList keys = {"SubAbility",      "ResultSubAbilities", "WinSubAbility", "LoseSubAbility",
                                     "HeadsSubAbility", "TailsSubAbility",    "Choices",       "FallbackAbility"};
    for (const QString &key : keys) {
        if (!link.has(key)) {
            continue;
        }
        static const QRegularExpression nameSep(QStringLiteral("[^A-Za-z0-9_]+"));
        const QStringList names =
            link.param(key).split(nameSep, Qt::SkipEmptyParts);
        for (const QString &name : names) {
            if (!svars.contains(name) || seen.contains(name)) {
                continue;
            }
            seen.insert(name);
            if (linkOrBranchTargets(ScriptAbility::parse(svars.value(name)), svars, seen, depth + 1)) {
                return true;
            }
        }
    }
    return false;
}

/// An `Optional$ True` `Mode$ TgtChoose` Discard of a fixed amount from a player group (no target, no AnyNumber): each
/// discarding player is asked for an "up to NumCards" pick of their own hand, and the caster is never asked. The parser
/// and the Discard arm both read this; the generic caster yes/no is skipped for it.
inline bool optionalDiscardPick(const ScriptAbility &link)
{
    if (link.api != QLatin1String("Discard") ||
        link.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True") ||
        !discardModeIs(link, "TgtChoose") || link.has(QStringLiteral("AnyNumber")) ||
        link.has(QStringLiteral("ValidTgts")) || link.has(QStringLiteral("UnlessType")) ||
        link.has(QStringLiteral("DefinedCards"))) {
        return false;
    }
    const QString defined = link.param(QStringLiteral("Defined")).trimmed();
    return defined.isEmpty() || (defined != QLatin1String("ParentTarget") &&
                                 PlayerSpec::parse(defined).kind != PlayerSpec::Kind::Unsupported);
}

/// An `Optional$ True` `Mode$ Hand` Discard of a player group (`Defined$ Player`, `Opponent`, ...): the "may" belongs
/// to each player in the group, asked one at a time in turn order from the active player (CR 101.4), and a yes discards
/// that player's whole hand. The caster's own yes/no is skipped; the Discard arm asks each player. `Defined$ You` keeps
/// the ordinary caster question.
inline bool optionalHandDiscardEach(const ScriptAbility &link)
{
    if (link.api != QLatin1String("Discard") ||
        link.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True") || !discardModeIs(link, "Hand") ||
        link.has(QStringLiteral("AnyNumber")) || link.has(QStringLiteral("ValidTgts")) ||
        link.has(QStringLiteral("UnlessType")) || link.has(QStringLiteral("DefinedCards"))) {
        return false;
    }
    const QString defined = link.param(QStringLiteral("Defined")).trimmed();
    return !defined.isEmpty() && defined != QLatin1String("You") && defined != QLatin1String("ParentTarget") &&
           PlayerSpec::parse(defined).kind != PlayerSpec::Kind::Unsupported;
}

/// A fixed-count `Repeat` (no stop param, no own targets) whose pass holds an optional discard pick: what the next pass
/// asks depends on the hands the last pass left, so the resolver plans one pass, runs it, and pauses silently at the
/// marker before planning the next (the #2900 machinery, with no yes/no question). Every link of the pass must run
/// straight through. The parser (effects/repeat.cpp) and the resolver (repeat_expand.cpp, server_card_effects.cpp)
/// read this one predicate.
inline bool passAsks(const ScriptAbility &repeat, const QMap<QString, QString> &svars)
{
    if (repeat.api != QLatin1String("Repeat") || isOptionalRepeat(repeat) || !repeat.has(QStringLiteral("MaxRepeat")) ||
        repeat.has(QStringLiteral("ValidTgts")) || repeat.has(QStringLiteral("RepeatCheckSVar")) ||
        repeat.has(QStringLiteral("RepeatDefined")) || repeat.has(QStringLiteral("RepeatPresent")) ||
        repeat.has(QStringLiteral("RepeatOptional"))) {
        return false;
    }
    bool asks = false;
    int links = 0;
    for (QString key = repeat.param(QStringLiteral("RepeatSubAbility")).trimmed(); !key.isEmpty(); ++links) {
        const ScriptAbility link = ScriptAbility::parse(svars.value(key));
        if (!link.isValid() || links >= 8 || !plainInOptionalPass(link.api)) {
            return false;
        }
        asks = asks || optionalDiscardPick(link);
        key = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    return asks;
}

/// T8-964: a `Random$ True` Sacrifice asks nobody: the server draws the permanents from the named players' battlefields
/// with its RNG when the chain is planned (the arm leaves cards an earlier link already sends away out of the draw), so
/// it may follow earlier Sacrifices that were planned the same way. Only the fixed player groups and a literal amount
/// are read; any other parameter keeps the pick manual (the server's Sacrifice arm and its prompt:after-sacrifice
/// check read this same list; keep them in step).
inline bool randomSacrificeAsksNobody(const ScriptAbility &ability)
{
    if (ability.api != QLatin1String("Sacrifice") ||
        ability.param(QStringLiteral("Random")).trimmed() != QLatin1String("True")) {
        return false;
    }
    static const QSet<QString> common = {"SubAbility", "StackDescription", "SpellDescription", "AILogic", "SacValid"};
    for (const auto &pair : ability.params) {
        const QString value = pair.second.trimmed();
        bool literal = false;
        if (common.contains(pair.first) || pair.first.startsWith(QLatin1String("Condition")) ||
            pair.first.endsWith(QLatin1String("Description")) ||
            ((pair.first == QLatin1String("Random") || pair.first == QLatin1String("RememberSacrificed") ||
              pair.first == QLatin1String("ShowSacrificedCards")) &&
             value == QLatin1String("True")) ||
            (pair.first == QLatin1String("Defined") &&
             (value == QLatin1String("Targeted") || value == QLatin1String("You") || value == QLatin1String("Player") ||
              PlayerSpec::parse(value).isOpponentsOnly())) ||
            (pair.first == QLatin1String("Amount") && value.toInt(&literal) >= 0 && literal)) {
            continue;
        }
        return false;
    }
    return ability.has(QStringLiteral("SacValid"));
}

/// F1-4: a pick that asks nobody, so it may follow an earlier effect (the server collects the cards when the step
/// runs): "sacrifice this", "discard your hand" and "discard N at random" with a literal N, for a fixed player group.
/// Any other parameter keeps the pick manual (the server reads the same list; keep the two in step). The Discard
/// modes come from DiscardModeRule (the shared Mode$ table); QuietWithLiteralParams carries the literal-parameter
/// rule, so Defined and RevealDiscardAll stay prompted even though they are quiet at resolve.
inline bool unpromptedPick(const ScriptAbility &ability)
{
    static const QSet<QString> common = {"SubAbility", "StackDescription", "SpellDescription", "AILogic"};
    const bool sacrifice = ability.api == QLatin1String("Sacrifice");
    const DiscardModeRule *discardRule = ability.api == QLatin1String("Discard") ? discardModeRule(ability) : nullptr;
    if (!sacrifice && (!discardRule || !discardRule->unprompted)) {
        return false;
    }
    for (const auto &pair : ability.params) {
        if (common.contains(pair.first)) {
            continue;
        }
        // A Branch arm link carries its gate (`ConditionCheckSVar$` / `ConditionSVarCompare$`) and a side
        // description; neither asks anyone anything.
        if (pair.first.startsWith(QLatin1String("Condition")) || pair.first.endsWith(QLatin1String("Description"))) {
            continue;
        }
        const QString value = pair.second.trimmed();
        if (sacrifice) {
            // T6: a gate is read by the resolver when the step runs (LinkGate), and wording or display
            // parameters ask nothing: only the sacrificed cards matter here.
            if (pair.first.startsWith(QLatin1String("Condition")) ||
                pair.first.endsWith(QLatin1String("Description")) ||
                (pair.first == QLatin1String("ShowSacrificedCards") && value == QLatin1String("True"))) {
                continue;
            }
            if (pair.first == QLatin1String("SacValid") &&
                (value == QLatin1String("Self") || value == QLatin1String("Card.Self"))) {
                continue;
            }
            if (pair.first == QLatin1String("Defined") &&
                (value == QLatin1String("Self") || value == QLatin1String("Card.Self"))) {
                continue; // the source itself, which a missing Defined$ also names
            }
            if (pair.first == QLatin1String("Amount") && value == QLatin1String("1")) {
                continue;
            }
            if (pair.first == QLatin1String("RememberSacrificed") && value == QLatin1String("True")) {
                continue; // bookkeeping only: remembering what the pick took asks nothing
            }
            return false;
        }
        if (pair.first == QLatin1String("Mode") && value == QLatin1String(discardRule->mode)) {
            continue;
        }
        if (pair.first == QLatin1String("Defined") &&
            (value == QLatin1String("You") || value == QLatin1String("Player") ||
             PlayerSpec::parse(value).isOpponentsOnly() || isRememberedPlayer(value))) {
            // Q8a: a RepeatEach iteration's player is fixed, like the plain player groups.
            continue;
        }
        bool literal = false;
        if (pair.first == QLatin1String("NumCards") && discardRule->rule == PickRule::QuietWithLiteralParams &&
            value.toInt(&literal) >= 0 && literal) {
            continue;
        }
        if ((pair.first == QLatin1String("RememberDiscarded") || pair.first == QLatin1String("RememberSacrificed")) &&
            value == QLatin1String("True")) {
            continue; // bookkeeping only: remembering what the pick took asks nothing
        }
        return false;
    }
    return true;
}

/// G6-L1: an `Optional$` ("may") or an `UnlessCost$` asks its question when the step runs, whatever the link's API.
inline bool asksByModifier(const ScriptAbility &link)
{
    return link.has(QStringLiteral("Optional")) || link.has(QStringLiteral("UnlessCost"));
}

/// G6-L1: whether a Discard's `Mode$` leaves the cards to someone's choice when it resolves (Forge's DiscardEffect).
/// The shared table's `Hand`, `Defined`, `RevealDiscardAll` and `Random` rows choose nothing; `TgtChoose`,
/// `RevealYouChoose`, `RevealTgtChoose`, `YouChoose`, `LookYouChoose` and any other or missing mode ask.
inline bool discardModeAsks(const ScriptAbility &link)
{
    const DiscardModeRule *rule = discardModeRule(link);
    return !rule || rule->rule == PickRule::Asks;
}

/// G6-L1 (CR 608.2c): a Discard, Sacrifice or ChangeZone whose cards are chosen while it resolves: a Discard whose
/// `Mode$` asks (discardModeAsks), a Sacrifice that is not unpromptedPick (the source itself) nor a
/// randomSacrificeAsksNobody draw, or a ChangeZone pick (changeZoneModeAsks reads the shared key table: `ChangeType$`,
/// `Chooser$` or `ChooseFromDefined$`; `Hidden$` alone only says the move is not announced, so a `Defined$` card moved
/// with it asks nobody). It runs straight through a pause (plainBeforePause), yet asks its question when its step runs.
inline bool chosenPickAtResolve(const ScriptAbility &link)
{
    if (link.api == QLatin1String("Discard")) {
        return discardModeAsks(link);
    }
    if (link.api == QLatin1String("Sacrifice")) {
        return !unpromptedPick(link) && !randomSacrificeAsksNobody(link);
    }
    return changeZoneModeAsks(link);
}

/// review-G6-L4: whether an API's own effect asks nothing while it resolves, apart from its modifiers (asksByModifier)
/// and the chosen Discard / Sacrifice / ChangeZone picks (chosenPickAtResolve). Only an API audited against Forge's
/// effect is quiet (BlankLine, GainLife, LoseLife, Draw, Planeswalk, ChaosEnsues, Cleanup); every other API, a pick
/// such as Dig, Scry, Surveil, ChooseCard or Draft and any API not audited yet, counts as asking, the safe default.
/// This is not plainBeforePause: a plain link runs straight through a pause, yet a Dig still asks its pick when its
/// step runs.
inline bool apiQuietAtResolve(const QString &api)
{
    static const QSet<QString> quiet = {
        QStringLiteral("BlankLine"),  QStringLiteral("GainLife"),    QStringLiteral("LoseLife"), QStringLiteral("Draw"),
        QStringLiteral("Planeswalk"), QStringLiteral("ChaosEnsues"), QStringLiteral("Cleanup")};
    return quiet.contains(api);
}

/// G6-L1 / review-G6-L4: the one "asks at resolve" fact. Whether @p link may ask a pick (or a "may" / unless question)
/// when its step runs: a modifier (asksByModifier), a chosen Discard / Sacrifice / ChangeZone pick
/// (chosenPickAtResolve), or an API that is not audited quiet (apiQuietAtResolve). It does not read plainBeforePause.
inline bool asksPickAtResolve(const ScriptAbility &link)
{
    return asksByModifier(link) || chosenPickAtResolve(link) || !apiQuietAtResolve(link.api);
}

/// t8-995b (CR 608.2c): whether a plain Choices$ vote later in the chain must wait for @p earlier, because @p earlier
/// may ask its question when the chain runs (asksPickAtResolve). The vote waits for every link but one whose API is
/// audited quiet (apiQuietAtResolve) with no modifier and no chosen pick. review-G6-L4: this replaced L1's hard-coded
/// seven-API list with the same answers. asks_at_resolve_test (DifferencesFromPlainBeforePauseArePinned) pins the list
/// of 39 exceptions to plainBeforePause, and asks_pick_test's table pins each one's vote answer, bare and with each
/// modifier; a new API is decided in apiQuietAtResolve, not here.
inline bool voteWaitsFor(const ScriptAbility &earlier)
{
    return asksPickAtResolve(earlier);
}

/// F1-6 / F1-7: a chosen Discard or Sacrifice pick that may pause after an earlier link ran (CR 608.2c): optional /
/// any-number / remembered-discard / self-sacrifice / other non-TgtChoose discards stay manual behind earlier
/// hand/board changes; single- and multi-player Mode$ TgtChoose, RevealYouChoose, RevealTgtChoose or Random Discard
/// and non-Self Sacrifice (with literal integer or supported CountExpr amounts, including SubAbility$,
/// LinkGate/ConditionCheckSVar and an UnlessCost$) pause cleanly.
inline bool pausedPick(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr)
{
    const ScriptAbility clean = LinkGate::without(ability);
    const bool discard = clean.api == QLatin1String("Discard");
    if (!discard && clean.api != QLatin1String("Sacrifice")) {
        return false;
    }
    const QString validKey = discard ? QStringLiteral("DiscardValid") : QStringLiteral("SacValid");
    const QString amountKey = discard ? QStringLiteral("NumCards") : QStringLiteral("Amount");
    // TgtPrompt$ and SacMessage$ only word the question the client shows; ConditionDescription$ words the gate, which
    // LinkGate$ reads itself; an UnlessCost$ is asked when the step runs, in the resumed segment too.
    static const QSet<QString> ignored = {"StackDescription",
                                          "SpellDescription",
                                          "AILogic",
                                          "SubAbility",
                                          "ConditionCheckSVar",
                                          "ConditionSVarCompare",
                                          "TgtPrompt",
                                          "SacMessage",
                                          "OrOtherConditionSVarCompare",
                                          "ConditionDescription",
                                          "UnlessCost",
                                          "UnlessPayer",
                                          "UnlessSwitched"};
    for (const auto &pair : clean.params) {
        const QString value = pair.second.trimmed();
        if (ignored.contains(pair.first)) {
            continue;
        }
        // The cards the pick took are remembered when the resumed segment plans the link (the server's pick arm reads
        // the flag for every planned link), so the flag asks nothing more of the player.
        if (value == QLatin1String("True") &&
            pair.first == (discard ? QStringLiteral("RememberDiscarded") : QStringLiteral("RememberSacrificed"))) {
            continue;
        }
        if (pair.first == validKey) {
            if (value.isEmpty() ||
                (!discard && (value == QLatin1String("Self") || value == QLatin1String("Card.Self")))) {
                return false;
            }
            continue;
        }
        if (pair.first == amountKey) {
            bool literal = false;
            const int n = value.toInt(&literal);
            if (literal) {
                if (n < 1) {
                    return false;
                }
                continue;
            }
            if (!svars || !CountExpr::parseAmount(value, *svars).isSupported()) {
                return false;
            }
            continue;
        }
        // T8-592: `Destroy$ True` destroys the picked permanents instead of sacrificing them; the server's
        // sacrifice arm reads it the same way when the paused segment resumes.
        if (!discard && pair.first == QLatin1String("Destroy") && value == QLatin1String("True")) {
            continue;
        }
        if (pair.first == QLatin1String("Defined")) {
            // T8-592: ParentTarget is the earlier link's targeted player; the resumed segment carries that target
            // (the server resolves it the same way as for an unpaused link).
            if (value == QLatin1String("ParentTarget")) {
                continue;
            }
            if (PlayerSpec::parse(value).kind == PlayerSpec::Kind::Unsupported) {
                return false;
            }
            continue;
        }
        if (pair.first == QLatin1String("ValidTgts")) {
            const TargetSpec ts = TargetSpec::parse(value);
            if (ts.players == TargetSpec::None || ts.hasCards || !ts.isSupported()) {
                return false;
            }
            continue;
        }
        if (pair.first == QLatin1String("TargetMin") || pair.first == QLatin1String("TargetMax")) {
            bool ok = false;
            if (value.toInt(&ok) < (pair.first == QLatin1String("TargetMax") ? 1 : 0) || !ok) {
                return false;
            }
            continue;
        }
        // P1b: the caster picks from the player's revealed hand (the resolver asks the caster, with the hand shown).
        // RevealTgtChoose asks the link's target instead, still one prompt. A random discard asks nobody: the resolver
        // takes it when the step runs, against the live hand. The shared Mode$ table says which rows pause cleanly.
        if (discard && pair.first == QLatin1String("Mode")) {
            const DiscardModeRule *rule = discardModeRule(value);
            if (rule && rule->paused) {
                continue;
            }
            return false;
        }
        return false;
    }
    // T8-661: a Discard with no Defined$ or ValidTgts$ is the effect's controller's (the resolver defaults it to You).
    const DiscardModeRule *discardRule = discard ? discardModeRule(clean.param(QStringLiteral("Mode"))) : nullptr;
    return discard ? (discardRule && discardRule->paused)
                   // P6b: a Sacrifice with no SacValid$ takes the source (Forge's default Self), so it asks nobody
                   // either; the arm reads the same default.
                   : (clean.has(validKey) || !clean.has(QStringLiteral("SacValid")));
}

/// t8-1007b: the hidden key the resolver puts on each arm link of a Branch planned after a pause (branchPausable): the
/// Branch's gate is read once, at the first arm link the plan reaches, and that verdict holds for the arm's later
/// links. Its value names the Branch (where it starts in the chain). It ends in Description, so it is ignored as text.
inline QString pausedBranchKey()
{
    return QStringLiteral("BranchPausedDescription");
}

/// t8-1008: a plain "you may" on a Branch arm link the plan can ask once the Branch is read on the live board: the
/// caster decides (no OptionalDecider$, no other controller, no target), and the link is a built-in form whose "may" is
/// the generic yes/no the expansion asks for it (no handler asks it later, no cost).
inline bool lateOptionalArmForm(const ScriptAbility &link)
{
    static const QSet<QString> apis = {"PutCounter", "RemoveCounter", "GainLife", "LoseLife",   "Draw",
                                       "Token",      "Pump",          "PumpAll",  "Untap",      "Tap",
                                       "Destroy",    "DestroyAll",    "Mill",     "DealDamage", "DamageAll"};
    if (link.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True") || !apis.contains(link.api) ||
        link.has(QStringLiteral("OptionalDecider")) || link.has(QStringLiteral("ValidTgts")) ||
        link.has(QStringLiteral("UnlessCost")) || link.has(QStringLiteral("UnlessTriggerCost")) ||
        link.has(QStringLiteral("Controller")) || link.has(QStringLiteral("DefinedPlayer"))) {
        return false;
    }
    const QString defined = link.param(QStringLiteral("Defined")).trimmed();
    return !defined.startsWith(QLatin1String("Targeted"));
}

/// t8-1007: whether a Branch whose count an earlier link changes can be planned after a pause. @p earlier are the links
/// ahead of it, @p later the links after it along its SubAbility$. Every earlier link that writes is a plain
/// PutCounter / RemoveCounter, the condition reads no chain state, and the arms and the links after them run straight
/// through (only the last may be a link the resolver can't pause before), so the resolver pauses before the first arm
/// link and plans each arm link's own gate on the live board (CR 608.2c) instead of building a BranchGate. An arm link
/// may carry a plain Optional$ (lateOptionalArmForm, t8-1008): it is asked in the resumed segment, after the gates
/// pass.
inline bool branchPausable(const ScriptAbility &branch,
                           const QList<ScriptAbility> &earlier,
                           const QMap<QString, QString> &svars,
                           const QList<ScriptAbility> &later)
{
    linkfacts::Writes writes;
    bool wrote = false;
    for (const ScriptAbility &link : earlier) {
        if (linkfacts::Writes::isNeutral(link.api)) {
            continue;
        }
        if ((link.api != QLatin1String("PutCounter") && link.api != QLatin1String("RemoveCounter")) ||
            link.has(QStringLiteral("Optional")) || link.has(QStringLiteral("UnlessCost")) ||
            link.has(BranchPlan::sideKey())) { // an arm of another Branch is not a write this pause can stand behind
            return false;
        }
        writes.add(link);
        wrote = true;
    }
    if (!wrote || !linkfacts::conflicts(linkfacts::branchReads(branch, svars), writes)) {
        return false;
    }
    const QString name = branch.param(QStringLiteral("BranchConditionSVar")).trimmed();
    if (svarReadsChainState(svars.value(name, name), svars, false)) {
        return false;
    }
    const BranchPlan plan = BranchPlan::parse(branch, svars);
    if (!plan.reasons.isEmpty() || plan.links.isEmpty()) {
        return false;
    }
    QList<ScriptAbility> after = plan.links;
    after.append(later);
    int last = -1;
    for (int i = 0; i < after.size(); ++i) {
        if (after.at(i).api != QLatin1String("Cleanup")) {
            last = i;
        }
    }
    for (int i = 0; i < after.size(); ++i) {
        const ScriptAbility &link = after.at(i);
        // t8-1008: an arm link's plain "may" is asked by the plan once the Branch is read after the pause.
        const bool lateOptional = i < plan.links.size() && lateOptionalArmForm(link);
        // A LosesGame / WinsGame arm offers a concede prompt while planning (t8-385): it stays manual.
        if (link.api == QLatin1String("LosesGame") || link.api == QLatin1String("WinsGame") ||
            (link.has(QStringLiteral("Optional")) && !lateOptional) || link.has(QStringLiteral("UnlessCost")) ||
            link.has(QStringLiteral("ValidTgts")) || link.api == QLatin1String("Scry") ||
            link.api == QLatin1String("Surveil") || pausedPick(link, &svars)) {
            return false; // an arm that asks pauses on its own
        }
        if (i != last && link.api != QLatin1String("Cleanup") && !plainBeforePause(link.api)) {
            return false;
        }
    }
    return true;
}

} // namespace rules

#endif
