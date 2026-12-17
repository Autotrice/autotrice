#ifndef SERVER_EARLIER_TARGETS_H
#define SERVER_EARLIER_TARGETS_H

// LOSELIFE-TARGETED: `Defined$ Targeted` on a link that has no arrows of its own names what the nearest earlier
// targeted link of the chain chose ("target opponent sacrifices a creature ... and loses 3 life"). The resolver keeps
// those in EffectPlanContext::targets while it plans, so nothing here is stored, serialized or undone.

#include "../effect_handler.h"

#include <QList>
#include <QString>

namespace earliertargets
{

/// True for the forms this helper reads. Only valid on a link without its own ValidTgts$ (the rules check refuses the
/// rest). H10a: `ParentTarget` is the same record when the parent is the lone targeting link right before this one
/// (checkChain refuses the other shapes).
inline bool names(const QString &defined)
{
    return defined == QLatin1String("Targeted") || defined == QLatin1String("ParentTarget");
}

/// The players among the earlier link's targets, for an effect on players (LoseLife, GainLife). A card target is not a
/// player, so it is refused and left to the player; no targets at all is not an error (the effect does nothing).
inline QString players(const EffectPlanContext &ctx, QList<Server_Player *> &out)
{
    for (const EffectTarget &each : ctx.targets) {
        if (!each.player) {
            return QStringLiteral("Defined$ Targeted names a card here, not a player; resolve it by hand");
        }
        out.append(each.player);
    }
    return {};
}

} // namespace earliertargets

#endif
