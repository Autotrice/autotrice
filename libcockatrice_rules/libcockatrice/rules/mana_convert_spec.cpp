#include "mana_convert_spec.h"

#include "gap_report.h"
#include "script_support.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

ManaConvertStatic ManaConvertStatic::parse(const ScriptAbility &ability)
{
    ManaConvertStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("ManaConvert")) {
        return result;
    }
    result.present = true;

    static const QSet<QString> allowed = {"ManaConversion", "ValidPlayer", "ValidCard",
                                          "ValidSA",        "EffectZone",  "Secondary"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!isIgnoredParam(key) && !allowed.contains(key)) {
            result.reasons.append(QStringLiteral("param.") + key);
        }
    }

    const QString conversion = ability.param(QStringLiteral("ManaConversion")).trimmed();
    result.restricts = conversion.contains(QLatin1String("<-"));
    if (const std::optional<ManaConversion> parsed = ManaConversion::parse(conversion)) {
        result.conversion = *parsed;
    } else {
        result.reasons.append(QStringLiteral("conversion.") + conversion);
    }

    const QString zone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (zone != QLatin1String("Battlefield")) {
        result.reasons.append(QStringLiteral("effect-zone.") + zone);
    }

    if (ability.has(QStringLiteral("ValidPlayer"))) {
        const QString who = ability.param(QStringLiteral("ValidPlayer")).trimmed();
        result.youOnly = who == QLatin1String("You");
        if (!result.youOnly) {
            result.reasons.append(QStringLiteral("player.") + who);
        }
    }

    if (ability.has(QStringLiteral("ValidSA"))) {
        result.spells = false;
        result.activated = false;
        result.specialCosts = false;
        for (const QString &word : ability.param(QStringLiteral("ValidSA")).split(QLatin1Char(','))) {
            if (word.trimmed() == QLatin1String("Spell")) {
                result.spells = true;
            } else if (word.trimmed() == QLatin1String("Activated")) {
                result.activated = true;
            } else {
                result.reasons.append(QStringLiteral("valid-sa.") + word.trimmed());
            }
        }
    }

    if (ability.has(QStringLiteral("ValidCard"))) {
        result.hasSelector = true;
        result.specialCosts = false;
        QString selector = ability.param(QStringLiteral("ValidCard")).trimmed();
        if (!result.spells) {
            // An ability's source only counts on the battlefield here (covers()), so the word says nothing more.
            static const QRegularExpression onBattlefield(QStringLiteral("\\+inZoneBattlefield\\b"));
            selector.remove(onBattlefield);
        }
        result.affected = ValidSelector::parse(selector);
        for (const QString &part : result.affected.unsupported) {
            result.reasons.append(QStringLiteral("valid:") + part);
        }
    }
    return result;
}

bool ManaConvertStatic::scopeRead() const
{
    for (const QString &reason : reasons) {
        // Only the selector, the conversion and the zone leave the kind of payment alone: an unread word of ValidSA$,
        // an unread ValidPlayer$ or any other parameter might cover more.
        if (!reason.startsWith(QLatin1String("valid:")) && !reason.startsWith(QLatin1String("conversion.")) &&
            !reason.startsWith(QLatin1String("effect-zone."))) {
            return false;
        }
    }
    return true;
}

Match ManaConvertStatic::covers(const SpendPurpose &purpose, bool byController) const
{
    if (!present || (youOnly && !byController)) {
        return Match::No;
    }
    if (!isSupported() && !scopeRead()) {
        reportGap(QStringLiteral("static:mana-convert-unknown"), reasons.join(QLatin1Char(' ')));
        return Match::Unknown;
    }
    switch (purpose.kind) {
        case SpendPurpose::Spell:
            if (!spells) {
                return Match::No;
            }
            break;
        case SpendPurpose::Ability:
            // A card in hand or a graveyard (cycling, unearth) is no "permanent you control" and no source in play.
            if (!activated || (hasSelector && !purpose.onBattlefield)) {
                return Match::No;
            }
            break;
        default:
            if (!specialCosts) {
                return Match::No;
            }
            break;
    }
    if (!isSupported()) {
        reportGap(QStringLiteral("static:mana-convert-unknown"), reasons.join(QLatin1Char(' ')));
        return Match::Unknown;
    }
    return hasSelector ? affected.matches(purpose.facts) : Match::Yes;
}

} // namespace rules
