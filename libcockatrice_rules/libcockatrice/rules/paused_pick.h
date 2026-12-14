#ifndef PAUSED_PICK_H
#define PAUSED_PICK_H

#include "card_script.h"

#include <QSet>
#include <QString>

namespace rules
{

/// F1-6: links that may run before a pause: each runs straight through, so what follows it is the chain's own next
/// link (no branch, vote, dice or repeat). The parser and the resolver both read this list.
inline bool plainBeforePause(const QString &api)
{
    static const QSet<QString> apis = {"ChangeZone", "Destroy", "DestroyAll", "Token",   "DealDamage",
                                       "DamageAll",  "Draw",    "GainLife",   "Tap",     "LoseLife",
                                       "Untap",      "Pump",    "PumpAll",    "Cleanup", "PutCounter"};
    return apis.contains(api);
}

/// F1-6: the one pick a resolve may stop for after its first part ran (CR 608.2c): the last link of the chain, a plain
/// "that player discards N cards" or "that player sacrifices N permanents" with a literal N, for exactly one player,
/// who chooses. Anything else (a link after it, anything optional, remembered, random or chosen by somebody else)
/// keeps the spell manual.
inline bool pausedPick(const ScriptAbility &ability)
{
    const bool discard = ability.api == QLatin1String("Discard");
    if (!discard && ability.api != QLatin1String("Sacrifice")) {
        return false;
    }
    const QString validKey = discard ? QStringLiteral("DiscardValid") : QStringLiteral("SacValid");
    const QString amountKey = discard ? QStringLiteral("NumCards") : QStringLiteral("Amount");
    static const QSet<QString> ignored = {"StackDescription", "SpellDescription", "AILogic"};
    static const QSet<QString> onePlayer = {"You", "TargetedOwner", "TargetedController"};
    for (const auto &pair : ability.params) {
        const QString value = pair.second.trimmed();
        if (ignored.contains(pair.first)) {
            continue;
        }
        if (pair.first == validKey) {
            if (value.isEmpty() ||
                (!discard && (value == QLatin1String("Self") || value == QLatin1String("Card.Self")))) {
                return false;
            }
            continue;
        }
        if (pair.first == amountKey) {
            bool literal = false;
            if (value.toInt(&literal) < 1 || !literal) {
                return false;
            }
            continue;
        }
        if ((pair.first == QLatin1String("Defined") && onePlayer.contains(value)) ||
            (discard && pair.first == QLatin1String("Mode") && value == QLatin1String("TgtChoose"))) {
            continue;
        }
        return false;
    }
    return discard ? ability.has(QStringLiteral("Defined")) && ability.has(QStringLiteral("Mode"))
                   : ability.has(validKey);
}

} // namespace rules

#endif
