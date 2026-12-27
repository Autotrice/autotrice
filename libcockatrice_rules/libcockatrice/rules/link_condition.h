// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LINK_CONDITION_H
#define COCKATRICE_RULES_LINK_CONDITION_H

#include "card_script.h"
#include "defined_spec.h"
#include "effects/add_phase.h"
#include "link_facts.h"
#include "player_spec.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <algorithm>

namespace rules
{

/// T8-816: true when @p link puts the card an earlier ChooseCard chose from the library onto the battlefield
/// (`ChangeZone | Origin$ Library | Destination$ Battlefield | Defined$ ChosenCard`, no target). The resolver notes the
/// cards such a link really moves while it plans, so a later gate on the chosen card reads them as moved instead of
/// the board the move has not reached yet.
/// True when @p link carries no `Condition*` parameter besides ConditionDefined / ConditionPresent / ConditionCompare
/// (a turn, SVar or player guard the plan-time record cannot judge).
inline bool onlyChosenCardConditions(const ScriptAbility &link)
{
    for (const auto &entry : link.params) {
        if (entry.first.startsWith(QLatin1String("Condition")) && entry.first != QLatin1String("ConditionDefined") &&
            entry.first != QLatin1String("ConditionPresent") && entry.first != QLatin1String("ConditionCompare")) {
            return false;
        }
    }
    return true;
}

inline bool isRecordedChosenMove(const ScriptAbility &link)
{
    return onlyChosenCardConditions(link) && link.api == QLatin1String("ChangeZone") &&
           link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library") &&
           link.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield") &&
           link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ChosenCard") &&
           !link.has(QStringLiteral("ValidTgts")) && !link.has(QStringLiteral("ChangeType")) &&
           !link.has(QStringLiteral("GainControl"));
}

/// True when @p link changes nothing a gate on the chosen card's zone reads (T8-816): the recorded move itself, or the
/// look and the choice that name the card (neither moves a card).
inline bool leavesChosenCardZone(const ScriptAbility &link)
{
    return isRecordedChosenMove(link) || link.api == QLatin1String("ChooseCard") ||
           link.api == QLatin1String("PeekAndReveal");
}

/// True when @p link's gate reads the chosen card at all (`ConditionDefined$ Remembered`, a `ChosenCard` selector, no
/// other condition): the move's own `Card.Land+ChosenCard` gate, which a ChooseCard or PeekAndReveal does not disturb.
inline bool readsChosenCard(const ScriptAbility &link)
{
    return onlyChosenCardConditions(link) &&
           link.param(QStringLiteral("ConditionDefined")).trimmed() == QLatin1String("Remembered") &&
           link.param(QStringLiteral("ConditionPresent")).contains(QLatin1String("ChosenCard"));
}

/// True when @p link's gate counts the remembered cards that are the chosen card (`ConditionDefined$ Remembered` with
/// exactly `Card.ChosenCard+inZoneBattlefield` EQ0, the chosen card's zone alone): the form that reads the recorded
/// moves of isRecordedChosenMove.
inline bool readsChosenMoves(const ScriptAbility &link)
{
    return onlyChosenCardConditions(link) &&
           link.param(QStringLiteral("ConditionDefined")).trimmed() == QLatin1String("Remembered") &&
           link.param(QStringLiteral("ConditionPresent")).trimmed() ==
               QLatin1String("Card.ChosenCard+inZoneBattlefield") &&
           link.param(QStringLiteral("ConditionCompare")).trimmed() == QLatin1String("EQ0");
}

/**
 * RAMP-SEARCH: the `ConditionDefined$` / `ConditionPresent$` / `ConditionCompare$` gate on one chain link ("if you
 * control four or more lands, untap that land"; "put it onto the battlefield if it's a land card"). Only the two
 * readable forms are supported: `ConditionDefined$ Remembered` counts the remembered cards matching the selector; no
 * `ConditionDefined$` counts the permanents on the battlefield matching it (`YouCtrl` and the like are relative to the
 * effect's controller). `ConditionCompare$` is a literal such as `GE4`; the default is `GE1`. Anything else leaves
 * reasons non-empty.
 */
struct LinkCondition
{
    bool present = false;      ///< the link carries a ConditionPresent$
    bool onRemembered = false; ///< ConditionDefined$ Remembered: count the remembered cards, not the battlefield
    /// `ConditionPresent$ Player|Opponent|You` with `ConditionDefined$ Remembered`: count the remembered players
    /// (the form as written) instead of cards. Empty when the present word is a card selector.
    QString rememberedPlayerForm;
    /// `ConditionZone$` other than Battlefield (Graveyard, Hand, Exile, Library, Stack): count the cards of every
    /// player in that zone instead of the battlefield. Empty = the battlefield.
    QString zone;
    ValidSelector selector;
    ConditionCompare compare;
    /// Why it can't be evaluated, named by the value that is missing: `valid:<part>`, `defined:<form>`,
    /// `compare:<text>`, or `param:<api>.<key>` for the key's own shape.
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    /// Every condition key of @p link (a link with no condition parses as present == false, supported).
    static LinkCondition parse(const ScriptAbility &link)
    {
        LinkCondition out;
        const bool hasDefined = link.has(QStringLiteral("ConditionDefined"));
        const bool hasCompare = link.has(QStringLiteral("ConditionCompare"));
        const bool hasPresent = link.has(QStringLiteral("ConditionPresent"));
        const bool hasZone = link.has(QStringLiteral("ConditionZone"));
        const QString prefix = QStringLiteral("param:%1.").arg(link.api);
        if (!hasDefined && !hasCompare && !hasPresent) {
            // A zone alone is no count: Forge reads ConditionZone$ beside ConditionPresent$.
            if (hasZone) {
                out.reasons.append(prefix + QStringLiteral("ConditionPresent"));
            }
            return out;
        }
        if (!hasPresent) {
            out.reasons.append(prefix + QStringLiteral("ConditionPresent"));
            return out;
        }
        out.present = true;
        if (hasDefined) {
            const QString form = link.param(QStringLiteral("ConditionDefined")).trimmed();
            if (form == QLatin1String("Remembered")) {
                out.onRemembered = true;
            } else {
                // BLOCKER-ATTRIBUTION: name the form itself, not the API that asked for it.
                out.reasons.append(QStringLiteral("defined:") + form);
            }
        }
        const QString presentText = link.param(QStringLiteral("ConditionPresent")).trimmed();
        out.selector = ValidSelector::parse(presentText);
        if (out.onRemembered && !out.selector.isSupported()) {
            // A player word counts the remembered players: a PutCounter's RememberPut or a Discard's
            // RememberDiscardingPlayers fills them. Only the base words the resolver can match.
            const PlayerSpec who = PlayerSpec::parse(presentText);
            if (who.kind == PlayerSpec::Kind::Each || who.kind == PlayerSpec::Kind::Opponents ||
                who.kind == PlayerSpec::Kind::You) {
                out.rememberedPlayerForm = presentText;
            }
        }
        if (!out.selector.isSupported() && out.rememberedPlayerForm.isEmpty()) {
            if (out.selector.unsupported.isEmpty()) {
                out.reasons.append(prefix + QStringLiteral("ConditionPresent"));
            } else {
                for (const QString &part : out.selector.unsupported) {
                    out.reasons.append(QStringLiteral("valid:") + part);
                }
            }
        }
        if (hasCompare) {
            static const QRegularExpression form(QStringLiteral("^(GE|GT|LE|LT|EQ|NE)(\\d+)$"));
            const QString text = link.param(QStringLiteral("ConditionCompare")).trimmed();
            const QRegularExpressionMatch match = form.match(text);
            if (!match.hasMatch()) {
                out.reasons.append(QStringLiteral("compare:") + text);
            } else {
                const QString op = match.captured(1);
                out.compare.op = op == QLatin1String("GE")   ? ConditionCompare::GE
                                 : op == QLatin1String("GT") ? ConditionCompare::GT
                                 : op == QLatin1String("LE") ? ConditionCompare::LE
                                 : op == QLatin1String("LT") ? ConditionCompare::LT
                                 : op == QLatin1String("EQ") ? ConditionCompare::EQ
                                                             : ConditionCompare::NE;
                out.compare.value = match.captured(2).toInt();
            }
        }
        if (hasZone) {
            const QString zone = link.param(QStringLiteral("ConditionZone")).trimmed();
            static const QStringList zones = {"Graveyard", "Hand", "Exile", "Library", "Stack"};
            if (zone == QLatin1String("Battlefield")) {
                // The default zone: nothing to count differently.
            } else if (!zones.contains(zone)) {
                out.reasons.append(prefix + QStringLiteral("ConditionZone"));
            } else if (!out.onRemembered) {
                // Forge ignores ConditionZone when ConditionDefined$ names the objects to count.
                out.zone = zone;
            }
        }
        return out;
    }
};

/**
 * CONDITION-GATE: the generic `ConditionPresent$` / `ConditionDefined$` / `ConditionCompare$` (and `ConditionZone$
 * Battlefield`) gate on any chain link: the link runs only when the number of objects matching the selector satisfies
 * the compare (Forge's default GE1). The objects are the cards `ConditionDefined$` names (Self, Targeted,
 * ParentTarget, Enchanted, Equipped, Remembered, TriggeredCard, ChosenCard, Imprinted), or, without it, the permanents
 * on the battlefield (`YouCtrl` and the like relative to the effect's controller). The compare's operand may be an
 * SVar (`GEX`), and so may the selector's (`Card.cmcLEX`: SVar X); the caller checks that they can be counted.
 *
 * The resolver measures the gate when it plans the link and drops the keys from the link the effect sees (without()).
 * A few effects read the same keys themselves with their own meaning (readsItself()); the gate leaves them alone.
 */
struct LinkGate
{
    bool present = false;   ///< the link carries a gate the generic reader owns
    bool blessing = false;  ///< `Condition$ Blessing`: controller has the city's blessing
    bool turn = false;      ///< `ConditionPlayerTurn$`: whose turn it is, judged against the effect's controller
    bool turnWanted = true; ///< `ConditionPlayerTurn$ True` (it is the controller's turn) or `False`
    /// `ConditionManaSpent$ W U ...`: how many mana of each colour (W U B R G) the spell's cost must have spent.
    QList<int> manaNeeded;
    /// `ConditionManaNotSpent$ W U ...`: the spell's cost must not have spent all of these colours (the second link of
    /// a Mythos cycle, "instead if {G}{W} was spent").
    QList<int> manaNotNeeded;
    /// `Condition$ <named>` other than Blessing: the controller-side condition a static ability reads too
    /// (Threshold, Delirium, Metalcraft, Hellbent, Monarch, FatefulHour, MaxSpeed, PlayerTurn ...). Kicked, Evoked
    /// and OptionalCost belong to the cast-time readers, so they never land here.
    StaticCondition named;
    bool opponentTurn = false; ///< `ConditionOpponentTurn$`: the turn player is an opponent of the effect's controller
    bool firstCombat = false;  ///< `ConditionFirstCombat$`: this is the turn's first combat
    QList<int> phases;         ///< `ConditionPhases$`: the phase numbers the gate holds in (a range is expanded)
    bool hasPresence = false;  ///< ConditionPresent$/ConditionDefined$/ConditionCompare$/ConditionZone$
    bool onBattlefield = true; ///< no ConditionDefined$: count the battlefield
    /// `ConditionPresent$ Player|Opponent|You` with `ConditionDefined$ Remembered`: count the remembered players
    /// (the form as written) instead of cards. Empty when the present word is a card selector.
    QString rememberedPlayerForm;
    DefinedSpec defined;       ///< ConditionDefined$, when onBattlefield is false
    bool parentTarget = false; ///< ConditionDefined$ ParentTarget: the parent link's one card target
    /// ConditionDefined$ RememberedLKI: the remembered cards as they were when they left. Read like Remembered, but
    /// only when the selector reads what survives the move (types, colours, names), see lkiSelectorReadable().
    bool lki = false;
    bool lkiNeedsFacts = false; ///< a RememberedLKI selector the moved card cannot answer
    /// ConditionDefined$ Sacrificed: the cards the activated ability's cost sacrificed, read from the facts recorded
    /// when it was paid. The support check keeps the reason unless the ability's cost records them.
    bool sacrificed = false;
    /// ConditionDefined$ Returned: the cards the activated ability's cost returned to hand, read from the facts
    /// recorded when it was paid. Kept manual unless the ability's cost records them, like sacrificed.
    bool returned = false;
    /// ConditionDefined$ Discarded: the cards the activated ability's discard cost paid, read from the facts recorded
    /// when it was paid. Kept manual unless the ability's cost records them, like sacrificed.
    bool discarded = false;
    /// ConditionDefined$ Tapped: the permanents the activated ability's tapXType cost tapped, read from the facts
    /// recorded when it was paid. Kept manual unless the ability's cost records them, like sacrificed.
    bool tapped = false;
    /// `ConditionZone$` other than Battlefield (Graveyard, Hand, Exile, Library, Stack): count the cards of every
    /// player in that zone that match the selector. Empty = the battlefield. Ignored when ConditionDefined$ is set,
    /// as in Forge.
    QString zone;
    ValidSelector selector;
    ConditionCompare compare;
    /// `ConditionPresent2$` and its `ConditionCompare2$`: a second count over the same zone set, ANDed with the first
    /// ("if you control an artifact and an enchantment").
    bool hasSecondPresence = false;
    ValidSelector selector2;
    ConditionCompare compare2;
    /// `ConditionPlayerDefined$` / `ConditionPlayerContains$`: every player the latter names must be in the former set
    /// ("if the remembered player is you").
    QString playerDefined;
    QString playerContains;
    /// `ConditionChosenColor$`: a comma list of colour words; the colour the source permanent chose as it entered
    /// (a ChooseColor answer kept on the card) must be one of them. The token links of a card that enters with a
    /// colour choice run only for the colour it chose.
    QString chosenColor;
    /// `ConditionLifeTotal$` / `ConditionLifeAmount$`: whose life to read and how to compare it ("if an opponent has
    /// more life than you": `You` against `GTX`, X the greatest opponent life).
    QString lifeTotal;
    ConditionCompare lifeAmount;
    /// `ConditionNoDifferentColors$`: the cards that must all share one colour set ("destroy two target nonblack
    /// creatures unless either one is a color the other isn't").
    DefinedSpec noDifferentColors;
    /// The selector reads something an earlier link of the same resolve may change (counters, P/T, tapped, combat,
    /// attachment, zone). The gate is measured when the link is planned, before earlier links run, so such a gate
    /// behind another effect stays manual.
    bool stateDependent = false;
    /// The selector reads control (`YouCtrl` ...): only a board change (GainControl counts as one) can alter it.
    bool controlDependent = false;
    /// What the gate reads (F1-2). An earlier link that writes none of it can't change the gate's answer.
    linkfacts::Reads reads;
    /// Why it can't be measured: `valid:<part>`, `defined:<form>`, or `param:<api>.Condition*` for the keys' own shape.
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    static bool hasPresenceKeys(const ScriptAbility &link)
    {
        // T8-514: ConditionCompare$ belongs to the generic ConditionCheckSVar$ guard when the link has one (the
        // resolver measures it when the step is reached); it is no presence count of its own then.
        return link.has(QStringLiteral("ConditionPresent")) || link.has(QStringLiteral("ConditionDefined")) ||
               (link.has(QStringLiteral("ConditionCompare")) && !link.has(QStringLiteral("ConditionCheckSVar"))) ||
               link.has(QStringLiteral("ConditionZone"));
    }

    /// Forge's own presence keys (`IsPresent$` with `PresentCompare$` / `PresentZone$` / `PresentDefined$`), the
    /// spelling a DelayedTrigger, a trigger mode and an effect all share.
    static bool hasForgePresenceKeys(const ScriptAbility &link)
    {
        return link.has(QStringLiteral("IsPresent")) || link.has(QStringLiteral("PresentCompare")) ||
               link.has(QStringLiteral("PresentZone")) || link.has(QStringLiteral("PresentDefined"));
    }

    /// Whether the generic link gate owns the Forge presence keys of @p link. Only a link whose presence keys are
    /// not read by another reader: an activated ability's are its activation condition (the activation command reads
    /// them through StaticCondition), a spell's are its cast restriction (castTimingRefusal), a DelayedTrigger hands
    /// them to the trigger line it registers, and an ImmediateTrigger reads its own condition.
    static bool ownsForgePresence(const ScriptAbility &link)
    {
        // A link carrying both spellings keeps both for its own parser: one count can't stand for two gates.
        return !forgePresenceBelongsToAnotherReader(link) && hasForgePresenceKeys(link) && !hasPresenceKeys(link);
    }

    /// Whether @p link's Forge presence keys are read by something other than the generic link gate (an
    /// activated ability's activation command, a spell's cast-time restriction, a DelayedTrigger's trigger
    /// line, an ImmediateTrigger's own condition).
    static bool forgePresenceBelongsToAnotherReader(const ScriptAbility &link)
    {
        return link.kind == QLatin1String("AB") || link.kind == QLatin1String("SP") ||
               link.api == QLatin1String("DelayedTrigger") || link.api == QLatin1String("ImmediateTrigger");
    }

    static bool hasBlessingCondition(const ScriptAbility &link)
    {
        return link.param(QStringLiteral("Condition")).trimmed() == QLatin1String("Blessing");
    }

    static bool hasTurnKey(const ScriptAbility &link)
    {
        return link.has(QStringLiteral("ConditionPlayerTurn"));
    }

    static bool hasManaSpentKey(const ScriptAbility &link)
    {
        return link.has(QStringLiteral("ConditionManaSpent"));
    }

    /// `Condition$` values this gate owns: every named condition except the cast-time flags another reader takes
    /// (Kicked, Kicked 1, Kicked 2, Evoked, OptionalCost) and, on an activated ability, except the activation gate
    /// StaticCondition reads in the support check. Blessing has its own field, measured on any link.
    static bool hasNamedCondition(const ScriptAbility &link)
    {
        if (!link.has(QStringLiteral("Condition"))) {
            return false;
        }
        const QString name = link.param(QStringLiteral("Condition")).trimmed();
        if (name.isEmpty() || name == QLatin1String("Kicked") || name == QLatin1String("Evoked") ||
            name == QLatin1String("Surge") || name == QLatin1String("Blitzed") ||
            name == QLatin1String("OptionalCost")) {
            return false;
        }
        return name == QLatin1String("Blessing") || link.kind != QLatin1String("AB");
    }

    /// The rest of the shared `Condition*` family, owned here whatever API carries it.
    static bool hasOtherConditionKeys(const ScriptAbility &link)
    {
        return link.has(QStringLiteral("ConditionPhases")) || link.has(QStringLiteral("ConditionOpponentTurn")) ||
               link.has(QStringLiteral("ConditionFirstCombat")) || link.has(QStringLiteral("ConditionNotPresent")) ||
               link.has(QStringLiteral("ConditionPresent2")) || link.has(QStringLiteral("ConditionCompare2")) ||
               link.has(QStringLiteral("ConditionPlayerDefined")) ||
               link.has(QStringLiteral("ConditionPlayerContains")) || link.has(QStringLiteral("ConditionLifeTotal")) ||
               link.has(QStringLiteral("ConditionLifeAmount")) || link.has(QStringLiteral("ConditionManaNotSpent")) ||
               link.has(QStringLiteral("ConditionNoDifferentColors")) ||
               link.has(QStringLiteral("ConditionChosenColor"));
    }

    static bool hasKeys(const ScriptAbility &link)
    {
        return hasPresenceKeys(link) || ownsForgePresence(link) || hasBlessingCondition(link) || hasTurnKey(link) ||
               hasManaSpentKey(link) || hasNamedCondition(link) || hasOtherConditionKeys(link);
    }

    /// The colours `ConditionManaSpent$` names, as counts in WUBRG order; an empty list when a word isn't a colour.
    static QList<int> parseManaSpent(const QString &value)
    {
        static const QString letters = QStringLiteral("WUBRG");
        QList<int> out(5, 0);
        const QStringList words = value.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (words.isEmpty()) {
            return {};
        }
        for (const QString &word : words) {
            const int index = word.size() == 1 ? static_cast<int>(letters.indexOf(word.at(0))) : -1;
            if (index < 0) {
                return {};
            }
            ++out[index];
        }
        return out;
    }

    /// `ConditionPhases$`: a comma list of phase names or `A->B` ranges (Forge's PhaseType.parseRange), as the phase
    /// numbers addphase::phaseNumber names. `Main` is both main phases, like AddPhase's own reader.
    static bool parsePhases(const QString &text, QList<int> *out)
    {
        QList<int> phases;
        for (const QString &raw : text.split(QLatin1Char(','))) {
            const QString item = raw.trimmed();
            if (item.isEmpty()) {
                return false;
            }
            if (item == QLatin1String("Main")) { // both main phases
                if (!phases.contains(3)) {
                    phases.append(3);
                }
                if (!phases.contains(9)) {
                    phases.append(9);
                }
                continue;
            }
            int start = -1;
            int end = -1;
            if (item.contains(QLatin1String("->"))) {
                const QStringList ends = item.split(QLatin1String("->"));
                if (ends.size() != 2 || !addphase::phaseNumber(ends.at(0).trimmed(), &start) ||
                    !addphase::phaseNumber(ends.at(1).trimmed(), &end) || start > end) {
                    return false;
                }
            } else if (!addphase::phaseNumber(item, &start)) {
                return false;
            } else {
                end = start;
            }
            for (int phase = start; phase <= end; ++phase) {
                if (!phases.contains(phase)) {
                    phases.append(phase);
                }
            }
        }
        if (out) {
            *out = phases;
        }
        return !phases.isEmpty();
    }

    /// The player forms this gate can name: the ones a resolve can read without remembering players across links.
    /// `Remembered` names the players this resolve remembered (a damage link's damaged player, a discard's
    /// discarding player), resolved on the server from the resolve's remembered set or the source's stored one.
    static bool playerFormReadable(const QString &form)
    {
        using Kind = PlayerSpec::Kind;
        const PlayerSpec spec = PlayerSpec::parse(form);
        return spec.kind != Kind::Unsupported;
    }

    /// The `ConditionDefined$` forms the resolve can name as cards: one whitelist shared by the generic gate, the
    /// ImmediateTrigger and Effect condition readers and the Choose family, so a form is added once.
    /// linkgate::definedCards on the server reads each of them.
    static bool definedForm(const DefinedSpec &spec)
    {
        using Kind = DefinedSpec::Kind;
        static const QList<Kind> readable = {Kind::Self,
                                             Kind::Targeted,
                                             Kind::Enchanted,
                                             Kind::Equipped,
                                             Kind::Remembered,
                                             Kind::Triggered,
                                             Kind::TriggeredNew,
                                             Kind::TriggeredAttacker,
                                             Kind::TriggeredBlocker,
                                             Kind::TriggeredTarget,
                                             Kind::TriggeredSource,
                                             Kind::TriggeredSpellAbilityTargets,
                                             Kind::ChosenCard,
                                             Kind::Imprinted,
                                             Kind::OriginalHost,
                                             Kind::Sacrificed,
                                             Kind::DiscardedCards};
        if (spec.kind == Kind::StackObject) {
            // STACK-OBJECTS: the spell a SpellCast trigger is about.
            return spec.stackRef == DefinedSpec::StackRef::TriggeredSpellAbility;
        }
        return spec.isSupported() && readable.contains(spec.kind);
    }

    /// The same whitelist for a written form (`ConditionDefined$ <form>`).
    static bool definedForm(const QString &form)
    {
        return definedForm(DefinedSpec::parse(form));
    }

    /// Effects that read these keys themselves (RAMP-SEARCH Untap/ChangeZone from the library, DelayedTrigger's
    /// remembered objects, ImmediateTrigger, Tap/Untap), so the generic gate stays out of their way.
    static bool readsItself(const ScriptAbility &link)
    {
        const QString &api = link.api;
        if (api == QLatin1String("ImmediateTrigger") || api == QLatin1String("DelayedTrigger")) {
            return true;
        }
        // H8: only the untap of the remembered cards counts its own gate (UntapRememberedEffect). Every other Tap and
        // Untap ("untap it if the land was nonbasic", "tap it if it is untapped") is gated by the generic reader.
        if (api == QLatin1String("Untap")) {
            return !link.has(QStringLiteral("ValidTgts")) &&
                   link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered");
        }
        // J4d: only the move of the remembered cards reads its own gate; a plain search ("if you control four or fewer
        // lands, search your library...") is gated by the generic reader like any other link.
        return api == QLatin1String("ChangeZone") &&
               link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library") &&
               link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered");
    }

    /// F3-11: whether a `ConditionDefined$ RememberedLKI` selector reads only what a card keeps after it left the
    /// battlefield. Control, counters, P/T, combat and attachment state, and tokens (which no longer exist) are the
    /// last-known state the server does not keep, so those stay manual.
    static bool lkiSelectorReadable(const QString &present)
    {
        static const QRegularExpression lost(
            QStringLiteral("Ctrl|[Cc]ontroll|counters_|[Pp]ower|[Tt]oughness|[Tt]apped|[Aa]ttacking|[Bb]locking|"
                           "[Bb]locked|[Uu]nblocked|[Dd]amaged|[Aa]ttached|[Ee]nchanted|[Ee]quipped|inZone|[Ss]ick|"
                           "[Tt]oken|[Ff]aceDown"));
        return !lost.match(present).hasMatch();
    }

    static LinkGate parse(const ScriptAbility &link)
    {
        LinkGate out;
        const bool forge = ownsForgePresence(link);
        const bool readConditions = !readsItself(link);
        if (!forge && (!hasKeys(link) || !readConditions)) {
            return out;
        }
        out.present = true;
        const QString prefix = QStringLiteral("param:%1.").arg(link.api);
        // Two presence spellings on one link: the Condition* gate is measured, but nothing here reads the Forge
        // keys (ownsForgePresence is false), so the effect parser would ignore them. Name them and stay manual:
        // one count can't stand for two gates. Another reader (an AB, a spell's cast restriction, a DelayedTrigger)
        // keeps its own keys.
        if (!forge && !forgePresenceBelongsToAnotherReader(link) && hasForgePresenceKeys(link) &&
            hasPresenceKeys(link)) {
            for (const QString &key : {QStringLiteral("IsPresent"), QStringLiteral("PresentCompare"),
                                       QStringLiteral("PresentZone"), QStringLiteral("PresentDefined")}) {
                if (link.has(key)) {
                    out.reasons.append(prefix + key);
                }
            }
        }
        if (readConditions) {
            out.blessing = hasBlessingCondition(link);
            if (hasTurnKey(link)) {
                const QString turn = link.param(QStringLiteral("ConditionPlayerTurn")).trimmed();
                out.turn = turn == QLatin1String("True") || turn == QLatin1String("False");
                out.turnWanted = turn == QLatin1String("True");
                if (!out.turn) {
                    out.reasons.append(prefix + QStringLiteral("ConditionPlayerTurn"));
                }
            }
            if (hasManaSpentKey(link)) {
                out.manaNeeded = parseManaSpent(link.param(QStringLiteral("ConditionManaSpent")));
                if (out.manaNeeded.isEmpty()) {
                    out.reasons.append(prefix + QStringLiteral("ConditionManaSpent"));
                }
            }
            if (hasNamedCondition(link) && !out.blessing) {
                // T5A: `Condition$ <named>` is the named condition a static ability reads (StaticCondition): judge
                // it from the board the same way.
                ScriptAbility namedOnly;
                namedOnly.kind = link.kind;
                namedOnly.api = link.api;
                namedOnly.params.append({QStringLiteral("Condition"), link.param(QStringLiteral("Condition"))});
                out.named = StaticCondition::parseParams(namedOnly);
                out.reasons.append(out.named.reasons);
                // A named condition counts the board (graveyard, artifacts, hand ...): an earlier link may change it.
                // A cast flag (`Kicked <n>`, `Bargain`) is fixed when the spell was cast, so no link of the resolve
                // can.
                // Threshold and Delirium read only the caster's graveyard (a zone other than the ones with a fact of
                // their own), Hellbent only the hand: a link that doesn't move cards through them can't change them.
                // A gated link that remembers what it produced stays manual after an earlier link: when the gate is
                // false the producer is skipped and a later ungated RememberedCard tail has nothing to read.
                bool remembers = false;
                for (const auto &param : link.params) {
                    remembers = remembers || param.first.startsWith(QLatin1String("Remember"));
                }
                if (StaticCondition::isCastFlag(out.named.named)) {
                } else if (out.named.named == QLatin1String("Threshold") ||
                           out.named.named == QLatin1String("Delirium")) {
                    out.reads.facts.bits |= linkfacts::Other;
                } else if (!remembers && out.named.named == QLatin1String("Hellbent")) {
                    out.reads.facts.bits |= linkfacts::Hand;
                } else {
                    out.reads.facts.add(linkfacts::Facts::everything());
                }
            }
            if (link.has(QStringLiteral("ConditionOpponentTurn"))) {
                out.opponentTurn = link.param(QStringLiteral("ConditionOpponentTurn"))
                                       .trimmed()
                                       .compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
                if (!out.opponentTurn) {
                    out.reasons.append(prefix + QStringLiteral("ConditionOpponentTurn"));
                }
            }
            if (link.has(QStringLiteral("ConditionFirstCombat"))) {
                out.firstCombat = link.param(QStringLiteral("ConditionFirstCombat"))
                                      .trimmed()
                                      .compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
                if (!out.firstCombat) {
                    out.reasons.append(prefix + QStringLiteral("ConditionFirstCombat"));
                }
            }
            if (link.has(QStringLiteral("ConditionPhases"))) {
                if (!parsePhases(link.param(QStringLiteral("ConditionPhases")), &out.phases)) {
                    out.reasons.append(prefix + QStringLiteral("ConditionPhases"));
                }
            }
            if (link.has(QStringLiteral("ConditionManaNotSpent"))) {
                out.manaNotNeeded = parseManaSpent(link.param(QStringLiteral("ConditionManaNotSpent")));
                if (out.manaNotNeeded.isEmpty()) {
                    out.reasons.append(prefix + QStringLiteral("ConditionManaNotSpent"));
                }
            }
            if (link.has(QStringLiteral("ConditionLifeTotal")) || link.has(QStringLiteral("ConditionLifeAmount"))) {
                if (!link.has(QStringLiteral("ConditionLifeTotal"))) {
                    out.reasons.append(prefix + QStringLiteral("ConditionLifeTotal"));
                } else if (!link.has(QStringLiteral("ConditionLifeAmount"))) {
                    out.reasons.append(prefix + QStringLiteral("ConditionLifeAmount"));
                } else {
                    out.lifeTotal = link.param(QStringLiteral("ConditionLifeTotal")).trimmed();
                    if (!playerFormReadable(out.lifeTotal)) {
                        out.reasons.append(prefix + QStringLiteral("ConditionLifeTotal"));
                    }
                    if (!ConditionCompare::parse(link.param(QStringLiteral("ConditionLifeAmount")).trimmed(),
                                                 out.lifeAmount)) {
                        out.reasons.append(prefix + QStringLiteral("ConditionLifeAmount"));
                    }
                    out.reads.facts.bits |= linkfacts::Life; // a life total an earlier link may change
                }
            }
            if (link.has(QStringLiteral("ConditionPlayerContains"))) {
                out.playerDefined = link.param(QStringLiteral("ConditionPlayerDefined")).trimmed();
                out.playerContains = link.param(QStringLiteral("ConditionPlayerContains")).trimmed();
                out.reads.facts.bits |= linkfacts::Control; // a player is named through what they control
                if (!playerFormReadable(out.playerContains)) {
                    out.reasons.append(prefix + QStringLiteral("ConditionPlayerContains"));
                }
                // The set to be contained in is required: without it the empty defined form names nobody and the
                // gate would depend on what that returns.
                if (out.playerDefined.isEmpty() || !playerFormReadable(out.playerDefined)) {
                    out.reasons.append(prefix + QStringLiteral("ConditionPlayerDefined"));
                }
            }
            if (link.has(QStringLiteral("ConditionNoDifferentColors"))) {
                const QString form = link.param(QStringLiteral("ConditionNoDifferentColors")).trimmed();
                out.noDifferentColors = DefinedSpec::parse(form);
                if (!definedForm(out.noDifferentColors)) {
                    out.reasons.append(prefix + QStringLiteral("ConditionNoDifferentColors"));
                } else {
                    // The colours of the named cards: an effect that changes them disturbs this gate.
                    out.reads.facts = linkfacts::Facts::everything();
                }
            }
            if (link.has(QStringLiteral("ConditionChosenColor"))) {
                static const QStringList colors = {"white", "blue", "black", "red", "green"};
                QStringList chosen;
                bool readable = true;
                for (const QString &raw : link.param(QStringLiteral("ConditionChosenColor")).split(QLatin1Char(','))) {
                    const QString color = raw.trimmed().toLower();
                    if (!colors.contains(color)) {
                        readable = false;
                    } else if (!chosen.contains(color)) {
                        chosen.append(color);
                    }
                }
                if (!readable || chosen.isEmpty()) {
                    out.reasons.append(prefix + QStringLiteral("ConditionChosenColor"));
                } else {
                    out.chosenColor = chosen.join(QLatin1Char(','));
                }
            }
        }
        static const QRegularExpression changing(
            QStringLiteral("counters_|[Pp]ower|[Tt]oughness|[Tt]apped|[Aa]ttacking|[Bb]locking|[Dd]amaged|"
                           "[Aa]ttached|[Ee]nchanted|[Ee]quipped|inZone|[Ss]ick"));
        static const QRegularExpression control(QStringLiteral("Ctrl|[Cc]ontroll"));
        if (forge) {
            // Forge's own presence keys on a non-activated link: the resolver measures them like a
            // ConditionPresent$ gate (IsPresent$ is the selector, PresentCompare$ the count, PresentZone$ the
            // zone list and PresentDefined$ the objects).
            if (!link.has(QStringLiteral("IsPresent"))) {
                for (const QString &key : {QStringLiteral("PresentCompare"), QStringLiteral("PresentZone"),
                                           QStringLiteral("PresentDefined")}) {
                    if (link.has(key)) {
                        out.reasons.append(prefix + key);
                    }
                }
                out.onBattlefield = false;
                return out;
            }
            out.hasPresence = true;
            const QString present = link.param(QStringLiteral("IsPresent")).trimmed();
            out.selector = ValidSelector::parse(present, true, false, false, false, true);
            for (const QString &part : out.selector.unsupported) {
                out.reasons.append(QStringLiteral("valid:") + part);
            }
            if (!out.selector.isSupported() && out.selector.unsupported.isEmpty()) {
                out.reasons.append(prefix + QStringLiteral("IsPresent"));
            }
            out.stateDependent = changing.match(present).hasMatch();
            out.controlDependent = control.match(present).hasMatch();
            out.reads.facts = linkfacts::selectorFacts(present);
            if (link.has(QStringLiteral("PresentDefined"))) {
                out.onBattlefield = false;
                const QString form = link.param(QStringLiteral("PresentDefined")).trimmed();
                out.parentTarget = form == QLatin1String("ParentTarget");
                out.lki = form == QLatin1String("RememberedLKI");
                out.defined = DefinedSpec::parse(out.lki ? QStringLiteral("Remembered") : form);
                if (out.lki && !lkiSelectorReadable(present)) {
                    out.reasons.append(QStringLiteral("defined:") + form);
                }
                // STACK-OBJECTS: `ConditionDefined$ TriggeredSpellAbility` reads the spell a SpellCast trigger is
                // about (the link gate names it from the offer's record).
                if (!out.parentTarget && !definedForm(out.defined)) {
                    out.reasons.append(QStringLiteral("defined:") + form);
                }
                out.reads.onTargeted = !out.parentTarget && out.defined.kind == DefinedSpec::Kind::Targeted &&
                                       !link.has(QStringLiteral("ValidTgts"));
                if (link.has(QStringLiteral("PresentZone")) &&
                    link.param(QStringLiteral("PresentZone")).contains(QLatin1String("Hand"))) {
                    out.reasons.append(QStringLiteral("zone:Hand"));
                }
            } else if (link.has(QStringLiteral("PresentZone"))) {
                // A zone list ("a Desert on the battlefield or in your graveyard"): every listed zone counts.
                static const QSet<QString> knownZones = {QStringLiteral("Battlefield"), QStringLiteral("Graveyard"),
                                                         QStringLiteral("Hand"),        QStringLiteral("Exile"),
                                                         QStringLiteral("Library"),     QStringLiteral("Stack")};
                QStringList zones;
                for (const QString &raw : link.param(QStringLiteral("PresentZone")).split(QLatin1Char(','))) {
                    const QString zone = raw.trimmed();
                    if (!knownZones.contains(zone)) {
                        out.reasons.append(QStringLiteral("zone:") + zone);
                    } else if (!zones.contains(zone)) {
                        zones.append(zone);
                    }
                }
                out.zone = zones.join(QLatin1Char(','));
                out.reads.facts.bits &= ~static_cast<quint32>(linkfacts::Members);
                for (const QString &zone : zones) {
                    out.reads.facts.bits |= zone == QLatin1String("Battlefield") ? linkfacts::Members
                                            : zone == QLatin1String("Hand")      ? linkfacts::Hand
                                            : zone == QLatin1String("Library")   ? linkfacts::Library
                                                                                 : linkfacts::Other;
                }
            } else {
                out.reads.facts.bits |= linkfacts::Members; // counts the permanents on the battlefield
            }
            if (link.has(QStringLiteral("PresentCompare")) &&
                !ConditionCompare::parse(link.param(QStringLiteral("PresentCompare")), out.compare)) {
                out.reasons.append(QStringLiteral("compare:") + link.param(QStringLiteral("PresentCompare")).trimmed());
            }
            return out;
        }
        out.hasPresence = hasPresenceKeys(link) || link.has(QStringLiteral("ConditionNotPresent")) ||
                          link.has(QStringLiteral("ConditionPresent2"));
        if (!out.hasPresence) {
            // A second compare with no second count: this early return used to drop it and without() then stripped
            // the key, so the link ran as if the compare were not there. Name it and stay manual instead.
            if (link.has(QStringLiteral("ConditionCompare2"))) {
                out.reasons.append(prefix + QStringLiteral("ConditionCompare2"));
            }
            out.onBattlefield = false;
            return out;
        }
        // Forge: ConditionNotPresent$ replaces ConditionPresent$ and compares EQ0 (ConditionCompare$ applies only to
        // the latter).
        const bool notPresent = link.has(QStringLiteral("ConditionNotPresent"));
        if (!notPresent && !link.has(QStringLiteral("ConditionPresent"))) {
            // Forge reads the second count only beside the first.
            if (link.has(QStringLiteral("ConditionPresent2"))) {
                out.reasons.append(prefix + QStringLiteral("ConditionPresent2"));
            }
            // H8: Forge only tests the defined cards against ConditionPresent$; `ConditionDefined$ Targeted` alone
            // ("untap it") names what the link acts on and gates nothing.
            if (link.has(QStringLiteral("ConditionDefined")) && !link.has(QStringLiteral("ConditionCompare")) &&
                !link.has(QStringLiteral("ConditionZone"))) {
                out.hasPresence = false;
                out.onBattlefield = false;
                return out;
            }
            out.reasons.append(prefix + QStringLiteral("ConditionPresent"));
            return out;
        }
        const QString present = (notPresent ? link.param(QStringLiteral("ConditionNotPresent"))
                                            : link.param(QStringLiteral("ConditionPresent")))
                                    .trimmed();
        if (notPresent) {
            out.compare.op = ConditionCompare::EQ;
            out.compare.value = 0;
        }
        // SELX: the selector may read an SVar the ability carries (`Card.cmcLEX`, `Permanent.cmcLEY`); the caller
        // checks that the named value can be counted, and the resolver binds it before matching.
        out.selector = ValidSelector::parse(present, /*allowX=*/true, /*allowY=*/true, /*allowCombatRefs=*/false,
                                            /*allowNamedVar=*/false,
                                            /*allowSpellBase=*/true); // J5e: `Spell.Blue` on a targeted spell
        const QString definedConditionForm = link.has(QStringLiteral("ConditionDefined"))
                                                 ? link.param(QStringLiteral("ConditionDefined")).trimmed()
                                                 : QString();
        if ((definedConditionForm == QLatin1String("Remembered") ||
             definedConditionForm == QLatin1String("RememberedLKI")) &&
            !out.selector.isSupported()) {
            // A player word counts the remembered players an earlier link produced (a PutCounter's RememberPut):
            // only the base words the resolver can match.
            const PlayerSpec who = PlayerSpec::parse(present);
            if (who.kind == PlayerSpec::Kind::Each || who.kind == PlayerSpec::Kind::Opponents ||
                who.kind == PlayerSpec::Kind::You) {
                out.rememberedPlayerForm = present;
            }
        }
        if (out.rememberedPlayerForm.isEmpty()) {
            for (const QString &part : out.selector.unsupported) {
                out.reasons.append(QStringLiteral("valid:") + part);
            }
        }
        if (!out.selector.isSupported() && out.selector.unsupported.isEmpty() && out.rememberedPlayerForm.isEmpty()) {
            out.reasons.append(prefix + QStringLiteral("ConditionPresent"));
        }
        out.stateDependent = changing.match(present).hasMatch();
        out.controlDependent = control.match(present).hasMatch();
        if (link.has(QStringLiteral("ConditionDefined"))) {
            out.onBattlefield = false;
            const QString form = link.param(QStringLiteral("ConditionDefined")).trimmed();
            out.parentTarget = form == QLatin1String("ParentTarget");
            out.sacrificed = form == QLatin1String("Sacrificed");
            out.returned = form == QLatin1String("Returned");
            out.discarded = DefinedSpec::parse(form).kind == DefinedSpec::Kind::DiscardedCards;
            out.lki = form == QLatin1String("RememberedLKI");
            out.defined = DefinedSpec::parse(out.lki ? QStringLiteral("Remembered") : form);
            out.tapped = out.defined.kind == DefinedSpec::Kind::PaidTapped;
            // The moved card can no longer answer such a selector: it needs the facts a `Destroy | RememberLKI$`
            // recorded (the caller checks that one runs first; the resolver refuses a card without them).
            out.lkiNeedsFacts = out.lki && !lkiSelectorReadable(present);
            // TopOfLibrary is read by the generic gate only (linkgate::definedCards names the caster's top card); the
            // other readers of definedForm() have no library to look in.
            const bool topOfLibrary = out.defined.kind == DefinedSpec::Kind::TopOfLibrary;
            if (!out.parentTarget && !out.sacrificed && !out.returned && !out.tapped && !topOfLibrary &&
                !definedForm(out.defined)) {
                out.reasons.append(QStringLiteral("defined:") + form);
            }
        }
        if (!out.sacrificed && !out.returned && !out.tapped &&
            !out.discarded) { // the paid cards were fixed when the cost was paid: no earlier link changes them
            out.reads.facts = linkfacts::selectorFacts(present);
        }
        if (out.defined.kind == DefinedSpec::Kind::TopOfLibrary) {
            out.reads.facts.bits |= linkfacts::Library; // the top card changes when an earlier link moves a card
        }
        if (out.onBattlefield) {
            out.reads.facts.bits |= linkfacts::Members; // counts the permanents on the battlefield
        }
        // "That creature" with no target of its own is last-known information if an earlier link moved it.
        out.reads.onTargeted = !out.onBattlefield && !out.parentTarget &&
                               out.defined.kind == DefinedSpec::Kind::Targeted &&
                               !link.has(QStringLiteral("ValidTgts"));
        {
            // `Card.Self+counters_GE3_X` counts the source alone. Its reads still carry Members, so a Token link conflicts
            // (conflicts() counts tokens); selfOnly only picks the refusal label.
            static const QRegularExpression selfOnly(QStringLiteral("^[A-Za-z]+\\.Self(\\+[^,]*)?$"));
            out.reads.selfOnly = out.onBattlefield && !notPresent && !link.has(QStringLiteral("ConditionDefined")) &&
                                 !link.has(QStringLiteral("ConditionZone")) &&
                                 !link.has(QStringLiteral("ConditionPresent2")) &&
                                 !link.has(QStringLiteral("ConditionCompare2")) && selfOnly.match(present).hasMatch();
        }
        if (link.has(QStringLiteral("ConditionZone"))) {
            const QString zone = link.param(QStringLiteral("ConditionZone")).trimmed();
            static const QStringList zones = {"Graveyard", "Hand", "Exile", "Library", "Stack"};
            if (zone != QLatin1String("Battlefield")) {
                if (!zones.contains(zone)) {
                    out.reasons.append(prefix + QStringLiteral("ConditionZone"));
                } else if (link.has(QStringLiteral("ConditionDefined"))) {
                    // Forge ignores ConditionZone when ConditionDefined$ names the objects to count; the defined
                    // read below is the gate.
                } else {
                    out.zone = zone;
                    // The count reads which cards are in that zone: only a move can change it.
                    out.reads.facts.bits &= ~static_cast<quint32>(linkfacts::Members);
                    out.reads.facts.bits |= zone == QLatin1String("Hand")      ? linkfacts::Hand
                                            : zone == QLatin1String("Library") ? linkfacts::Library
                                                                               : linkfacts::Other;
                }
            }
        }
        // ConditionPresent2$ is a second count over the same zone set, only read beside ConditionPresent$ (Forge).
        if (link.has(QStringLiteral("ConditionPresent2"))) {
            if (!link.has(QStringLiteral("ConditionPresent"))) {
                out.reasons.append(prefix + QStringLiteral("ConditionPresent2"));
            } else if (link.has(QStringLiteral("ConditionDefined"))) {
                // The second count reads the zone set, not the defined cards: one defined form can't stand for two.
                out.reasons.append(prefix + QStringLiteral("ConditionPresent2"));
            } else {
                out.hasSecondPresence = true;
                const QString present2 = link.param(QStringLiteral("ConditionPresent2")).trimmed();
                out.selector2 = ValidSelector::parse(present2, true, false, false, false, true);
                for (const QString &part : out.selector2.unsupported) {
                    out.reasons.append(QStringLiteral("valid:") + part);
                }
                if (!out.selector2.isSupported() && out.selector2.unsupported.isEmpty()) {
                    out.reasons.append(prefix + QStringLiteral("ConditionPresent2"));
                }
                out.stateDependent = out.stateDependent || changing.match(present2).hasMatch();
                out.controlDependent = out.controlDependent || control.match(present2).hasMatch();
                out.reads.facts.add(linkfacts::selectorFacts(present2));
                if (link.has(QStringLiteral("ConditionCompare2"))) {
                    if (!ConditionCompare::parse(link.param(QStringLiteral("ConditionCompare2")).trimmed(),
                                                 out.compare2)) {
                        out.reasons.append(prefix + QStringLiteral("ConditionCompare2"));
                    }
                }
            }
        } else if (link.has(QStringLiteral("ConditionCompare2"))) {
            out.reasons.append(prefix + QStringLiteral("ConditionCompare2"));
        }
        if (link.has(QStringLiteral("ConditionDefined2"))) {
            out.reasons.append(prefix + QStringLiteral("ConditionDefined2"));
        }
        if (!notPresent && link.has(QStringLiteral("ConditionCompare")) &&
            !ConditionCompare::parse(link.param(QStringLiteral("ConditionCompare")).trimmed(), out.compare)) {
            out.reasons.append(prefix + QStringLiteral("ConditionCompare"));
        }
        return out;
    }

    /// `Count$CardPower` / `Count$CardToughness` read the source's own P/T: a plain card move (the source is not the
    /// card that moved) leaves them alone, while an earlier link that pumps, puts counters on, damages or sacrifices
    /// it does not. Read conservatively: power, toughness and counters together.
    static bool sourceStatStable(const QString &svar, const linkfacts::Writes &writes)
    {
        const QString expr = svar.trimmed();
        if (expr != QLatin1String("Count$CardPower") && expr != QLatin1String("Count$CardToughness")) {
            return false;
        }
        linkfacts::Reads reads;
        reads.facts.bits = linkfacts::Power | linkfacts::Counters;
        return !linkfacts::conflicts(reads, writes);
    }

    /// Whether the `X` of the selector (the SVar's text @p svar) still reads the same after the earlier links of the
    /// resolve: a count fixed when the spell was cast never changes, the controller's player counters survive plain
    /// card moves, and a count over the board stands when no earlier link writes what it reads.
    static bool xStableAfter(const QString &svar, bool onlyMovesEarlier, const linkfacts::Writes &writes)
    {
        const QString expr = svar.trimmed();
        return linkfacts::castFixedCount(expr) ||  // P6a: counts fixed at cast read no board fact
               linkfacts::eventFixedCount(expr) || // the trigger event's record is not changed by a link
               linkfacts::svarStableAfter(expr, writes) || sourceStatStable(expr, writes) ||
               (onlyMovesEarlier && expr.startsWith(QLatin1String("Count$YourCounters")));
    }

    /// Whether @p turnPlayerId is on the same team as @p controllerId. No team formats are modelled here ("your
    /// team is you", as ValidSelector reads `YourTeamCtrl`), so only the same player is on the team. One place for
    /// the relation, so a team model would change only this.
    static bool sameTeam(int turnPlayerId, int controllerId)
    {
        return turnPlayerId == controllerId;
    }

    /// `ConditionFirstCombat$`, from the combat count: the turn's first combat begins at beginning of combat (phase
    /// 4) and runs through end of combat (phase 8). Before it (no combat begun yet) and the main phase after it
    /// (still one) are not it, and neither is a second combat.
    static bool firstCombatHolds(int combatsBegun, int phase)
    {
        return combatsBegun == 1 && phase >= 4 && phase <= 8;
    }

    /// Whether two colour lists name the same colours: Forge's colours are a set, so the order of the list (an
    /// effect's `AddColor$` appends to the printed ones) is not meaningful.
    static bool sameColors(QStringList a, QStringList b)
    {
        a.removeDuplicates();
        b.removeDuplicates();
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());
        return a == b;
    }

    /// @p link without the keys parse() reads, so the effect is judged and planned on its own. Unchanged when the
    /// link has no gate the generic reader owns.
    static ScriptAbility without(const ScriptAbility &link)
    {
        const bool forge = ownsForgePresence(link);
        const bool readConditions = !readsItself(link);
        if ((!forge && !readConditions) || !hasKeys(link)) {
            return link;
        }
        ScriptAbility out = link;
        const bool named = hasNamedCondition(link);
        out.params.removeIf([&](const QPair<QString, QString> &p) {
            if (forge && (p.first == QLatin1String("IsPresent") || p.first == QLatin1String("PresentCompare") ||
                          p.first == QLatin1String("PresentZone") || p.first == QLatin1String("PresentDefined"))) {
                return true;
            }
            if (!readConditions) {
                return false;
            }
            if (p.first == QLatin1String("Condition")) {
                return named; // Blessing, or a named condition this gate reads
            }
            return p.first == QLatin1String("ConditionPresent") || p.first == QLatin1String("ConditionDefined") ||
                   p.first == QLatin1String("ConditionCompare") || p.first == QLatin1String("ConditionZone") ||
                   p.first == QLatin1String("ConditionPlayerTurn") || p.first == QLatin1String("ConditionManaSpent") ||
                   p.first == QLatin1String("ConditionPhases") || p.first == QLatin1String("ConditionOpponentTurn") ||
                   p.first == QLatin1String("ConditionFirstCombat") ||
                   p.first == QLatin1String("ConditionNotPresent") || p.first == QLatin1String("ConditionPresent2") ||
                   p.first == QLatin1String("ConditionCompare2") ||
                   p.first == QLatin1String("ConditionPlayerDefined") ||
                   p.first == QLatin1String("ConditionPlayerContains") ||
                   p.first == QLatin1String("ConditionLifeTotal") || p.first == QLatin1String("ConditionLifeAmount") ||
                   p.first == QLatin1String("ConditionManaNotSpent") ||
                   p.first == QLatin1String("ConditionNoDifferentColors") ||
                   p.first == QLatin1String("ConditionChosenColor");
        });
        return out;
    }
};

} // namespace rules

#endif
