#include "panharmonicon_static.h"

#include "script_support.h"

#include <QSet>

namespace rules
{

PanharmoniconStatic PanharmoniconStatic::parse(const ScriptAbility &ability)
{
    PanharmoniconStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode")) {
        return result;
    }
    const bool disable = ability.api == QLatin1String("DisableTriggers");
    if (!disable && ability.api != QLatin1String("Panharmonicon")) {
        return result;
    }
    result.isPanharmonicon = true;
    result.disable = disable;

    static const QSet<QString> allowed = {"ValidMode", "ValidCard", "ValidCause", "Destination", "Origin"};
    for (const auto &[key, value] : ability.params) {
        if (isIgnoredParam(key) || allowed.contains(key)) {
            continue;
        }
        // Secondary$ True only marks a repeated rules-text line (Hushbringer's second static carries the same
        // Description$); it changes nothing about what the static does.
        if (disable && key == QLatin1String("Secondary") && value.trimmed() == QLatin1String("True")) {
            continue;
        }
        result.reasons.append(QStringLiteral("param:") + key);
    }

    const QString validMode = ability.param(QStringLiteral("ValidMode")).trimmed();
    const QStringList modes = validMode.split(QLatin1Char(','), Qt::SkipEmptyParts);
    const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
    const QString destination = ability.param(QStringLiteral("Destination")).trimmed();
    auto allIn = [&](const QStringList &names) {
        for (const QString &mode : modes) {
            if (!names.contains(mode.trimmed())) {
                return false;
            }
        }
        return !modes.isEmpty();
    };
    bool needsCause = true;
    if (modes.isEmpty() && !disable) {
        result.mode = Mode::Any;
        needsCause = false;
    } else if (allIn({"ChangesZone", "ChangesZoneAll"}) && destination == QLatin1String("Battlefield") && origin.isEmpty()) {
        result.mode = Mode::Entered;
    } else if (allIn({"ChangesZone", "ChangesZoneAll"}) && origin == QLatin1String("Battlefield") &&
               destination == QLatin1String("Graveyard")) {
        result.mode = Mode::Dying;
    } else if (disable) {
        // DisableTriggers: only the zone-change forms are suppressed by the server; any other ValidMode$, or none,
        // stays manual.
        result.reasons.append(QStringLiteral("mode:") + (validMode.isEmpty() ? QStringLiteral("(none)") : validMode));
    } else if (allIn({"Attacks", "AttackersDeclared", "AttackersDeclaredOneTarget"})) {
        result.mode = Mode::Attacks;
    } else if (allIn({"Drawn"})) {
        result.mode = Mode::Drawn;
        needsCause = false;
    } else {
        result.reasons.append(QStringLiteral("mode:") + (validMode.isEmpty() ? QStringLiteral("(none)") : validMode));
    }
    if (result.mode != Mode::Entered && result.mode != Mode::Dying && !origin.isEmpty()) {
        result.reasons.append(QStringLiteral("param:Origin"));
    }
    if (result.mode != Mode::Entered && result.mode != Mode::Dying && !destination.isEmpty()) {
        result.reasons.append(QStringLiteral("param:Destination"));
    }

    QString card = ability.param(QStringLiteral("ValidCard")).trimmed();
    if (disable) {
        if (card.isEmpty()) {
            card = QStringLiteral("Card"); // no ValidCard$: every permanent's abilities
        }
        // The disabled ability belongs to a permanent on the battlefield: a watcher is one of those, so the
        // property needs no judging (a card that left the battlefield is excluded where the offers are built).
        static const QString inZone = QStringLiteral("+inZoneBattlefield");
        if (card.endsWith(inZone)) {
            card.chop(inZone.size());
            result.watcherOnBattlefield = true;
        }
    }
    const QString cause = ability.param(QStringLiteral("ValidCause")).trimmed();
    result.validCard = ValidSelector::parse(card);
    result.validCause = ValidSelector::parse(cause);
    if (card.isEmpty() || !result.validCard.isSupported()) {
        result.reasons.append(QStringLiteral("valid:ValidCard.") + card);
    }
    if (needsCause ? (cause.isEmpty() || !result.validCause.isSupported()) : !cause.isEmpty()) {
        result.reasons.append(QStringLiteral("valid:ValidCause.") + cause);
    }
    return result;
}

} // namespace rules
