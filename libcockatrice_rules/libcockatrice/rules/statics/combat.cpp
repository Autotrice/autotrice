#include "static_checks.h"

#include "../attack_restrict.h"
#include "../cast_restriction.h"
#include "../combat_restriction.h"

namespace rules
{
namespace statics
{

/// CombatRestriction (CR-S2, COMBAT-RESTRICT-2).
bool checkCombatRestriction(const CardFace &face, const ScriptAbility &ability, QStringList &reasons)
{
    if (ability.api == QLatin1String("AttackRestrict")) {
        // ATTACK-RESTRICT: "no more than N creatures can attack [you] each combat"; the server reports the excess.
        for (const QString &reason : AttackRestrict::parse(ability).reasons) {
            reasons.append(QStringLiteral("static:AttackRestrict:") + reason);
        }
        return true;
    }
    if (ability.api == QLatin1String("IgnoreLandWalk")) {
        // IGNORE-LANDWALK: "creatures with <landwalk> can be blocked as though they didn't have it": the server stops
        // reporting that landwalk as an evasion (and as unblockable for must-block). Only `ValidKeyword$ Landwalk:X`.
        for (const auto &[key, value] : ability.params) {
            if (key == QLatin1String("Mode") || key == QLatin1String("Secondary") || isIgnoredParam(key)) {
                continue;
            }
            if (key == QLatin1String("ValidKeyword")) {
                if (!value.trimmed().startsWith(QLatin1String("Landwalk:"))) {
                    reasons.append(QStringLiteral("static:IgnoreLandWalk:ValidKeyword$ ") + value);
                }
            } else if (key == QLatin1String("EffectZone")) {
                if (value.trimmed() != QLatin1String("Battlefield") && value.trimmed() != QLatin1String("Command")) {
                    reasons.append(QStringLiteral("static:IgnoreLandWalk:zone:") + value.trimmed());
                }
            } else {
                reasons.append(QStringLiteral("static:IgnoreLandWalk:param:") + key);
            }
        }
        if (!ability.has(QStringLiteral("ValidKeyword"))) {
            reasons.append(QStringLiteral("static:IgnoreLandWalk:ValidKeyword"));
        }
        return true;
    }
    // A combat restriction the server reports as advisory issues (CR-S2): supported ones don't veto the card.
    // Conditional and unknown Target$ ones are unsupported and fall through to the veto below.
    if (const CombatRestriction combat = CombatRestriction::parse(ability); combat.isSupported() &&
                                                                      combat.condition.unmeasurable(face.svars).isEmpty() &&
                                                                      combat.unreadableX(face.svars).isEmpty()) {
        // COMBAT-RESTRICT-2: the combat part is applied; the other modes of a combined Mode$ stay manual.
        // CAST-RESTRICT: a CantBeActivated part the server enforces is no longer manual.
        const bool activationRead = CastRestrictionStatic::parse(ability).isSupported();
        for (const QString &mode : combat.manualModes) {
            if (activationRead && mode == QLatin1String("CantBeActivated")) {
                continue;
            }
            reasons.append(QStringLiteral("static:mode.") + mode);
        }
        return true;
    }
    return false;
}

} // namespace statics
} // namespace rules
