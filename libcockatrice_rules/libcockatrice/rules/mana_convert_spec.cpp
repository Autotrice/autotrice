// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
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

    static const QSet<QString> allowed = {"ManaConversion", "ValidPlayer", "ValidCard",   "ValidSA",
                                          "EffectZone",     "Secondary",   "AffectedZone"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!isIgnoredParam(key) && !allowed.contains(key)) {
            result.reasons.append(QStringLiteral("param.") + key);
        }
    }

    // AffectedZone$ is the zone the remembered spell is cast from: only the exile zone's `Spell.MayPlaySource` is read
    // (covers() answers it through `rememberedChecked`); any other zone stays manual.
    if (ability.has(QStringLiteral("AffectedZone"))) {
        const QString affectedZone = ability.param(QStringLiteral("AffectedZone")).trimmed();
        if (affectedZone != QLatin1String("Exile")) {
            result.reasons.append(QStringLiteral("affected-zone.") + affectedZone);
        }
    }

    const QString conversion = ability.param(QStringLiteral("ManaConversion")).trimmed();
    result.restricts = conversion.contains(QLatin1String("<-"));
    if (const std::optional<ManaConversion> parsed = ManaConversion::parse(conversion)) {
        result.conversion = *parsed;
    } else {
        result.reasons.append(QStringLiteral("conversion.") + conversion);
    }

    // EffectZone$ is where the line is hosted. The battlefield is the usual place; a conspiracy in the command
    // zone works from there too (the server's mana-conversion walk reads command-zone statics).
    const QString zone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Command")) {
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
            } else if (word.trimmed() == QLatin1String("Spell.MayPlaySource")) {
                // The spell is cast through a play permission; only the cards an Effect remembers have one here (the
                // server answers it from the Effect's remembered set: see `remembered`).
                result.spells = true;
                result.mayPlaySource = true;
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
        // The selector reader knows YouOwn but not YouDontOwn (Nathan Drake): take it out and judge it in covers(),
        // where the facts that know an owner are at hand.
        if (selector.contains(QLatin1String("YouDontOwn"))) {
            result.notOwned = true;
            static const QRegularExpression strip[] = {QRegularExpression(QStringLiteral("\\+YouDontOwn\\b")),
                                                       QRegularExpression(QStringLiteral("YouDontOwn\\+")),
                                                       QRegularExpression(QStringLiteral("\\.YouDontOwn\\b")),
                                                       QRegularExpression(QStringLiteral("\\bYouDontOwn\\b"))};
            for (const QRegularExpression &re : strip) {
                selector.remove(re);
            }
            if (selector.trimmed().isEmpty()) {
                selector = QStringLiteral("Card");
            }
        }
        if (!result.spells) {
            // An ability's source only counts on the battlefield here (covers()), so the word says nothing more.
            static const QRegularExpression onBattlefield(QStringLiteral("\\+inZoneBattlefield\\b"));
            selector.remove(onBattlefield);
        }
        // `Card.IsRemembered`: the spell must be one the hosting Effect remembers. The selector reader can't read the
        // word, so it is taken out and judged by the server against the Effect's remembered cards.
        static const QRegularExpression rememberedWord(QStringLiteral("[.+]IsRemembered\\b"));
        if (selector.contains(rememberedWord)) {
            result.remembered = true;
            // `Card.IsRemembered+Trait` is `Card.Trait`: the first trait follows a dot, the rest a plus.
            static const QRegularExpression leadingWord(QStringLiteral("\\.IsRemembered\\+"));
            selector.replace(leadingWord, QStringLiteral("."));
            selector.remove(rememberedWord);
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
    // A line about the cards an Effect remembers can't be answered from a permanent's own static: no set to read.
    if ((remembered || mayPlaySource) && !purpose.rememberedChecked) {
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
    Match answer = hasSelector ? affected.matches(purpose.facts) : Match::Yes;
    if (notOwned) {
        // Only answered where the caller knows the owner (a card in a hand, graveyard or exile): on a battlefield
        // the owner is not tracked, so it stays Unknown rather than guessing.
        const Match owned = !purpose.facts.ownerKnown ? Match::Unknown : purpose.facts.youOwn ? Match::No : Match::Yes;
        answer = answer == Match::No || owned == Match::No             ? Match::No
                 : answer == Match::Unknown || owned == Match::Unknown ? Match::Unknown
                                                                       : Match::Yes;
    }
    return answer;
}

} // namespace rules
