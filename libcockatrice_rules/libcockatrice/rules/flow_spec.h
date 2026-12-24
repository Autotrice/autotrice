// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_FLOW_SPEC_H
#define COCKATRICE_RULES_FLOW_SPEC_H

#include "card_script.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace rules
{

/// Offered-trigger sentinel index for a reflexive trigger put on the stack by `ImmediateTrigger`.
/// Above TypeCycling (90000) and Ward (91000) and below Effect triggers (100000); the token's
/// `offeredTriggerSvar` names the `Execute$` SVar on the source face.
constexpr int kImmediateTriggerOffer = 92000;

/**
 * What a control-flow ability says (FLOW-S0a). Parsing only: nothing here runs anything. It reads the
 * Forge APIs that decide which other ability runs: `DelayedTrigger`, `ImmediateTrigger`, `RepeatEach`,
 * `Branch`, `GenericChoice`, `FlipCoin` and `RollDice` (`A:` lines and `DB$` SVars). Sub-ability names are
 * resolved one level deep against the face's SVars; a name with no SVar leaves the spec unsupported with
 * a reason (`svar:missing:Name`). Shapes this parser does not model also come back unsupported.
 */
struct FlowSpec
{
    enum class Kind
    {
        DelayedTrigger,
        ImmediateTrigger,
        RepeatEach,
        Branch,
        GenericChoice,
        FlipCoin,
        RollDice,
    };

    /// A sub-ability named by a parameter, looked up in the face's SVars.
    struct SubRef
    {
        QString name;           ///< as written (`DBToken`)
        bool resolved = false;  ///< an SVar of that name exists
        ScriptAbility ability;  ///< the SVar parsed; invalid (no kind) when it is not an `AB$/DB$` line
        QString text;           ///< the SVar verbatim

        [[nodiscard]] bool isSet() const
        {
            return !name.isEmpty();
        }
    };

    /// One `RollDice` result bucket: `1-9:DBLow`, `20:DBCrit` or `Else:DBOther`.
    struct RollResult
    {
        int min = 0;
        int max = 0;
        bool isElse = false;
        SubRef sub;
    };

    Kind kind = Kind::DelayedTrigger;
    QString api;  ///< the API name as written
    QString line; ///< `AB`, `SP` or `DB`
    QString cost; ///< `Cost$` as written, empty when none
    QString defined; ///< `Defined$` (who chooses/flips/rolls), empty = the controller
    SubRef next;     ///< `SubAbility$`, runs after the flow ability

    // DelayedTrigger / ImmediateTrigger
    QString triggerMode; ///< `Mode$` (`Phase`, `ChangesZone`, `SpellCast`); empty for ImmediateTrigger
    /// Every trigger-side parameter other than Mode and Execute (`Phase`, `ValidCard`, `Origin`, `ThisTurn`,
    /// `RememberObjects`, ...), in source order.
    QList<QPair<QString, QString>> triggerParams;
    SubRef execute; ///< `Execute$`: the ability the trigger runs
    bool thisTurn = false; ///< `ThisTurn$ True`
    bool nextTurn = false; ///< `NextTurn$ True`

    // RepeatEach
    QString repeatPlayers; ///< `RepeatPlayers$` (`Opponent`, `Player`)
    QString repeatCards;   ///< `RepeatCards$`
    QString repeatDefined; ///< `DefinedCards$`
    QString repeatTypes;   ///< `RepeatTypesFrom$`
    QString repeatZone;    ///< `Zone$`
    SubRef repeatSub;      ///< `RepeatSubAbility$`

    // Branch
    QString branchSVar;    ///< `BranchConditionSVar$`
    SubRef branchSVarText; ///< the SVar it names (`X`), resolved when present
    QString branchOp;      ///< `EQ`, `NE`, `GT`, `GE`, `LT` or `LE`; `GE` when no compare is written
    QString branchOperand; ///< the right-hand side as written (`1`, `Y`); `1` when no compare is written
    SubRef trueSub;        ///< `TrueSubAbility$`
    SubRef falseSub;       ///< `FalseSubAbility$`, unset when absent

    // GenericChoice
    QList<SubRef> choices; ///< `Choices$`, comma separated, in order

    // FlipCoin
    SubRef winSub;   ///< `WinSubAbility$`
    SubRef loseSub;  ///< `LoseSubAbility$`
    SubRef headsSub; ///< `HeadsSubAbility$` (NoCall flips)
    SubRef tailsSub; ///< `TailsSubAbility$`
    bool noCall = false; ///< `NoCall$ True`: nobody calls the flip, heads/tails decide

    // RollDice
    QString sides = QStringLiteral("6"); ///< `Sides$`, as written
    QString amount = QStringLiteral("1"); ///< `Amount$`, as written
    QString modifier;                     ///< `Modifier$`, empty when none
    QString resultSVar;                   ///< `ResultSVar$`
    QList<RollResult> results;            ///< `ResultSubAbilities$`, in written order

    /// Why this ability cannot be automated, as `category:detail`. Empty when it is fully parsed.
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    /// Parses one ability line whose API is one of the seven; false for any other API. `line` is an `A:` line
    /// or an SVar value that parsed as an ability.
    static bool parse(const CardFace &face, const ScriptAbility &line, FlowSpec &out);
    /// Every flow ability on a face: its `A:` lines, then its ability SVars (name order).
    static QList<FlowSpec> parseFace(const CardFace &face);
    /// The API names this parser reads.
    static QStringList apiNames();
    static bool isFlowApi(const QString &api);
};

} // namespace rules

#endif
