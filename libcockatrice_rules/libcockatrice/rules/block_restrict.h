#ifndef COCKATRICE_RULES_BLOCK_RESTRICT_H
#define COCKATRICE_RULES_BLOCK_RESTRICT_H

#include "card_script.h"
#include "script_support.h"

#include <QString>
#include <QStringList>

namespace rules
{

/// `Mode$ BlockRestrict | MaxBlockers$ N`: no more than N creatures can block each combat, over all defending players.
/// Pure parse; the server reports a combat with more blockers as an advisory issue.
struct BlockRestrict
{
    int max = 0;
    QStringList reasons; ///< why the server can't use it (`param:ValidDefender`, `MaxBlockers`, `zone:...`)

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    static BlockRestrict parse(const ScriptAbility &ability)
    {
        BlockRestrict result;
        bool ok = false;
        result.max = ability.param(QStringLiteral("MaxBlockers")).trimmed().toInt(&ok);
        if (!ok || result.max < 0) {
            result.reasons.append(QStringLiteral("MaxBlockers"));
        }
        for (const auto &[key, value] : ability.params) {
            if (key == QLatin1String("Mode") || key == QLatin1String("MaxBlockers") ||
                key == QLatin1String("Secondary") || isIgnoredParam(key)) {
                continue;
            }
            if (key != QLatin1String("EffectZone")) {
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            } else if (value.trimmed() != QLatin1String("Battlefield") && value.trimmed() != QLatin1String("Command")) {
                result.reasons.append(QStringLiteral("zone:") + value.trimmed());
            }
        }
        return result;
    }
};

} // namespace rules

#endif
