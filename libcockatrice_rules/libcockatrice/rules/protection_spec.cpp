// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "protection_spec.h"

#include "gap_report.h"
#include "player_spec.h"

#include <algorithm>

namespace rules
{

namespace
{
/// A Forge quality that names a defined set ("protection from each mana value among artifacts you control"), not a
/// card type. Read as a bare word it would be a type test (`isTypeWord` accepts any capitalised word), answering No
/// with certainty for a source with known types; ProtectionSpec has no reader for it here, so it stays unreadable and
/// matches() answers Unknown.
bool isUnreadDefinedQuality(const QString &quality)
{
    static const QSet<QString> words = {QStringLiteral("EachCMCAmongDefined"), QStringLiteral("NotCommanderColorID")};
    return words.contains(quality);
}

/// PROTECTION-PLAYER: Forge names the controller of the source in a quality (`Protection:Player.Opponent`,
/// `Protection:Player.PlayerUID_ChosenPlayerUID`) and in an exception (`...:Aura.ControlledBy
/// Player.PlayerUID_HostCardControllerUID`). The matcher reads the same player as a `ControlledBy` property, and the
/// host's controller as the enchanted controller the facts carry, so the line is read instead of left unknown.
QString qualitySelectorText(const QString &quality)
{
    if (quality == QLatin1String("ChosenName")) {
        // Runed Halo: the name the source stored is what the matcher reads as `NamedCard`.
        return QStringLiteral("Card.NamedCard");
    }
    if (PlayerSpec::parse(quality).isOpponentsOnly() || quality == QLatin1String("Player.PlayerUID_ChosenPlayerUID")) {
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
            if (exception.isEmpty()) {
                continue;
            }
            if (exception == QLatin1String("SBA")) {
                spec.exceptionsAttachedOnly = true; // a marker, not a selector
                continue;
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
        if (rest == QLatin1String("cardColors") || rest == QLatin1String("colorsYouCtrl")) {
            spec.present = true;
            spec.dynamic = rest == QLatin1String("cardColors") ? Dynamic::OwnColors : Dynamic::YouCtrlColors;
            spec.quality = quality;
            return spec;
        }
        if (rest == QLatin1String("NotCommanderColorID")) {
            spec.present = true;
            spec.dynamic = Dynamic::NotCommanderIdentity;
            spec.quality = quality;
            return spec;
        }
        static const QStringList colors = {QStringLiteral("white"), QStringLiteral("blue"), QStringLiteral("black"),
                                           QStringLiteral("red"), QStringLiteral("green")};
        if (colors.contains(lower)) {
            spec.selector = ValidSelector::parse(QStringLiteral("Card.%1").arg(lower.at(0).toUpper() + lower.mid(1)));
        } else if (lower == QLatin1String("chosenname")) {
            // The name the source stored is what the matcher reads as `NamedCard`.
            spec.selector = ValidSelector::parse(QStringLiteral("Card.NamedCard"));
        } else {
            // Anything else is a quality with no reader here (a defined set, a board-wide colour list, a plain type
            // word): do not read it as a bare type test, which would answer No with certainty. `Protection from
            // red.Doesn't remove ...` still names its colour before the period that starts the description.
            const qsizetype dot = rest.indexOf(QLatin1Char('.'));
            const QString before = dot > 0 ? rest.left(dot).trimmed() : QString();
            const QString beforeLower = before.toLower();
            if (!colors.contains(beforeLower)) {
                // Unreadable: allIn keeps the line so matches() answers Unknown and the players resolve it.
                return spec;
            }
            quality = before;
            spec.selector =
                ValidSelector::parse(QStringLiteral("Card.%1").arg(beforeLower.at(0).toUpper() + beforeLower.mid(1)));
        }
        if (!spec.selector.isSupported()) {
            return spec;
        }
    } else if (text.startsWith(QLatin1String("Protection:"))) {
        const QStringList parts = text.split(QLatin1Char(':'));
        quality = parts.value(1).trimmed();
        if (quality.isEmpty() || isUnreadDefinedQuality(quality)) {
            return spec;
        }
        if (quality == QLatin1String("Card.ColorsYouCtrl")) {
            spec.present = true;
            spec.dynamic = Dynamic::YouCtrlColors;
            spec.quality = quality;
            readExceptions(parts, spec);
            return spec;
        }
        static const QString playerPrefix = QStringLiteral("Player.PlayerUID_");
        bool isId = false;
        const int id = quality.startsWith(playerPrefix) ? quality.mid(playerPrefix.size()).toInt(&isId) : -1;
        if (isId && id >= 0) {
            // The player a grantor chose (playerProtectionKeyword): everything that player controls.
            spec.present = true;
            spec.playerId = id;
            spec.quality = quality;
            readExceptions(parts, spec);
            return spec;
        }
        // X/Y and named SVar tests (Card.cmcNEChosenNumber) and the Spell base (Protection:Spell) are read; a stat
        // test against a value the board doesn't supply still answers Unknown when matched.
        spec.selector =
            ValidSelector::parse(qualitySelectorText(quality), {.allowX = true, .allowY = true, .allowNamedVar = true});
        readExceptions(parts, spec);
    } else {
        return spec;
    }
    spec.present = true;
    spec.quality = quality;
    return spec;
}

Match ProtectionSpec::matches(const CardFacts &source, const ProtectionHolder *holder) const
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
    if (dynamic != Dynamic::None) {
        if (dynamic == Dynamic::NotCommanderIdentity) {
            if (!holder || !holder->commanderColorsKnown || !source.colorsKnown) {
                reportGap(QStringLiteral("protection:unknown"), quality);
                return Match::Unknown;
            }
            if (holder->noCommander) {
                return Match::No;
            }
            const bool outside =
                std::any_of(source.colors.cbegin(), source.colors.cend(),
                            [holder](const QString &color) { return !holder->commanderColors.contains(color); });
            return outside ? exceptionVerdict(*this, source) : Match::No;
        }
        const bool own = dynamic == Dynamic::OwnColors;
        const bool known = holder && (own ? holder->colorsKnown : holder->youColorsKnown) && source.colorsKnown;
        if (!known) {
            reportGap(QStringLiteral("protection:unknown"), quality);
            return Match::Unknown;
        }
        const QStringList &held = own ? holder->colors : holder->youColors;
        const bool shares = std::any_of(source.colors.cbegin(), source.colors.cend(),
                                        [&held](const QString &color) { return held.contains(color); });
        return shares ? exceptionVerdict(*this, source) : Match::No;
    }
    if (eachColor) {
        if (!source.colorsKnown) {
            reportGap(QStringLiteral("protection:unknown"), quality);
            return Match::Unknown;
        }
        return source.colors.isEmpty() ? Match::No : exceptionVerdict(*this, source);
    }
    if (playerId >= 0) {
        if (source.controllerId < 0) {
            reportGap(QStringLiteral("protection:unknown"), quality);
            return Match::Unknown;
        }
        return source.controllerId == playerId ? exceptionVerdict(*this, source) : Match::No;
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
