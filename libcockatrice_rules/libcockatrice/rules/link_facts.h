// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LINK_FACTS_H
#define COCKATRICE_RULES_LINK_FACTS_H

#include "card_script.h"
#include "count_expr.h"
#include "effect_registry.h"
#include "rules_primitives.h"
#include "script_support.h"

#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtGlobal>

/**
 * F1-2: what an earlier link of a chain writes and what a later link's condition reads. The condition is measured
 * when the link is planned, before the earlier links have run, so it stands only when no earlier link writes a fact
 * it reads. One table, used by the support check (script_support.cpp) and by the resolver (link_condition_gate.cpp),
 * so a card is never offered and then refused, or the reverse.
 *
 * Anything unknown is conservative: an effect that is not in the table writes everything, a condition that can't be
 * read reads everything. Damage and power or toughness changes kill creatures only at the next state check, after
 * the whole chain, so they don't write the battlefield; leaving it does.
 */
namespace rules::linkfacts
{

enum Fact : quint32
{
    Members = 1u << 0,  ///< which permanents are on the battlefield
    Control = 1u << 1,  ///< who controls them
    Life = 1u << 2,     ///< life totals
    Hand = 1u << 3,     ///< hand contents
    Library = 1u << 4,  ///< library contents
    Damage = 1u << 5,   ///< damage marked
    Counters = 1u << 6, ///< counters of any kind (a kind named in Facts::kinds is narrower)
    Power = 1u << 7,    ///< power and toughness
    Keywords = 1u << 8, ///< keyword abilities
    Tapped = 1u << 9,   ///< tapped or untapped
    Combat = 1u << 10,  ///< attacking and blocking
    Attach = 1u << 11,  ///< what is attached to what
    Other = 1u << 12,   ///< anything else: zones other than those above, types, colours, names
    Game = 1u << 13,    ///< whether the game is over (a WinsGame); no condition reads it
    AllFacts = (1u << 14) - 1,
    /// Card types and colours. Only a write: an effect the table can't narrow (it may turn a permanent into a copy,
    /// animate it, change its face) sets it, and a read that tests types (Facts::types) is then disturbed. Outside
    /// AllFacts, so a read of "everything" and the narrowed writes (Sacrifice, Mill ...) are as before.
    Types = 1u << 14,
};

struct Facts
{
    quint32 bits = 0;
    QStringList kinds; ///< counter kinds, for a read or write narrower than Counters
    /// A read only: the selector tests card types or colours. An effect that alters types writes the Types bit (the
    /// fallback write of an effect the table doesn't know). A static ability can tie types to state the table can't see
    /// (a counter count, a life total), so the server, which sees the board, reads such a selector as reading
    /// everything when one is present.
    bool types = false;

    [[nodiscard]] bool isEmpty() const
    {
        return bits == 0 && kinds.isEmpty() && !types;
    }

    void add(const Facts &other)
    {
        bits |= other.bits;
        types = types || other.types;
        for (const QString &kind : other.kinds) {
            if (!kinds.contains(kind)) {
                kinds.append(kind);
            }
        }
    }

    static Facts everything()
    {
        Facts out;
        out.bits = AllFacts;
        return out;
    }
};

/// Whether something that reads @p reads is disturbed by something that writes @p writes.
inline bool overlaps(const Facts &reads, const Facts &writes)
{
    if (reads.types && (writes.bits & Types) != 0) {
        return true; // a type or colour test after an effect that may change them (Clone, Animate ...)
    }
    if ((reads.bits & writes.bits & ~static_cast<quint32>(Counters)) != 0) {
        return true;
    }
    const bool readsCounters = (reads.bits & Counters) != 0 || !reads.kinds.isEmpty();
    const bool writesCounters = (writes.bits & Counters) != 0 || !writes.kinds.isEmpty();
    if (((reads.bits & Counters) != 0 && writesCounters) || ((writes.bits & Counters) != 0 && readsCounters)) {
        return true;
    }
    for (const QString &kind : reads.kinds) {
        if (writes.kinds.contains(kind)) {
            return true;
        }
    }
    return false;
}

/// What a condition reads. @p onTargeted: it looks only at the chain's own targets, whose state before the earlier
/// links ran is their last-known information, even if an earlier link moved them away.
struct Reads
{
    Facts facts;
    bool onTargeted = false;
    /// The condition counts only the source itself (`Card.Self+...`): a permanent another link makes (a Token) can't
    /// change who it counts. Only the refusal's label reads this: the conflict itself still counts the token.
    bool selfOnly = false;

    static Reads everything()
    {
        Reads out;
        out.facts = Facts::everything();
        return out;
    }
};

inline Facts selectorFacts(const QString &selector);

/// What the earlier links of a chain write.
struct Writes
{
    Facts general; ///< disturbs every read
    Facts others;  ///< disturbs reads of anything but the chain's own targets (they only moved those)
    /// New permanents a Token link puts onto the battlefield. They disturb every read.
    Facts tokens;
    int targetLinks = 0; ///< links that choose targets: with more than one, "the target" is ambiguous
    bool any = false;    ///< some earlier link did something
    /// CR 608.2h: a link wrote something before any link could take a permanent off the battlefield, so target facts
    /// recorded when the chain was planned may no longer be what the target last was.
    bool alteredBeforeRemoval = false;

    /// APIs that write nothing a condition can read.
    static bool isNeutral(const QString &api)
    {
        return api == QLatin1String("TargetOnly") || api == QLatin1String("ChoosePlayer") ||
               api == QLatin1String("Cleanup") || api == QLatin1String("DamageResolve") ||
               api == QLatin1String("Nothing");
    }

    /// T8-816: true for a ChangeZoneAll that puts the cards a DigUntil imprinted back in the library (Part in
    /// Friendship's "put the rest on the bottom"). It moves only cards still in the library when it runs, so a Branch
    /// arm that took the found card out first leaves it alone; the arm that ran does not change what this link does.
    static bool isImprintedRest(const ScriptAbility &link)
    {
        return link.api == QLatin1String("ChangeZoneAll") &&
               link.param(QStringLiteral("ChangeType")).trimmed() == QLatin1String("Card.IsImprinted") &&
               link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library") &&
               link.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Library") &&
               !link.has(QStringLiteral("ValidTgts")) && !link.has(QStringLiteral("Optional")) &&
               !link.has(QStringLiteral("DefinedPlayer")) && !link.has(QStringLiteral("Chooser")) &&
               !link.has(QStringLiteral("ConditionCheckSVar")) && !link.has(QStringLiteral("ConditionDefined"));
    }

    /// T8-816: true for a plain move of the cards an earlier link remembered from the library to the battlefield or
    /// hand (Part in Friendship's found card). It reads the remembered set the plan hands the guard and asks nobody.
    static bool isRememberedFromLibrary(const ScriptAbility &link)
    {
        if (link.api != QLatin1String("ChangeZone") ||
            link.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Remembered") ||
            link.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Library")) {
            return false;
        }
        const QString destination = link.param(QStringLiteral("Destination")).trimmed();
        if (destination != QLatin1String("Battlefield") && destination != QLatin1String("Hand")) {
            return false;
        }
        for (const auto &pair : link.params) {
            if (pair.first != QLatin1String("Defined") && pair.first != QLatin1String("Origin") &&
                pair.first != QLatin1String("Destination") && pair.first != QLatin1String("SubAbility") &&
                pair.first != QLatin1String("ConditionCheckSVar") &&
                pair.first != QLatin1String("ConditionSVarCompare") &&
                !pair.first.endsWith(QLatin1String("Description"))) {
                return false;
            }
        }
        return true;
    }

    /// T8-463: true when @p link may follow a guarded step without working from what it produced: a neutral API, or a
    /// Shuffle that names nothing an earlier link remembered (it only reorders a library). The write table keeps
    /// counting a Shuffle as a write, so a gate on the library's contents is still disturbed by it; only the
    /// later-link walks (guardedWhenReached, laterLinksAgree) use this narrower test.
    static bool tailNeutral(const ScriptAbility &link)
    {
        if (isNeutral(link.api)) {
            return true;
        }
        if (link.api != QLatin1String("Shuffle")) {
            return false;
        }
        for (const auto &pair : link.params) {
            if (pair.first == QLatin1String("SubAbility")) {
                continue;
            }
            const QString value = pair.second.trimmed();
            if (value.contains(QLatin1String("Remembered")) || value.contains(QLatin1String("Imprinted")) ||
                value.contains(QLatin1String("ChosenCard")) || value.contains(QLatin1String("Targeted")) ||
                value.contains(QLatin1String("Parent"))) {
                return false;
            }
        }
        return true;
    }

    /// T8-605 (GUARD-TAIL-INDEPENDENT, rule a): true when @p link, which runs ungated after a guarded step, takes
    /// nothing from the chain: no remembered, imprinted, chosen, targeted or parent card, no gate, target or question
    /// of its own, no producer of remembered cards, only literal amounts and no selector or value that names an SVar
    /// (`cmcEQX`, `Defined$ X`). A step that reads no result of the guarded link works the same whether that link ran
    /// or was skipped (rule 4 cannot be broken). Used by guardedWhenReached and guardedeffect::laterLinksAgree, so
    /// parser and server agree. When @p reads is given, it receives the facts the link's selectors read.
    static bool readsNothingFromChain(const ScriptAbility &link, Facts *reads = nullptr)
    {
        static const QStringList amounts = {
            "NumCards",  "LifeAmount",   "NumDmg",      "CounterNum",  "NumAtt",
            "NumDef",    "ScryNum",      "Amount",      "TokenAmount", "Num",
            "ChangeNum", "RevealNumber", "CharmNum",    "MinCharmNum", "DividedAsYouChoose",
            "Power",     "Toughness",    "NumToughness"};
        static const QRegularExpression namedCompare(QStringLiteral("(EQ|GE|LE|GT|LT|NE)[A-Za-z_]"));
        static const QRegularExpression bareSvar(QStringLiteral("^[+-]?[A-Z]$"));
        if (link.api.isEmpty() || link.has(QStringLiteral("ValidTgts")) || link.has(QStringLiteral("Optional")) ||
            link.has(QStringLiteral("OptionalDecider"))) {
            return false;
        }
        Facts read;
        for (const auto &pair : link.params) {
            const QString &key = pair.first;
            if (key == QLatin1String("SubAbility") || key.endsWith(QLatin1String("Description"))) {
                continue;
            }
            if (key.startsWith(QLatin1String("Condition")) || key.startsWith(QLatin1String("Remember")) ||
                key.startsWith(QLatin1String("Imprint")) || key.startsWith(QLatin1String("Unless"))) {
                return false;
            }
            const QString value = pair.second.trimmed();
            if (value.contains(QLatin1String("Remembered")) || value.contains(QLatin1String("Imprinted")) ||
                value.contains(QLatin1String("Chosen")) || value.contains(QLatin1String("Targeted")) ||
                value.contains(QLatin1String("Parent")) || value.contains(QLatin1String("Sacrificed")) ||
                value.contains(QLatin1String("Returned")) || value.contains(QLatin1String("Count$")) ||
                namedCompare.match(value).hasMatch() || bareSvar.match(value).hasMatch()) {
                return false;
            }
            if (amounts.contains(key)) {
                bool ok = false;
                value.toInt(&ok);
                if (!ok) {
                    return false;
                }
            }
            const Facts selector = selectorFacts(value);
            read.add(selector);
            if (!selector.isEmpty() || value.contains(QLatin1Char('.'))) {
                read.bits |= Members; // a selector picks among the permanents on the battlefield
            }
        }
        if (reads) {
            reads->add(read);
        }
        return true;
    }

    /// T8-605 (GUARD-TAIL-INDEPENDENT, rule a): true when @p tail, running ungated after the guarded link @p guarded,
    /// reads nothing @p guarded wrote: it takes nothing from the chain (readsNothingFromChain) and the facts its
    /// selectors read, and the facts it works on, are not among the facts @p guarded writes. Skipping @p guarded then
    /// leaves @p tail working the same.
    static bool independentTail(const ScriptAbility &guarded, const ScriptAbility &tail)
    {
        Facts read;
        if (!readsNothingFromChain(tail, &read)) {
            return false;
        }
        Writes before;
        before.add(guarded);
        Facts written = before.general;
        written.add(before.others);
        written.add(before.tokens);
        // A step also works on what it changes (a Draw takes from the library, a pump needs its creature's power), so
        // what the tail writes counts as read too, the Game flag aside (a WinsGame touches no card).
        Writes touched;
        touched.add(tail);
        read.add(touched.general);
        read.add(touched.others);
        read.add(touched.tokens);
        read.bits &= ~static_cast<quint32>(Game);
        return !overlaps(read, written);
    }

    /// True when @p link remembers cards (a `Remember*$ True` parameter, `ForgetOtherRemembered` aside).
    static bool remembersCards(const ScriptAbility &link)
    {
        for (const auto &pair : link.params) {
            if (pair.first.startsWith(QLatin1String("Remember")) && pair.second.trimmed() != QLatin1String("False")) {
                return true;
            }
        }
        return false;
    }

    /// T8-667 (GUARD-TAIL-REMEMBERED): true when @p tail moves only the cards @p guarded remembered: @p guarded is a
    /// ChangeZone that remembers what it moved without asking anyone, and @p tail is an ungated, untargeted, unasked
    /// ChangeZone on `Defined$ Remembered` from a zone other than the battlefield. Skipping @p guarded leaves nothing
    /// remembered, so @p tail has nothing to move. @p rememberedElsewhere: some other link before @p tail (one before
    /// @p guarded, or one between the two) also remembers cards, so `Remembered` may hold more than @p guarded moved.
    /// The caller must still run @p tail under @p guarded's condition (the server does), so a skipped guard moves
    /// nothing.
    static bool
    rememberedTail(const ScriptAbility &guarded, const ScriptAbility &tail, bool rememberedElsewhere = false)
    {
        static const QStringList asking = {"Optional",  "OptionalDecider", "Hidden",   "Mandatory",     "ChangeType",
                                           "ChangeNum", "Chooser",         "AtRandom", "DefinedPlayer", "ChooseTgt"};
        if (rememberedElsewhere || guarded.api != QLatin1String("ChangeZone") ||
            tail.api != QLatin1String("ChangeZone") ||
            guarded.param(QStringLiteral("RememberChanged")).trimmed() != QLatin1String("True") ||
            guarded.has(QStringLiteral("ValidTgts")) || tail.has(QStringLiteral("ValidTgts")) ||
            tail.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Remembered") ||
            tail.param(QStringLiteral("Origin")).trimmed().isEmpty() ||
            tail.param(QStringLiteral("Origin")).contains(QLatin1String("Battlefield"))) {
            return false;
        }
        for (const QString &key : asking) {
            if (guarded.has(key) || tail.has(key)) {
                return false;
            }
        }
        for (const auto &pair : tail.params) {
            if (pair.first.startsWith(QLatin1String("Condition")) || pair.first.startsWith(QLatin1String("Unless"))) {
                return false;
            }
        }
        return true;
    }

    void merge(const Writes &other)
    {
        general.add(other.general);
        others.add(other.others);
        tokens.add(other.tokens);
        targetLinks = qMax(targetLinks, other.targetLinks); // a sub-flow starts as a copy of this one
        any = any || other.any;
        alteredBeforeRemoval = alteredBeforeRemoval || other.alteredBeforeRemoval;
    }

    /// True when a link with these writes may take a permanent off the battlefield, so a later read of the chain's
    /// target can't see it as it was (CR 608.2h). Damage, counters, a pump, a tap and a move between other zones
    /// leave it where it is.
    [[nodiscard]] bool mayRemoveFromBattlefield() const
    {
        return ((general.bits | others.bits | tokens.bits) & static_cast<quint32>(Members)) != 0;
    }

    /// The counter kind a PutCounter/RemoveCounter names; empty when it isn't a plain literal.
    static QString counterKind(const ScriptAbility &link)
    {
        static const QRegularExpression plain(QStringLiteral("^[A-Z0-9_]+$"));
        const QString kind = link.param(QStringLiteral("CounterType")).trimmed();
        return plain.match(kind).hasMatch() ? kind : QString();
    }

    void add(const ScriptAbility &link)
    {
        const bool removedBefore = mayRemoveFromBattlefield();
        addFacts(link);
        if (!isNeutral(link.api) && !removedBefore && !mayRemoveFromBattlefield()) {
            alteredBeforeRemoval = true;
        }
    }

    /// The write table behind add().
    void addFacts(const ScriptAbility &link)
    {
        const QString &api = link.api;
        if (isNeutral(api)) {
            return;
        }
        any = true;
        if (link.has(QStringLiteral("ValidTgts"))) {
            ++targetLinks;
        }
        Facts written;
        if (api == QLatin1String("BidLife")) {
            // T8-446: the bidding is asked while the chain is expanded and the marker link changes nothing itself:
            // the winning bid's chain (BidSubAbility$) is spliced after it and adds its own writes.
            written.bits = 0;
        } else if (api == QLatin1String("Fog")) {
            // Batwing Brume: a combat-damage prevention shield changes no permanent, zone, counter or life total a
            // later count reads (it only matters once combat damage would be dealt).
            written.bits = 0;
        } else if (api == QLatin1String("NameCard")) {
            // A name is chosen: it changes no permanent, only what `NamedCard` / `ChosenName` read later.
            written.bits = Other;
        } else if (api == QLatin1String("Draw")) {
            written.bits = Hand | Library;
        } else if (api == QLatin1String("WinsGame")) {
            // T8-605: the game ends for a player; no permanent, zone, counter or life total changes.
            written.bits = Game;
        } else if (api == QLatin1String("Scry")) {
            written.bits = Library;
        } else if (api == QLatin1String("Mill")) {
            // Cards move from the top of a library into their owner's graveyard: the hand and the battlefield are
            // left as they were, which a count of either can rely on.
            written.bits = Library | Other;
        } else if (api == QLatin1String("GainLife") || api == QLatin1String("LoseLife")) {
            written.bits = Life;
        } else if (api == QLatin1String("DealDamage") || api == QLatin1String("DamageAll")) {
            // Marked damage, life (lifelink), and what damage turns into: loyalty (120.3c), defense (120.3h),
            // -1/-1 counters (wither and infect, 120.3d, 120.3e) which annihilate +1/+1 counters (704.5q), and
            // poison counters (infect to a player, 120.3b; toxic is combat damage only, 120.3g). A replacement that
            // turns damage into +1/+1 or -1/-1 counters (ToCounters) is covered by the same two kinds.
            written.bits = Damage | Life;
            written.kinds = {QStringLiteral("LOYALTY"), QStringLiteral("DEFENSE"), QStringLiteral("M1M1"),
                             QStringLiteral("P1P1"), QStringLiteral("POISON")};
        } else if (api == QLatin1String("PutCounter") || api == QLatin1String("RemoveCounter")) {
            const QString kind = counterKind(link);
            if (kind.isEmpty()) {
                written.bits = Counters;
            } else {
                written.kinds = {kind};
                // +1/+1 and -1/-1 counters annihilate each other.
                if (kind == QLatin1String("P1P1")) {
                    written.kinds.append(QStringLiteral("M1M1"));
                } else if (kind == QLatin1String("M1M1")) {
                    written.kinds.append(QStringLiteral("P1P1"));
                }
            }
        } else if (api == QLatin1String("Token")) {
            // A token entering changes which permanents are on the battlefield and who controls them, and nothing
            // else (its enters triggers wait on the stack).
            tokens.bits |= Members | Control;
        } else if (api == QLatin1String("Amass")) {
            // T8-643: puts +1/+1 counters on an Army the named player controls, making a 0/0 Goblin Army token first.
            // The Army is another permanent, so a read of the chain's own targets only sees the counters; a read of
            // anything else also sees the token (who is on the battlefield, who controls it, its types).
            written.kinds = {QStringLiteral("P1P1"), QStringLiteral("M1M1")};
            Facts newArmy;
            newArmy.bits = Members | Control | Other;
            others.add(newArmy);
        } else if (api == QLatin1String("Sacrifice")) {
            // P1a: the sacrificed permanents leave the battlefield, and with them what a static ability gave others.
            // A replacement may send one to hand, library or exile instead. Nothing else changes life during the
            // resolve (a dies trigger waits on the stack).
            written.bits = AllFacts & ~static_cast<quint32>(Life);
        } else if (api == QLatin1String("Counter")) {
            // P1a: a countered spell leaves the stack for a graveyard, or where the spell or a replacement sends it
            // (hand, library, exile). The battlefield, life and counters stay.
            written.bits = Hand | Library | Other;
        } else if (api == QLatin1String("Dig") && !digsOntoBattlefield(link)) {
            // P1a: looks at the top of the library and moves cards to hand, graveyard or the library. A Dig that
            // looks at one card and puts it back on top changes nothing.
            if (!digsNothing(link)) {
                written.bits = Hand | Library | Other;
            }
        } else if (api == QLatin1String("Pump") || api == QLatin1String("PumpAll")) {
            written.bits = Power | Keywords;
        } else if (api == QLatin1String("Tap") || api == QLatin1String("Untap") || api == QLatin1String("TapAll") ||
                   api == QLatin1String("UntapAll")) {
            written.bits = Tapped;
        } else if (movesOffBattlefield(link)) {
            // H6: a move between hidden zones and the graveyard or exile ("return target creature card from your
            // graveyard to your hand") leaves the battlefield as it was: who is on it, who controls it, tapped state.
            written.bits = Hand | Library | Other;
        } else if (movesOwnTargets(link)) {
            // The chosen targets leave the battlefield: a condition about them uses their last-known state, but
            // anything else on the battlefield changes. A destroyed permanent may regenerate: it stays, tapped, out of
            // combat and without damage.
            others.add(Facts::everything());
            if (api == QLatin1String("Destroy")) {
                written.bits = Tapped | Damage | Combat;
            }
            const QString destination = link.param(QStringLiteral("Destination")).trimmed();
            if (destination == QLatin1String("Hand")) {
                written.bits |= Hand;
            } else if (destination == QLatin1String("Library")) {
                written.bits |= Library;
            }
        } else {
            written = Facts::everything();
            // Only an effect that can change what a permanent is: a copy, an animation, a type or colour change.
            if (api == QLatin1String("Clone") || api == QLatin1String("Animate") ||
                api == QLatin1String("AnimateAll") || api == QLatin1String("BecomesCreature") ||
                api == QLatin1String("Morph") || api == QLatin1String("SetState")) {
                written.bits |= Types;
            }
            // A registered effect that says it leaves the battlefield alone doesn't change who is on it.
            const EffectCheck *registered = EffectRegistry::instance().find(api);
            if (registered && !registered->changesBoard && api != QLatin1String("ChangeZone") &&
                api != QLatin1String("Destroy") && api != QLatin1String("DestroyAll") &&
                api != QLatin1String("Token") && api != QLatin1String("Sacrifice") &&
                api != QLatin1String("SetState") &&
                !(api == QLatin1String("Dig") && digsOntoBattlefield(link))) { // the other face may have other types
                written.bits &= ~static_cast<quint32>(Members | Control);
            }
        }
        general.add(written);
    }

    /// A Dig that can put a card onto the battlefield (DestinationZone$ / DestinationZone2$).
    static bool digsOntoBattlefield(const ScriptAbility &link)
    {
        for (const char *key : {"DestinationZone", "DestinationZone2", "Destination"}) {
            if (link.param(QString::fromLatin1(key)).contains(QLatin1String("Battlefield"))) {
                return true;
            }
        }
        return false;
    }

    /// A Dig of one card that goes back on top of the library (both positions 0): the library is left as it was.
    static bool digsNothing(const ScriptAbility &link)
    {
        return link.param(QStringLiteral("DigNum")).trimmed() == QLatin1String("1") &&
               link.param(QStringLiteral("DestinationZone")).trimmed() == QLatin1String("Library") &&
               link.param(QStringLiteral("LibraryPosition")).trimmed() == QLatin1String("0") &&
               link.param(QStringLiteral("LibraryPosition2")).trimmed() == QLatin1String("0");
    }

    /// A ChangeZone whose origin and destination (each a plain zone name or a comma list) are all outside the
    /// battlefield and the stack. A replacement effect can't send such a card to the battlefield.
    static bool movesOffBattlefield(const ScriptAbility &link)
    {
        // T8-991: a ChangeZoneAll between the same plain zones (a hand shuffled into the library) moves just as much.
        if ((link.api != QLatin1String("ChangeZone") && link.api != QLatin1String("ChangeZoneAll")) ||
            link.has(QStringLiteral("GainControl"))) {
            return false;
        }
        static const QStringList plain = {"Hand", "Library", "Graveyard", "Exile"};
        for (const char *key : {"Origin", "Destination"}) {
            const QStringList zones = link.param(QString::fromLatin1(key)).split(QLatin1Char(','), Qt::SkipEmptyParts);
            if (zones.isEmpty()) {
                return false;
            }
            for (const QString &zone : zones) {
                if (!plain.contains(zone.trimmed())) {
                    return false;
                }
            }
        }
        return true;
    }

    /// A ChangeZone from the battlefield, or a Destroy, of the targets this very link chose.
    static bool movesOwnTargets(const ScriptAbility &link)
    {
        if (!link.has(QStringLiteral("ValidTgts"))) {
            return false;
        }
        if (link.api == QLatin1String("Destroy")) {
            return true;
        }
        if (link.api != QLatin1String("ChangeZone") ||
            link.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Battlefield")) {
            return false;
        }
        const QString destination = link.param(QStringLiteral("Destination")).trimmed();
        return destination == QLatin1String("Hand") || destination == QLatin1String("Library") ||
               destination == QLatin1String("Graveyard") || destination == QLatin1String("Exile");
    }
};

/// #3576: @p link without the "you may" that was answered before its chain was planned, so its `ConditionCheckSVar$`
/// can be read when the step is reached like that of a link nobody is asked about. A declined link is not in the chain
/// at all. Unchanged when the link asks later on (a Sacrifice's own pick, a drawer's own "may") or has another gate.
inline ScriptAbility withoutAnsweredMay(const ScriptAbility &link)
{
    if (!link.has(QStringLiteral("ConditionCheckSVar")) ||
        (link.api == QLatin1String("Sacrifice") && link.has(QStringLiteral("SacValid")))) {
        return link;
    }
    const bool targetControllerDecides = dealDamageTargetControllerDecider(link);
    ScriptAbility out = link;
    out.params.clear();
    for (const auto &pair : link.params) {
        if (pair.first.startsWith(QLatin1String("Condition")) && pair.first != QLatin1String("ConditionCheckSVar") &&
            pair.first != QLatin1String("ConditionSVarCompare")) {
            return link;
        }
        if ((pair.first == QLatin1String("Optional") && pair.second.trimmed() == QLatin1String("True")) ||
            (pair.first == QLatin1String("OptionalDecider") && targetControllerDecides)) {
            continue;
        }
        out.params.append(pair);
    }
    return out;
}

/// Whether the earlier links @p writes disturb what @p reads reads.
inline bool conflicts(const Reads &reads, const Writes &writes)
{
    if (!writes.any) {
        return false;
    }
    // With more than one targeting link, "the target" may be a card another link moved or changed.
    if (reads.onTargeted && writes.targetLinks <= 1) {
        Facts targeted = writes.general;
        targeted.add(writes.tokens); // a Token link stays a conflict for a "that creature" gate too
        return overlaps(reads.facts, targeted);
    }
    Facts all = writes.general;
    all.add(writes.others);
    all.add(writes.tokens); // a Token link may copy the source (legend rule) or join a count
    return overlaps(reads.facts, all);
}

/// T8-1050: whether @p link's own writes disturb @p reads when the permanents it puts onto the battlefield are left
/// out. A neutral link (Writes::isNeutral) writes nothing and a Token link writes only new permanents, so neither is
/// named; every other link is judged by its own writes. Only picks which link a refusal label names: the conflict
/// itself still counts the tokens (conflicts()).
inline bool disturbsBesidesTokens(const Reads &reads, const ScriptAbility &link)
{
    Writes own;
    own.add(link);
    own.tokens = Facts();
    return conflicts(reads, own);
}

/// What the terms of a selector (`Creature.YouCtrl+tapped`) read. Types, colours and names add no bits: an effect
/// that alters them (Animate, SetState ...) writes everything, and a type that comes in or leaves with the battlefield
/// is Members, which the caller adds. Not covered: a static ability that ties a type to state (a Spacecraft is a
/// creature from N charge counters, another permanent from a life total). The parser can't see the board, so it
/// only marks such a read in Facts::types; the server turns that into "reads everything" when the board has such a
/// static (link_condition_gate.cpp).
inline Facts selectorFacts(const QString &selector)
{
    Facts out;
    static const QRegularExpression typed(
        QStringLiteral("(^|[^A-Za-z])(non)?(Artifact|Battle|Creature|Enchantment|Instant|Kindred|Land|Planeswalker|"
                       "Sorcery|Tribal|Permanent|Legendary|Basic|Snow|Historic|White|Blue|Black|Red|Green|Colorless|"
                       "Colored|Multicolor|Monocolored|Chosen(Type|Color))s?(?![a-z])"));
    out.types = typed.match(selector).hasMatch();
    static const QRegularExpression counters(QStringLiteral("counters_[A-Z]{2}\\d+_([A-Za-z0-9_]+)"));
    static const QRegularExpression anyCounters(QStringLiteral("counters"));
    QRegularExpressionMatchIterator it = counters.globalMatch(selector);
    bool named = false;
    while (it.hasNext()) {
        const QString kind = it.next().captured(1);
        named = true;
        if (!out.kinds.contains(kind)) {
            out.kinds.append(kind);
        }
    }
    if (!named && anyCounters.match(selector).hasMatch()) {
        out.bits |= Counters;
    }
    static const QRegularExpression power(QStringLiteral("[Pp]ower|[Tt]oughness"));
    static const QRegularExpression other(QStringLiteral("inZone|[Ss]ick"));
    static const QRegularExpression keyword(QStringLiteral("(^|[.+,])with(out)?[A-Z]"));
    if (power.match(selector).hasMatch() || other.match(selector).hasMatch() || keyword.match(selector).hasMatch()) {
        // Static abilities can tie power, toughness, keywords and zone-dependent facts to anything (life, hand size,
        // counters), and a keyword counter grants its keyword.
        return Facts::everything();
    }
    static const QRegularExpression tapped(QStringLiteral("[Tt]apped"));
    static const QRegularExpression combat(QStringLiteral("[Aa]ttacking|[Bb]locking|[Bb]locked"));
    static const QRegularExpression damaged(QStringLiteral("[Dd]amage"));
    static const QRegularExpression attached(QStringLiteral("[Aa]ttached|[Ee]nchanted|[Ee]quipped"));
    static const QRegularExpression control(QStringLiteral("Ctrl|[Cc]ontroll"));
    if (tapped.match(selector).hasMatch()) {
        out.bits |= Tapped;
    }
    if (combat.match(selector).hasMatch()) {
        out.bits |= Combat;
    }
    if (damaged.match(selector).hasMatch()) {
        out.bits |= Damage;
    }
    if (attached.match(selector).hasMatch()) {
        out.bits |= Attach;
    }
    if (control.match(selector).hasMatch()) {
        out.bits |= Control;
    }
    return out;
}

/// True when @p selector reads only what a card keeps when it changes zone (types, supertypes, colours, name, mana
/// value), so a gate on the chain's target gives the same answer after the target moved. Control, counters, P/T,
/// tapped, combat, damage, attachment, zone, keyword grants and "this turn" state all change with the move.
inline bool selectorSurvivesMove(const QString &selector)
{
    static const QRegularExpression lost(
        QStringLiteral("Ctrl|[Cc]ontroll|counters_|[Pp]ower|[Tt]oughness|[Tt]apped|[Aa]ttack|[Bb]lock|"
                       "[Dd]amage|[Aa]ttached|[Ee]nchanted|[Ee]quipped|inZone|[Ss]ick|[Tt]oken|[Ff]aceDown|"
                       "[Tt]hisTurn|[Cc]ast|[Ee]ntered|[Dd]ied|was[A-Z]|[Kk]icked|(^|[.+,])with(out)?[A-Z]"));
    return !lost.match(selector).hasMatch();
}

/// P6a: a count fixed when the spell was cast (or the ability activated): the paid X, an optional additional cost's
/// answer, an alternative cost, how often it was kicked or foretold, how much mana of a colour was spent on it
/// (Adamant), and where it was cast from. No link of the resolve can change it.
inline bool castFixedCount(const QString &text)
{
    static const QRegularExpression castFixed(QStringLiteral(
        "^Count\\$(xPaid|OptionalGenericCostPaid|AltCost|Kicked|TimesKicked|TimesCostRepeated|AnnouncedNumber|Foretold|"
        "wasCastFromExile|Adamant)(\\b|[.])"));
    return castFixed.match(text.trimmed()).hasMatch();
}

/// A count fixed by the trigger event that started the resolve (`TriggerCount$...`: the die result, the number of
/// cards looked at ...). It is part of the offer's record, not of the board, so no link of the resolve changes it.
inline bool eventFixedCount(const QString &text)
{
    return text.trimmed().startsWith(QLatin1String("TriggerCount$")) ||
           text.trimmed().startsWith(QLatin1String("TriggerCountMax$"));
}

/// P1a: what a `ConditionCheckSVar$` count reads, for the forms whose reads are known: the battlefield (`Count$Valid`,
/// the most one opponent has, `PlayerCountOpponents$HighestValid`, and a player property such as
/// `PlayerCountOpponents$HasPropertywithMoreLandsThanYou`), the counters on the source
/// (`Count$CardCounters.<KIND>`), life totals, the hand and library sizes, a literal `Number$`, and counts fixed at
/// cast. Returns false for anything else (remembered, chosen or targeted cards, computed values), which the caller
/// treats as read by every earlier link. Shared by the support check and the resolver, like the rest of this file.
inline bool svarReads(const QString &text, Reads &out)
{
    const QString body = text.trimmed();
    // The number a ChooseNumber link of this resolve picked (Count$ChosenNumber) is kept in the plan for the links
    // after it: no link changes it, and a link after the choice is planned with the value in hand.
    if (body.startsWith(QLatin1String("Count$ChosenNumber"))) {
        out = Reads();
        return true;
    }
    static const QRegularExpression chainState(
        QStringLiteral("[Rr]emembered|[Ii]mprinted|[Cc]hosen|[Tt]argeted|[Pp]arent"));
    if (body.contains(QLatin1Char('/')) || chainState.match(body).hasMatch()) {
        return false;
    }
    out = Reads();
    if (castFixedCount(body)) {
        return true;
    }
    // Dungeons completed only grow when a Venture resolves, which writes everything; no other link changes it. The
    // read is the Game fact, which only a writer of everything (Venture, TakeInitiative, an unknown effect) or a
    // WinsGame touches, so ordinary earlier links don't block it but those do.
    if (body.startsWith(QLatin1String("DungeonsCompleted$"))) {
        out.facts.bits = Game;
        return true;
    }
    if (body.startsWith(QLatin1String("Number$"))) {
        // A literal, or the placeholder an earlier link's produced SVar (ExcessSVar$, StoreSVar$) is stored under:
        // the value is written into the plan's SVars before the link that reads it runs.
        return true;
    }
    static const QString valid = QStringLiteral("Count$Valid ");
    if (body.startsWith(valid)) {
        out.facts = selectorFacts(body.mid(valid.size()));
        out.facts.bits |= Members;
        return true;
    }
    // A count of another zone reads that zone's contents: the hand and library have their own facts, every other
    // non-battlefield zone is Other.
    static const QRegularExpression otherZone(
        QStringLiteral("^Count\\$Valid(Hand|Library|Graveyard|Exile|Command|Stack) (.+)$"));
    if (const QRegularExpressionMatch zone = otherZone.match(body); zone.hasMatch()) {
        out.facts = selectorFacts(zone.captured(2));
        const QString name = zone.captured(1);
        out.facts.bits |= name == QLatin1String("Hand") ? Hand : name == QLatin1String("Library") ? Library : Other;
        return true;
    }
    if (body == QLatin1String("Count$CardsInYourHand")) {
        out.facts.bits = Hand;
        return true;
    }
    if (body == QLatin1String("Count$Domain")) {
        // basic land types among your lands: the battlefield's cards and their types
        out.facts.bits = Members;
        out.facts.types = true;
        return true;
    }
    static const QRegularExpression highest(QStringLiteral("^PlayerCount(Registered)?Opponents\\$HighestValid (.+)$"));
    if (const QRegularExpressionMatch most = highest.match(body); most.hasMatch()) {
        out.facts = selectorFacts(most.captured(2));
        out.facts.bits |= Members;
        return true;
    }
    // A player property ("opponents with more lands than you") counts players by what is on the battlefield.
    static const QRegularExpression property(QStringLiteral("^PlayerCount(Registered)?Opponents\\$HasProperty(.+)$"));
    if (property.match(body).hasMatch()) {
        out.facts.bits = Members;
        return true;
    }
    static const QRegularExpression cardCounters(QStringLiteral("^Count\\$CardCounters\\.([A-Z0-9_]+)$"));
    const QRegularExpressionMatch counters = cardCounters.match(body);
    if (counters.hasMatch()) {
        const QString kind = counters.captured(1);
        out.facts.kinds = {kind};
        if (kind == QLatin1String("P1P1")) {
            out.facts.kinds.append(QStringLiteral("M1M1"));
        } else if (kind == QLatin1String("M1M1")) {
            out.facts.kinds.append(QStringLiteral("P1P1"));
        }
        return true;
    }
    static const QRegularExpression life(QStringLiteral("^Count\\$(Your|Opp)LifeTotal$"));
    if (life.match(body).hasMatch()) {
        out.facts.bits = Life;
        return true;
    }
    if (body == QLatin1String("Count$InYourHand")) {
        out.facts.bits = Hand;
        return true;
    }
    if (body == QLatin1String("Count$InYourLibrary")) {
        out.facts.bits = Library;
        return true;
    }
    // The caster's library: `Count$TopOfLibraryCMC` and the other counts that look at its cards read its contents.
    if (const CountExpr expr = CountExpr::parseAmount(body, {}); expr.isSupported() && expr.usesLibraryCards()) {
        out.facts.bits = Library;
        return true;
    }
    return false;
}

/// What a Branch's `BranchConditionSVar$` reads: the same reader as a link gate's `ConditionCheckSVar$` (a
/// `Count$Valid <selector>` counts the battlefield, counters, life, hand and library sizes, and counts fixed at
/// cast). Anything it can't read reads everything, so does one of remembered, chosen or targeted cards, which an
/// earlier link may set.
inline Reads branchReads(const ScriptAbility &branch, const QMap<QString, QString> &svars)
{
    const QString name = branch.param(QStringLiteral("BranchConditionSVar")).trimmed();
    const QString body = svars.value(name, name).trimmed();
    Reads out;
    if (svarReads(body, out)) {
        return out;
    }
    return Reads::everything();
}

/// True when @p text (a ConditionCheckSVar$ SVar or its compare operand) reads only facts @p writes leaves alone, so it
/// has the same value before and after the earlier links.
inline bool svarStableAfter(const QString &text, const Writes &writes)
{
    Reads reads;
    return svarReads(text, reads) && !conflicts(reads, writes);
}

/// True when @p text is the damage the resolving source has dealt this turn (`Count$TotalDamageDoneByThisTurn`). The
/// turn's tally is written after the resolve, so a guard adds the damage the resolve has dealt so far to it.
inline bool ownDamageCount(const QString &text)
{
    return text.trimmed() == QLatin1String("Count$TotalDamageDoneByThisTurn");
}

/// True when @p link deals damage that is not the resolve's own tally: a damage link other than a plain DealDamage from
/// the source (the resolver counts only that into the damage a later gate reads).
inline bool dealsUntalliedDamage(const ScriptAbility &link)
{
    if (link.api == QLatin1String("DealDamage")) {
        return link.has(QStringLiteral("DamageSource")) || link.has(QStringLiteral("RelativeTarget")) ||
               link.has(QStringLiteral("DamageMap"));
    }
    return link.api == QLatin1String("DamageAll") || link.api == QLatin1String("EachDamage") ||
           link.api == QLatin1String("Fight") || link.api == QLatin1String("DamageResolve");
}

/// True when @p link may move a card that is not on the battlefield, or put one onto it. The board a later amount is
/// planned against doesn't show such a move (it only models permanents that leave), so a remembered card is still read
/// in its old zone. Unknown effects count as moving.
inline bool movesCardsOffBoard(const ScriptAbility &link)
{
    static const QSet<QString> still = {"Animate",       "AnimateAll",    "BecomeMonarch", "ChooseCard", "ChooseColor",
                                        "ChooseNumber",  "ChoosePlayer",  "ChooseType",    "Cleanup",    "DamageAll",
                                        "DamageResolve", "DealDamage",    "Destroy",       "DestroyAll", "Effect",
                                        "GainControl",   "GainLife",      "LookAt",        "LoseLife",   "NameCard",
                                        "Nothing",       "PeekAndReveal", "Pump",          "PumpAll",    "PutCounter",
                                        "PutCounterAll", "RemoveCounter", "Reveal",        "RevealHand", "Sacrifice",
                                        "SacrificeAll",  "Shuffle",       "StoreSVar",     "Tap",        "TapAll",
                                        "TargetOnly",    "Token",         "Untap",         "UntapAll"};
    if (still.contains(link.api)) {
        return false;
    }
    if (link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("ChangeZoneAll")) {
        return link.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Battlefield");
    }
    return true;
}

/// True when some amount or condition of @p link passes @p test. Text parameters and the next link are not amounts.
template <typename Test>
bool anyAmount(const ScriptAbility &link, const QMap<QString, QString> &svars, const Test &test)
{
    for (const auto &[key, value] : link.params) {
        if (key == QLatin1String("SubAbility") || key.endsWith(QLatin1String("Description"))) {
            continue;
        }
        QString text = value.trimmed();
        if (key.endsWith(QLatin1String("SVarCompare"))) {
            text = text.mid(2); // `GEX`: the operand after the two-letter operator
        }
        bool number = false;
        text.toInt(&number);
        if (text.isEmpty() || number ||
            (!text.contains(QLatin1Char('$')) && !svars.contains(text) && !svars.contains(text.mid(1)))) { // `-X`, `+X`
            continue;
        }
        const CountExpr expr = CountExpr::parseAmount(text, svars);
        if (expr.isSupported() && test(expr)) {
            return true;
        }
    }
    return false;
}

/// T8-816: the basic land types a ChangeZoneAll takes off the battlefield, when that is all it does: a literal
/// `ChangeType$` of basic land types (`Island`, `Plains,Swamp`), `Origin$ Battlefield`, no target and a destination
/// that is not the battlefield. Empty for any other link. Omen of Fire returns "all Islands" before its sacrifice loop.
inline QStringList basicLandsMoved(const ScriptAbility &link)
{
    static const QSet<QString> basic = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
    if (link.api != QLatin1String("ChangeZoneAll") ||
        link.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Battlefield") ||
        link.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield") ||
        link.has(QStringLiteral("ValidTgts")) || link.has(QStringLiteral("Defined")) ||
        link.has(QStringLiteral("UseAllOriginZones")) || link.has(QStringLiteral("Optional"))) {
        return {};
    }
    QStringList out;
    for (const QString &part : link.param(QStringLiteral("ChangeType")).split(QLatin1Char(','))) {
        if (!basic.contains(part.trimmed())) {
            return {};
        }
        out.append(part.trimmed());
    }
    return out;
}

/// T8-816: true when every alternative of the `Valid` selector @p selector asks for a colour or for a basic land type
/// other than @p moved, so the lands a basicLandsMoved() link returns are not what it reads. A land that is a colour
/// or has two types can still match; the server checks the cards actually moved before it runs the chain.
inline bool selectorSkipsBasicLands(const QString &selector, const QStringList &moved)
{
    static const QSet<QString> basic = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
    if (selector.trimmed().isEmpty() || moved.isEmpty()) {
        return false;
    }
    for (const QString &alt : selector.split(QLatin1Char(','))) {
        const QString text = alt.trimmed();
        const int dot = text.indexOf(QLatin1Char('.'));
        if (dot < 0) {
            if (!basic.contains(text) || moved.contains(text)) {
                return false;
            }
            continue;
        }
        bool colored = false;
        for (const QString &prop : text.mid(dot + 1).split(QLatin1Char('+'))) {
            colored = colored || isWubrgName(prop);
        }
        if (!colored) {
            return false;
        }
    }
    return true;
}

/// True when @p link counts remembered cards by the zone they are in, so it must be read after an earlier link moved
/// them.
inline bool countsRememberedInZone(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    return anyAmount(link, svars, [](const CountExpr &expr) { return expr.countsRememberedInZone(); });
}

/// #4241 (CR 608.2c): whether @p link acts on permanents an earlier Token link of its chain makes, which exist only
/// once that link's steps run, so the link is planned in the resumed segment on the real board. It reads them by
/// `Remembered` (@p memoryPending: tokens remembered or imprinted by the earlier link; @p imprintedPending adds
/// `Imprinted`, a gate's SVar included) or has a `Choices$` list whose text contains `token`
/// (@p tokensPending: an earlier Token link of the chain was planned). The check reads the text only, so a list such as
/// `Creature.YouCtrl` that could match a new token is not recognised. The shapes planned while the tokens are pending
/// (a counter of one kind on them, the token-tail attach, the sweeps and pumps that spare them) stay with those paths.
inline bool readsPendingTokens(const ScriptAbility &link,
                               const QMap<QString, QString> &svars,
                               bool memoryPending,
                               bool imprintedPending,
                               bool tokensPending)
{
    const auto reads = [&]() {
        bool found = false;
        for (const auto &[key, value] : link.params) {
            if (isIgnoredParam(key)) {
                continue;
            }
            if (memoryPending) {
                found = found || value.contains(QLatin1String("Remembered")) ||
                        (imprintedPending && value.contains(QLatin1String("Imprinted")));
            }
            if (tokensPending && key == QLatin1String("Choices") && value.contains(QLatin1String("token"))) {
                found = true;
            }
        }
        if (!found && memoryPending) {
            // A gate's SVar reads the same list under another name (`ConditionCheckSVar$ X`, `X:Remembered$Amount`).
            for (const auto &[key, value] : link.params) {
                if (isIgnoredParam(key) || !key.startsWith(QLatin1String("Condition"))) {
                    continue;
                }
                const QString svar = value.trimmed();
                if (!svar.isEmpty() && svars.value(svar).contains(QLatin1String("Remembered"))) {
                    return true;
                }
            }
        }
        return found;
    };
    if (!reads()) {
        return false;
    }
    const bool chooses = link.has(QStringLiteral("Choices"));
    static const QSet<QString> alreadyPlanned = {"Attach", "DestroyAll", "Pump", "PumpAll", "PutCounterAll"};
    if (alreadyPlanned.contains(link.api)) {
        // The token-tail attach has no pick of its own; one that chooses what to attach is read on the real board.
        return link.api == QLatin1String("Attach") && chooses;
    }
    if (link.api == QLatin1String("PutCounter") &&
        link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
        !link.has(QStringLiteral("ValidTgts"))) {
        // A counter of one kind (or a kind picked per token) is put on the tokens as they are made; a kind chosen from
        // a list is asked on the real board.
        return link.param(QStringLiteral("CounterType")).contains(QLatin1Char(',')) &&
               link.param(QStringLiteral("CounterTypePerDefined")).trimmed() != QLatin1String("True");
    }
    return true;
}

} // namespace rules::linkfacts

#endif
