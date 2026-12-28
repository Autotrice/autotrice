// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DICE_SPEC_H
#define COCKATRICE_RULES_DICE_SPEC_H

#include "card_script.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/// DICE-AND-COINS: the shapes of `RollDice` and `FlipCoin` the server automates. A roll is one die (`Sides$`, six by
/// default) whose result picks a sub-ability by `ResultSubAbilities$ 1-9:Name,10-20:Name,Else:Name`; a coin flip picks
/// `WinSubAbility$` / `LoseSubAbility$` (the caster calls it, which makes no difference to a fair coin) or, with
/// `NoCall$ True`, `HeadsSubAbility$` / `TailsSubAbility$`. Either may also have a plain `SubAbility$` that follows.
/// The sum of a multi-die roll selects one branch, unless `SubsForEach$ True` runs a branch per kept die or
/// `UseHighestRoll$ True` lets the highest kept die pick it.
struct DiceSpec
{
    struct Range
    {
        int low = 0;
        int high = 0;
        QString name; ///< the SVar of the sub-ability that runs for a result in [low, high]
    };

    bool isCoin = false;
    QString resultSVar; ///< `ResultSVar$`: the name later links of the same resolve read the roll by
    int amount =
        1; ///< `Amount$ N`: N dice roll together and the sum picks the branch; on a FlipCoin, N flips each run a branch
    int modifier = 0;     ///< `Modifier$ N` on a RollDice: a literal added to the sum before the branch is picked
    QString amountText;   ///< `Amount$ X` / `Count$...` (not a literal): the server counts it when it rolls
    QString modifierText; ///< `Modifier$ Y` / `Count$...` (not a literal): the server counts it when it rolls
    QString
        chosenSVar; ///< `ChosenSVar$ X`: the roller keeps one of the dice (needs `Amount$` of two or more) and X is it
    QString otherSVar;    ///< `OtherSVar$ Y`: the sum of the dice the roller did not keep
    bool evenOdd = false; ///< `EvenOddResults$ True`: the rolls store `EvenResults` / `OddResults`, the count of each
    bool different =
        false; ///< `DifferentResults$ True`: the roll stores `DifferentResults`, the count of distinct results
    bool maxRolls = false;       ///< `MaxRollsResults$ True`: the roll stores `MaxRolls`, how many dice showed `Sides`
    bool noteDoubles = false;    ///< `NoteDoubles$ True`: the roll stores `Doubles` (1 when every die showed the same)
    bool subsForEach = false;    ///< `SubsForEach$ True`: each kept die runs its own branch, in roll order
    bool storeResults = false;   ///< `StoreResults$ True`: the dice stay on the roller's source card (Centaur of Attention)
    bool rerollResults = false;  ///< `RerollResults$ True`: may reroll any of the stored dice the source card holds
    bool useHighestRoll = false; ///< `UseHighestRoll$ True`: the highest kept die picks the branch instead of the sum
    int ignoreLower = 0;         ///< `IgnoreLower$ N`: the N lowest dice are rolled and announced but don't count
    bool untilLose = false;      ///< `FlipUntilYouLose$ True`: flip until a loss; each flip runs its own branch
    int sides = 6;               ///< a coin has two: 1 is heads (and a win), 2 is tails (and a loss)
    QList<Range> ranges;
    QString elseName;
    /// A coin flipped `Amount$` times with `NoCall$ True` Heads/Tails branches, where a branch reads the count as an
    /// SVar (`NumTurns$ X`): every coin is flipped first, then each branch runs once with `countSVar` bound to its
    /// own count (heads for the Heads branch, tails for the Tails branch), only if that count is above zero.
    bool headsCountOnce = false;
    /// `FlipUntilYouLose$ True` with a `WinSubAbility$` that reads `Wins` (and no lose branch): the win branch runs
    /// once after the last flip with `Wins` bound to the number of flips won (Forge's FlipCoinEffect). `countSVar` is
    /// `Wins`.
    bool winsOnce = false;
    /// `ForEachPlayer$ Opponent` on a FlipCoin with Win/Lose branches: one flip per opponent (Mutalith Vortex Beast).
    /// Like the once-mode above, the Win branch runs once with `Wins` bound to the flips won. The Lose branch runs
    /// once with the opponents whose flip lost remembered (`Defined$ Remembered`), or with `Losses` bound.
    bool forEachOpponent = false;
    bool loseRemembers = false; ///< the Lose branch reads `Remembered`: the losing opponents
    QString loseCountSVar; ///< Win/Lose once-mode: the name the Lose branch reads its count by (`Losses`)
    QString countSVar;   ///< `SaveNumFlipsToSVar$` (default `X`): the name the branch reads the count by
    QStringList reasons; ///< why the link isn't automated (`param:RollDice.X`); empty when it is

    /// Reads @p ability (a `RollDice` or `FlipCoin` link). @p svars are the face's SVars: with them an `Amount$` or
    /// `Modifier$` that is a count the server reads is accepted; without them only literals are.
    static DiceSpec parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
    /// The sub-ability SVar for @p result, or an empty string when none runs.
    [[nodiscard]] QString branchFor(int result) const;
    /// Every sub-ability SVar the link can run, for checking them as chains.
    [[nodiscard]] QStringList branchNames() const;
};

/// The param the resolver adds to a link once it has rolled, so the handler logs the roll that picked the branch.
inline QString rolledParam()
{
    return QStringLiteral("RolledValue");
}

/// The comma-separated individual dice the resolver rolled for a multi-die roll (`RolledValue` is their sum).
inline QString rolledDiceParam()
{
    return QStringLiteral("RolledDice");
}

/// The comma-separated dice that count after the ignored ones are dropped (an advantage line's lowest die,
/// `IgnoreLower$`), in roll order. A RolledDie event is noted only for these: an ignored roll never happened (CR
/// 706.6), so it neither triggers nor advances the `Number$` ordinal.
inline QString rolledKeptParam()
{
    return QStringLiteral("RolledKept");
}

/// The highest result among the dice that count (the die plus the roll's modifier, CR 706.2); a RolledDieOnce
/// trigger reads it as `TriggerCountMax$Result`.
inline QString rolledHighestParam()
{
    return QStringLiteral("RolledHighest");
}

/// The `name=value,name=value` SVars a roll stores for the links after it (the chosen die, the others, even/odd
/// counts).
inline QString rolledStoreParam()
{
    return QStringLiteral("RolledStore");
}

/// The `index=value,index=value` stored dice a reroll replaces on the source card (RerollResults$).
inline QString rolledRerollParam()
{
    return QStringLiteral("RolledReroll");
}

/// `playerId:cardId` of the permanent a roll stores its dice on (`StoreResults$`) or rerolls stored dice of
/// (`RerollResults$`), put on the link by the resolver.
inline QString rolledHostParam()
{
    return QStringLiteral("RolledHost");
}

/// The `playerId:cardId:P|T:value` entries a roll sets as base power (P) or toughness (T), after its roller exchanged
/// a die's result with it.
inline QString rolledBasePtParam()
{
    return QStringLiteral("RolledBasePt");
}

/// ResultSVar$: the parser adds a face SVar under this key for each name some roll of the face stores into. A script
/// SVar name can't hold a ':', so it never collides.
inline QString rollResultKey(const QString &name)
{
    return QStringLiteral("RollResult:") + name;
}

/// The SVar names `EvenOddResults$ True` fills with how many dice came up even and odd.
inline QString evenResultsName()
{
    return QStringLiteral("EvenResults");
}
inline QString oddResultsName()
{
    return QStringLiteral("OddResults");
}

/// The SVar name `DifferentResults$ True` fills with how many distinct results the dice showed.
inline QString differentResultsName()
{
    return QStringLiteral("DifferentResults");
}

/// The SVar name `MaxRollsResults$ True` fills with how many dice showed the highest face (`Sides$`).
inline QString maxRollsName()
{
    return QStringLiteral("MaxRolls");
}

/// The SVar name `NoteDoubles$ True` fills: 1 when every die showed the same result, 0 otherwise.
inline QString doublesName()
{
    return QStringLiteral("Doubles");
}

/// `K:ETBReplacement:Other:<SVar>` whose chain is `RollDice | ResultSVar$ A | SubAbility$ B`, `RollDice | ResultSVar$ C
/// | SubAbility$ D`, `Animate | Defined$ Self | Power$ A | Toughness$ C | Duration$ Permanent` (Vedalken
/// Squirrel-Whacker): as the permanent enters its roller rolls two six-sided dice and its base power and toughness
/// become the results for good. @ref present is true for a RollDice-rooted line; @ref isValid when it is exactly that
/// shape (anything else stays manual).
struct EtbRollPt
{
    bool present = false;
    QString powerSvar;
    QString toughnessSvar;
    [[nodiscard]] bool isValid() const
    {
        return present && !powerSvar.isEmpty() && !toughnessSvar.isEmpty();
    }
    static EtbRollPt parse(const CardFace &face);
};

/// Notes on @p face every name a `RollDice | ResultSVar$` of its abilities or SVars stores into.
void declareRollResults(CardFace &face);

/// @p svars as the support check reads them: a declared roll result counts as a number. The server fills in the value
/// only once the roll is planned, so a link that reads it without an earlier roll is still refused at resolve.
QMap<QString, QString> withRollResults(const QMap<QString, QString> &svars);

} // namespace rules

#endif
