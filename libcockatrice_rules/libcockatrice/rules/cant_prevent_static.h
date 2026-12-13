#ifndef COCKATRICE_RULES_CANT_PREVENT_STATIC_H
#define COCKATRICE_RULES_CANT_PREVENT_STATIC_H

#include "card_script.h"

#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/// `Mode$ CantPreventDamage` (CR 615.12): which damage a static keeps from being prevented.
struct CantPreventStatic
{
    enum Source
    {
        Any,          ///< no `ValidSource$`
        Self,         ///< `ValidSource$ Card.Self`: damage the permanent itself deals
        YourCreatures ///< `ValidSource$ Creature.YouCtrl`, combat damage only (whatever deals that is a creature)
    };

    bool present = false;
    bool combatOnly = false;
    Source source = Any;
    QStringList reasons; ///< why the static stays manual

    [[nodiscard]] bool supported() const
    {
        return present && reasons.isEmpty();
    }
    static CantPreventStatic parse(const ScriptAbility &ability);
};

/// Why the Effect @p link, which makes the CantPreventDamage static @p spec, stays manual; empty when it can run.
/// The server works out a whole spell's damage before its Effect exists, so damage the same card deals after the Effect
/// must be a case preventionStopper() answers.
QStringList
cantPreventEffectReasons(const CantPreventStatic &spec, const ScriptAbility &link, const QMap<QString, QString> &svars);

/// The supported Effect the spell @p face makes first that keeps all damage from being prevented, so that the damage
/// the spell itself deals afterwards can't be prevented either; null when there is none. The caller measures its
/// condition (LinkGate), if it has one: when that fails, nothing is stopped.
const ScriptAbility *preventionStopper(const CardFace &face);

} // namespace rules

#endif
