/** @file cast_number.h
 *  @brief The numbers a caster announces while casting a spell (CR 601.2b), read from the script.
 *  @ingroup Rules
 */

#ifndef COCKATRICE_RULES_CAST_NUMBER_H
#define COCKATRICE_RULES_CAST_NUMBER_H

#include "card_script.h"
#include "cost.h"

#include <optional>

namespace rules
{

/// ANNOUNCED-NUMBER: `SP$ ... | AnnounceType$ ChooseNumber | Min$ 0 | Max$ 5`: the range of the number chosen as the
/// spell is cast and read as `Count$ChosenNumber` when it resolves. Only literal bounds, a short list, and no `Cost$`
/// of its own (an X there is the announced value, which the payment records instead).
std::optional<QPair<int, int>> castNumberRange(const ScriptAbility &ability);

/// The same for the face's one spell line; empty when it has none or several.
std::optional<QPair<int, int>> castNumberRange(const CardFace &face);

/// The most often one additional cost may be announced as paid (the Multikicker limit): payment adds the cost that
/// many times.
inline constexpr int kMaxAnnouncedPayments = 1000;

struct AnnouncedCost
{
    QString text; ///< the cost as the script writes it (`1 R`), for the question
    Cost cost;
};

/// ANNOUNCED-COST: the face's `K:AnnouncedCost:<cost>` lines, in the order their counts are asked.
QList<AnnouncedCost> announcedCosts(const CardFace &face);

/// KW-CHORUS: a permanent's `K:As an additional cost to cast creature spells, you may pay any amount of mana. ...`
/// (Chorus of the Conclave). Every creature spell may pay {1} any number of times as an additional cost; the count is
/// announced after the spell's own announced costs and becomes its +1/+1 counters as it enters.
bool isChorusKeyword(const QString &line);
/// The announced costs of a spell: the face's own, then the Chorus count when @p chorus (a creature spell with a
/// Chorus permanent on the battlefield) adds one ({1}, paid per count).
QList<AnnouncedCost> announcedCostsWith(const CardFace &face, bool chorus);

} // namespace rules

#endif
