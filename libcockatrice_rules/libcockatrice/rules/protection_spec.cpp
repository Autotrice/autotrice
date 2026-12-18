#include "protection_spec.h"

#include "gap_report.h"

namespace rules
{

namespace
{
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
            const ValidSelector selector = ValidSelector::parse(exception);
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
    if (text.startsWith(QLatin1String("Protection from "), Qt::CaseInsensitive)) {
        const QString rest = text.mid(QStringLiteral("Protection from ").size()).trimmed();
        // `Protection from red.Doesn't remove ...`: text after the period describes the effect, not the quality.
        const qsizetype dot = rest.indexOf(QLatin1Char('.'));
        quality = dot >= 0 ? rest.left(dot).trimmed() : rest;
        const QString lower = quality.toLower();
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
        if (!colors.contains(lower)) {
            return spec; // "Protection from black and from red" and the like: left to the players
        }
        spec.selector = ValidSelector::parse(QStringLiteral("Card.%1").arg(lower.at(0).toUpper() + lower.mid(1)));
    } else if (text.startsWith(QLatin1String("Protection:"))) {
        const QStringList parts = text.split(QLatin1Char(':'));
        quality = parts.value(1).trimmed();
        if (quality.isEmpty()) {
            return spec;
        }
        spec.selector = ValidSelector::parse(quality);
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
