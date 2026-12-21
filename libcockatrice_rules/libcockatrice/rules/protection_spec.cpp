#include "protection_spec.h"

#include "gap_report.h"

namespace rules
{

namespace
{
/// PROTECTION-PLAYER: Forge names the controller of the source in a quality (`Protection:Player.Opponent`,
/// `Protection:Player.PlayerUID_ChosenPlayerUID`) and in an exception (`...:Aura.ControlledBy
/// Player.PlayerUID_HostCardControllerUID`). The matcher reads the same player as a `ControlledBy` property, and the
/// host's controller as the enchanted controller the facts carry, so the line is read instead of left unknown.
QString qualitySelectorText(const QString &quality)
{
    if (quality == QLatin1String("Player.Opponent") || quality == QLatin1String("Player.PlayerUID_ChosenPlayerUID")) {
        QString player = quality;
        player.replace(QLatin1String("PlayerUID_ChosenPlayerUID"), QLatin1String("Player.Chosen"));
        return QStringLiteral("Card.ControlledBy ") + player;
    }
    return quality;
}

QString exceptionSelectorText(const QString &exception)
{
    QString text = exception;
    text.replace(QLatin1String("Player.PlayerUID_HostCardControllerUID"), QLatin1String("Player.EnchantedController"));
    return text;
}

/// A trailing exception of `Protection:<quality>:<text>:<exception>[,<exception>]`. The text Forge writes after the
/// quality describes the effect, and names what it doesn't remove; a source it names is exempt.
void readExceptions(const QStringList &parts, ProtectionSpec &spec)
{
    for (int i = 3; i < parts.size(); ++i) {
        for (const QString &raw : parts[i].split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString exception = raw.trimmed();
            if (exception.isEmpty() || exception == QLatin1String("SBA")) {
                continue; // a marker, not a selector
            }
            if (exception == QLatin1String("Card.CardUID_HostCardUID")) {
                spec.hostException = true; // the card granting the protection; only an attach check knows it
                continue;
            }
            const ValidSelector selector = ValidSelector::parse(exceptionSelectorText(exception));
            if (selector.isSupported()) {
                spec.exceptions.append(selector);
            } else {
                spec.exceptionUnreadable = true;
            }
        }
    }
}

/// The answer once the protection itself matched: an exception turns Yes into No, an unreadable one into Unknown.
Match exceptionVerdict(const ProtectionSpec &spec, const CardFacts &source)
{
    if (spec.hostException && source.isSource) {
        return Match::No;
    }
    bool unknown = spec.exceptionUnreadable;
    for (const ValidSelector &exception : spec.exceptions) {
        const Match m = exception.matches(source);
        if (m == Match::Yes) {
            return Match::No;
        }
        if (m == Match::Unknown) {
            unknown = true;
        }
    }
    return unknown ? Match::Unknown : Match::Yes;
}
} // namespace

ProtectionSpec ProtectionSpec::parse(const QString &keyword)
{
    ProtectionSpec spec;
    const QString text = keyword.trimmed();
    QString quality;
    if (text.compare(QLatin1String("ProtectionColor"), Qt::CaseInsensitive) == 0) {
        // Forge's alias for "protection from any color" (Escaped Shapeshifter): every color, so eachColor.
        spec.present = true;
        spec.eachColor = true;
        spec.quality = text;
        return spec;
    }
    if (text.startsWith(QLatin1String("Protection from "), Qt::CaseInsensitive)) {
        const QString rest = text.mid(QStringLiteral("Protection from ").size()).trimmed();
        quality = rest;
        const QString lower = rest.toLower();
        if (lower == QLatin1String("everything")) {
            spec.present = true;
            spec.everything = true;
            spec.quality = quality;
            return spec;
        }
        if (lower == QLatin1String("each color")) {
            spec.present = true;
            spec.eachColor = true;
            spec.quality = quality;
            return spec;
        }
        static const QStringList colors = {QStringLiteral("white"), QStringLiteral("blue"), QStringLiteral("black"),
                                           QStringLiteral("red"), QStringLiteral("green")};
        if (colors.contains(lower)) {
            spec.selector = ValidSelector::parse(QStringLiteral("Card.%1").arg(lower.at(0).toUpper() + lower.mid(1)));
        } else {
            // A named quality ("Protection from EachCMCAmongDefined", "Protection from NotCommanderColorID"): read
            // it with the matcher, which knows the defined and player properties. A quality it can't evaluate
            // leaves the line unreadable, so the players resolve it.
            spec.selector = ValidSelector::parse(rest, false, false, false, false, true);
            if (!spec.selector.isSupported()) {
                // `Protection from red.Doesn't remove ...`: text after the period describes the effect, not the
                // quality.
                const qsizetype dot = rest.indexOf(QLatin1Char('.'));
                const QString before = dot > 0 ? rest.left(dot).trimmed() : QString();
                const QString beforeLower = before.toLower();
                if (colors.contains(beforeLower)) {
                    quality = before;
                    spec.selector = ValidSelector::parse(
                        QStringLiteral("Card.%1").arg(beforeLower.at(0).toUpper() + beforeLower.mid(1)));
                }
            }
        }
        if (!spec.selector.isSupported()) {
            return spec;
        }
    } else if (text.startsWith(QLatin1String("Protection:"))) {
        const QStringList parts = text.split(QLatin1Char(':'));
        quality = parts.value(1).trimmed();
        if (quality.isEmpty()) {
            return spec;
        }
        // X/Y and named SVar tests (Card.cmcNEChosenNumber) and the Spell base (Protection:Spell) are read; a stat
        // test against a value the board doesn't supply still answers Unknown when matched.
        spec.selector = ValidSelector::parse(qualitySelectorText(quality), true, true, false, true, true);
        readExceptions(parts, spec);
    } else {
        return spec;
    }
    spec.present = true;
    spec.quality = quality;
    return spec;
}

Match ProtectionSpec::matches(const CardFacts &source) const
{
    if (!present) {
        return Match::No;
    }
    if (unreadable) {
        reportGap(QStringLiteral("protection:unknown"), quality);
        return Match::Unknown;
    }
    if (everything) {
        return exceptionVerdict(*this, source);
    }
    if (eachColor) {
        if (!source.colorsKnown) {
            reportGap(QStringLiteral("protection:unknown"), quality);
            return Match::Unknown;
        }
        return source.colors.isEmpty() ? Match::No : exceptionVerdict(*this, source);
    }
    if (!selector.isSupported()) {
        reportGap(QStringLiteral("protection:unknown"), quality);
        return Match::Unknown;
    }
    const Match base = selector.matches(source);
    return base == Match::Yes ? exceptionVerdict(*this, source) : base;
}

QList<ProtectionSpec> ProtectionSpec::allIn(const QStringList &keywords)
{
    QList<ProtectionSpec> out;
    for (const QString &keyword : keywords) {
        if (!keyword.startsWith(QLatin1String("Protection"))) {
            continue;
        }
        ProtectionSpec spec = parse(keyword);
        if (!spec.present) {
            spec.present = true;
            spec.unreadable = true;
            spec.quality = keyword.trimmed();
        }
        out.append(spec);
    }
    return out;
}

bool ProtectionSpec::anyIn(const QStringList &keywords)
{
    return !allIn(keywords).isEmpty();
}

} // namespace rules
