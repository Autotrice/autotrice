// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef RULES_ETB_COUNTER_H
#define RULES_ETB_COUNTER_H

#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

struct CardFace;

/**
 * A card's own `K:etbCounter:TYPE:COUNT[:CONDITION:DESCRIPTION]` keyword: it enters the battlefield with COUNT
 * counters of TYPE (a replacement effect, applied by the server as the card enters). COUNT is an integer or an
 * amount the face's SVars name (`X` with `SVar:X:Count$...`, anything CountExpr::parseAmount reads). CONDITION is
 * empty / `no Condition` / a bare reminder-text sentence with no `$` in it, `Revolt$ True`, `IsPresent$ <selector>` (+
 * `PresentCompare$`), `ValidCard$ Card.Self+<cast props>`, `Adamant$ <colour|Any>`, or `CheckSVar$ <SVar>` with an
 * optional `| SVarCompare$ <GE|GT|LE|LT|EQ|NE><n>` (the SVar is a CountExpr; the default test is "at least 1").
 * Anything else (other condition kinds, `EACH` lists, an amount or SVar CountExpr can't read) is listed in
 * `unsupported` as a `keyword:etbCounter.*` reason and the keyword stays manual.
 */
struct EtbCounter
{
    QString type;      ///< Forge's name (`P1P1`, `OIL`); Server_Card::normalizeCounterType maps it
    int count = 0;     ///< how many counters, when the count is a plain integer
    QString countExpr; ///< the amount text (`X`, `Count$...`) when the count is not a plain integer
    QString checkSvar; ///< the SVar a `CheckSVar$` condition reads; empty for an unconditional keyword
    QString compareOp = QStringLiteral("GE"); ///< EQ NE GE GT LE LT
    int compareValue = 1;
    /// `ValidCard$ Card.Self+<props>`: the entering card's own cast-history props, `!` negating. Understood:
    /// `wasCastByYou`, `wasCastFromYourHandByYou`, `escaped`, `impended`. The server judges them from where the card
    /// was cast from.
    QStringList selfProps;
    /// K-TAIL: `Adamant$ <White|Blue|Black|Red|Green|Any>`: at least three mana of that colour (Any: of one colour) was
    /// spent to cast it. The `WUBRG` letter, `*` for Any; empty when there is no such condition.
    QString adamant;
    QStringList unsupported;

    bool isValid() const
    {
        return unsupported.isEmpty() && !type.isEmpty() && (count > 0 || !countExpr.isEmpty());
    }

    /// Whether @p value passes the condition's SVarCompare test.
    bool compareHolds(int value) const;

    /// Parses one `K:` value (everything after "K:"). @p svars are the face's SVars, for an amount or condition
    /// that names one. Returns an invalid result for other keywords, with no `unsupported` reasons.
    static EtbCounter parse(const QString &keyword, const QMap<QString, QString> &svars = {});
};

/**
 * A card's own `K:Devour:N[:TYPE]` keyword (CR 702.82): as it enters, its controller may sacrifice any number of other
 * creatures (or other permanents of TYPE: `Artifact`, `Food`, `Land`) and it enters with N +1/+1 counters for each.
 * A variant the server can't read (`Devour:X::...`, a TYPE with more than letters) is listed in `unsupported` as a
 * `keyword:Devour.*` reason and stays manual.
 */
struct EtbDevour
{
    int perCreature = 0; ///< N, the counters per sacrificed permanent
    QString selector;    ///< ValidSelector text for what may be sacrificed, e.g. `Creature.YouCtrl+Other`
    /// Amplify (CR 702.38): the question is a reveal from hand, not a sacrifice; @ref selector names the hand cards.
    bool reveal = false;
    QStringList unsupported;

    bool isValid() const
    {
        return unsupported.isEmpty() && perCreature > 0 && !selector.isEmpty();
    }

    /// Parses one `K:` value; an invalid result without reasons for any other keyword.
    static EtbDevour parse(const QString &keyword);

    /// The face's Devour question from its `K:Devour` keyword or from an
    /// `R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | ReplaceWith$ <SVar>` line whose body
    /// sacrifices any number of permanents and enters with counters for each (ReplacementSpec::enterPrompt). A second
    /// question is listed as unreadable.
    static EtbDevour parseFace(const CardFace &face);
};

/**
 * A card's own `K:Backup:N:<SVar>` keyword (CR 702.165): an enters trigger that puts N +1/+1 counters on target
 * creature and, when that is another creature, has it gain the abilities the SVar holds until end of turn. The SVar
 * must be one `DB$ Animate` line the server can run on that creature (keywords, granted triggers, activated
 * abilities and statics: rules::AnimateSpec); backupGrantProblems lists what keeps it from being granted.
 * Anything the keyword itself can't read (`Backup:X`, a missing SVar name, extra parts) is listed in `unsupported`
 * as a `keyword:Backup.*` reason and stays manual.
 */
struct EtbBackup
{
    int count = 0; ///< N, the +1/+1 counters
    QString svar;  ///< the SVar holding the granted abilities line
    QStringList unsupported;

    bool isValid() const
    {
        return unsupported.isEmpty() && count > 0 && !svar.isEmpty();
    }

    /// Parses one `K:` value; an invalid result without reasons for any other keyword.
    static EtbBackup parse(const QString &keyword);
};

/// The problems with the line @p svar grants (a `DB$ Animate` the server runs on the Backup target for the rest of
/// the turn): empty when it can be granted. Each reason is `keyword:Backup.*`, as checkSupport reports them.
QStringList backupGrantProblems(const QString &svar, const QMap<QString, QString> &svars);

/**
 * A permanent's "other creatures enter with an extra counter" replacement:
 * `K:ETBReplacement:Other:<SVar>:Mandatory:Battlefield:<ValidSelector>` where the SVar is
 * `DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ <T> | CounterNum$ <n>`. The selector is judged
 * against the entering card with this permanent as the source (`Other`, `YouCtrl`, `ChosenType`). `CounterNum$` is a
 * number or an amount about this permanent or the board (Giada, Font of Hope); an amount about the entering card
 * (`ReplacedCard$...`) isn't read. Anything else is listed in `unsupported` as `keyword:ETBReplacement.*`.
 */
struct EtbOtherCounter
{
    bool present = false; ///< the line is an `ETBReplacement:Other` with the five-part counter shape
    QString selector;
    QString type;
    int count = 0;     ///< the fixed number of counters; 0 when countExpr is set
    QString countExpr; ///< an amount worked out as the other permanent enters, without it
    QStringList unsupported;

    bool isValid() const
    {
        return present && unsupported.isEmpty();
    }

    /// Parses one `K:` value. `present` is false for any other keyword (and for the plain choose form).
    static EtbOtherCounter parse(const QString &keyword, const QMap<QString, QString> &svars);
};

} // namespace rules

#endif
