// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_STATIC_CONDITION_H
#define COCKATRICE_RULES_STATIC_CONDITION_H

#include "card_script.h"
#include "count_expr.h"
#include "valid_selector.h"

#include <QMap>
#include <QString>
#include <QStringList>
#include <memory>
#include <optional>

namespace rules
{

/// One comparison from `SVarCompare$` / `PresentCompare$` (`GE2`, `EQ0`, `GTY`).
struct ConditionCompare
{
    enum Op
    {
        GE,
        GT,
        LE,
        LT,
        EQ,
        NE,
        Mod, ///< `M<m><r>` (`M21` odd, `M20` even): the left side leaves remainder r when divided by m
    };
    Op op = GE;
    int value = 1;       ///< the literal operand (Forge's default is GE1); the remainder for Mod
    int modulus = 0;     ///< the divisor of a Mod compare
    QString operandSVar; ///< non-empty when the operand is an SVar name or a count expression (`GTY`,
                         ///< `Count$OppGreatestLifeTotal`); the caller supplies its value

    [[nodiscard]] bool test(int left, int right) const;
    static bool parse(const QString &text, ConditionCompare &out);
};

/// A literal-only compare (`GE2`, `EQ0`): an operator with a non-negative digit literal, rejecting SVar and Mod forms.
bool parseLiteralCompare(const QString &text, ConditionCompare &out);

/// What the caller measured for one condition. Anything left empty makes that part Unknown.
struct StaticConditionCounts
{
    std::optional<int> svar;              ///< the value of the CheckSVar$ expression
    std::optional<int> svarOperand;       ///< the SVar named by SVarCompare$, when it names one
    std::optional<int> secondSvar;        ///< the value of the CheckSecondSVar$ expression
    std::optional<int> secondSvarOperand; ///< the SVar named by SecondSVarCompare$, when it names one
    std::optional<int> thirdSvar;         ///< the value of the CheckThirdSVar$ expression
    std::optional<int> thirdSvarOperand;  ///< the SVar named by ThirdSVarCompare$, when it names one
    std::optional<int> present;           ///< how many objects match the IsPresent$ selector in presentZone
    std::optional<int> presentOperand;    ///< the SVar named by PresentCompare$, when it names one
    std::optional<Match> secondPresence;  ///< whether the IsPresent2$ condition holds
    std::optional<bool> named;            ///< whether the `Condition$ <name>` holds, when it can be told
    std::optional<bool> phase;            ///< whether the game is in one of the `Phases$` phases, when it can be told
};

/**
 * The condition on a `Mode$ Continuous` static: `CheckSVar$` with `SVarCompare$` (an SVar or count
 * expression against a number) and `IsPresent$` with `PresentCompare$` and `PresentZone$` (how many
 * matching objects exist; `IsPresent2$` adds a second such count, `PresentPlayer$` narrows whose zone, and
 * `PresentDefined$ Self` looks at the source only). When both are present, both must hold. Pure: the parser only
 * records what to measure; the caller measures it and passes the numbers to evaluate().
 *
 * Anything else that gates a static (any other `Condition$`, `IsPresent3$`,
 * an unparseable compare, an unsupported selector or zone) makes the condition unsupported: evaluate()
 * answers Unknown and the reasons name the parameters for the coverage report.
 */
struct StaticCondition
{
    bool conditional = false; ///< some condition parameter is present
    bool hasSVarCheck = false;
    QString svarName; ///< CheckSVar$ as written: an SVar name or a `Count$...` expression
    ConditionCompare svarCompare;
    bool hasSecondSVarCheck = false; ///< CheckSecondSVar$: a second expression, ANDed with the first
    QString secondSvarName;
    ConditionCompare secondSvarCompare;
    bool hasThirdSVarCheck = false; ///< CheckThirdSVar$: a third expression, ANDed with the others
    QString thirdSvarName;
    ConditionCompare thirdSvarCompare;
    bool hasPresence = false;
    ValidSelector presentSelector;
    QString presentZone =
        QStringLiteral("Battlefield"); ///< a zone list: Battlefield, Graveyard, Hand, Library or Exile
    QString presentPlayer;             ///< PresentPlayer$ You or Opponent; empty counts every player's
    bool presentSelfOnly = false;      ///< PresentDefined$ Self
    /// IsPresent$ in hand with a selector that isn't met by every card: the hand's cards are needed, not only its
    /// size. A caller that knows the hand fills BoardView::yourHand; otherwise the count stays Unknown.
    bool presentHandNeedsFacts = false;
    /// PresentDefined$ as written: "Self" (the source only) or "Remembered" (the cards the source remembers).
    QString presentDefined;
    std::shared_ptr<const StaticCondition> secondPresence; ///< IsPresent2$ and its companions
    ConditionCompare presentCompare;
    /// Why it can't be evaluated (`param:Condition`, `compare:XX1`, `zone:Stack`, `selector:...`).
    QStringList reasons;
    /// `Condition$
    /// PlayerTurn|NotPlayerTurn|Threshold|Hellbent|Metalcraft|Delirium|Monarch|FatefulHour|Blessing|MaxSpeed|Night`
    /// (the controller's turn, 7+ cards in their graveyard, no cards in hand, 3+ artifacts, 4+ card types in the
    /// graveyard, they are the monarch, 5 or less life, they have the city's blessing, it is night), plus `Revolt`,
    /// `Bargain` and `Foretold` (cast flags) and `Evolve` (the entering creature against the source); empty for none.
    QString named;
    /// `Phases$ <name>[,<name>...]` on a Continuous static or a cost line: the phases the static applies in, each a
    /// name
    /// (`End of Turn`, `Main1`, ...) or an `A->B` range. Empty for none.
    QStringList phases;
    /// A trigger's `CheckOnTriggeredCard$` gate: the expressions are counted for the card the event is about (the
    /// land that entered), not for the trigger's host, so the evaluator reads that card as the source.
    bool eventCardSource = false;
    /// The gate parameters as printed: two gates with the same ones are the same condition, whatever they answer now.
    QList<QPair<QString, QString>> written;

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    /// Whether @p key is a gate parameter this type reads, so a static's reader may leave it to condition.
    static bool isGateKey(const QString &key);
    /// As above for a reader of Continuous or cost lines: also `Phases$`, and on a cost line `PlayerTurn$`, which
    /// parseParams reads on those lines only.
    static bool isGateKey(const QString &key, const ScriptAbility &ability);

    /// `Kicked <n>` (`n` >= 1): how many times the spell must have been kicked for the condition to hold; 0 when
    /// @p name is not that form. A cast flag: the kick count is fixed when the spell is cast.
    static int kickedCount(const QString &name);

    /// Whether @p name is a cast flag (the kick count, `Bargain`, `Foretold`): it is fixed when the spell was cast, so
    /// no earlier link of the resolve can change it.
    static bool isCastFlag(const QString &name);

    /// Parses the condition of a Continuous static. A static without condition parameters (or any other
    /// line) gives conditional == false, which evaluates to Yes.
    static StaticCondition parse(const ScriptAbility &ability);

    /// Parses the condition parameters (IsPresent$, PresentCompare$, PresentZone$, CheckSVar$, SVarCompare$,
    /// and rejects other condition keys) of any ScriptAbility (e.g. a Continuous static or an AB$ Mana ability).
    /// An `AB$` line also reads `PlayerTurn$ True`, `OpponentTurn$ True` and `Activation$ Threshold|Delirium|Hellbent|
    /// Metalcraft` as the matching named condition (a second, different one is a reason).
    /// @p triggerGate: the line is a trigger's intervening-if, judged by phaseGateHolds, which fills the source's
    /// remembered cards and offers the trigger unless the gate is provably No. Only there are `PresentDefined$
    /// Remembered` and, on the battlefield, `YouOwn` beside `YouCtrl` in an at-least count read; a static needs a Yes
    /// it can't get for them, so it keeps them as reasons.
    static StaticCondition parseParams(const ScriptAbility &ability, bool triggerGate = false);

    /// Why the counts can't be measured from @p svars (`svar-missing:X`, `count:...`); empty when they can.
    [[nodiscard]] QStringList unmeasurable(const QMap<QString, QString> &svars,
                                           bool triggeredPlayerKnown = false) const;

    /// Every reason the condition can't be trusted: the parse reasons when unsupported, else what unmeasurable()
    /// reports. Empty means measurable: the one source measurable() is defined from.
    [[nodiscard]] QStringList blockers(const QMap<QString, QString> &svars, bool triggeredPlayerKnown = false) const
    {
        return isSupported() ? unmeasurable(svars, triggeredPlayerKnown) : reasons;
    }

    /// Whether the condition is supported and every count it reads can be measured from @p svars: the one guard a
    /// reader runs before it trusts evaluate(). False means evaluation would be a guess.
    [[nodiscard]] bool measurable(const QMap<QString, QString> &svars, bool triggeredPlayerKnown = false) const
    {
        return blockers(svars, triggeredPlayerKnown).isEmpty();
    }

    /// As above where the SVars may be absent: a null @p svars skips the count check, so only support is judged.
    [[nodiscard]] bool measurable(const QMap<QString, QString> *svars, bool triggeredPlayerKnown = false) const
    {
        return svars ? measurable(*svars, triggeredPlayerKnown) : isSupported();
    }

    /// Measures what evaluate() needs from @p board: the CheckSVar$ expression and the IsPresent$ count in
    /// PresentZone$ (counters included, through the SVar's `$CardCounters.TYPE`). A part that can't be known
    /// is left empty.
    [[nodiscard]] StaticConditionCounts measure(const BoardView &board, const QMap<QString, QString> &svars) const;
    /// Same as above over a read-only @ref BoardOverlay (fast-paths directly to the base view when no overrides exist).
    [[nodiscard]] StaticConditionCounts measure(const BoardOverlay &board, const QMap<QString, QString> &svars) const;

    /// Yes or No from the supplied counts; Unknown when unsupported or a needed count is missing.
    [[nodiscard]] Match evaluate(const StaticConditionCounts &counts) const;
};

/**
 * `S:Mode$ Continuous | AffectedDefined$ Self|Enchanted|Equipped | SetName$ <name>`, a layer 3 text
 * change: the affected battlefield permanent has that name (Witness Protection). The server reads it in
 * nameInEffect on every call, so it ends with the static. Only `ChosenName` is read from a choice (any other `Chosen*`
 * stays unsupported); a gated line, an `Affected$`-only line and an Enchanted/Equipped line without `Affected$` stay
 * unsupported.
 */
struct NameStatic
{
    bool present = false;   ///< a Continuous static with SetName$
    bool supported = false; ///< present, and the server applies it
    QString name;
    bool chosenName = false; ///< `SetName$ ChosenName`: the name is the source's chosen name (none chosen: no change)
    QString affectedDefined; ///< "Self", "Enchanted" or "Equipped"
    ValidSelector affected;  ///< `Affected$`; matches everything when the line has none
    bool hasAffected = false;

    static NameStatic parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
