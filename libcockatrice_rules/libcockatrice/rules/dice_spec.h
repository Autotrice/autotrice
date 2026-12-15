#ifndef COCKATRICE_RULES_DICE_SPEC_H
#define COCKATRICE_RULES_DICE_SPEC_H

#include "card_script.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace rules
{

/// DICE-AND-COINS: the shapes of `RollDice` and `FlipCoin` the server automates. A roll is one die (`Sides$`, six by
/// default) whose result picks a sub-ability by `ResultSubAbilities$ 1-9:Name,10-20:Name,Else:Name`; a coin flip picks
/// `WinSubAbility$` / `LoseSubAbility$` (the caster calls it, which makes no difference to a fair coin) or, with
/// `NoCall$ True`, `HeadsSubAbility$` / `TailsSubAbility$`. Either may also have a plain `SubAbility$` that follows.
/// Only the sum of a multi-die roll selects a branch; a per-die branch ("each result") is not modelled.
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
    int modifier = 0;       ///< `Modifier$ N` on a RollDice: a literal added to the sum before the branch is picked
    bool untilLose = false; ///< `FlipUntilYouLose$ True`: flip until a loss; each flip runs its own branch
    int sides = 6;          ///< a coin has two: 1 is heads (and a win), 2 is tails (and a loss)
    QList<Range> ranges;
    QString elseName;
    QStringList reasons; ///< why the link isn't automated (`param:RollDice.X`); empty when it is

    /// Reads @p ability (a `RollDice` or `FlipCoin` link).
    static DiceSpec parse(const ScriptAbility &ability);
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

/// ResultSVar$: the parser adds a face SVar under this key for each name some roll of the face stores into. A script
/// SVar name can't hold a ':', so it never collides.
inline QString rollResultKey(const QString &name)
{
    return QStringLiteral("RollResult:") + name;
}

/// Notes on @p face every name a `RollDice | ResultSVar$` of its abilities or SVars stores into.
void declareRollResults(CardFace &face);

/// @p svars as the support check reads them: a declared roll result counts as a number. The server fills in the value
/// only once the roll is planned, so a link that reads it without an earlier roll is still refused at resolve.
QMap<QString, QString> withRollResults(const QMap<QString, QString> &svars);

} // namespace rules

#endif
