// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "cant_target.h"

#include "player_spec.h"
#include "script_support.h"

#include <QSet>

namespace rules
{

namespace
{
ValidSelector::PlayerWord playerWord(const QString &text)
{
    // review-G1 (#4426): the player-word reader shares PlayerSpec, so every every-opponent spelling (including
    // Player.Other) reads alike and a property on the base stays None.
    const PlayerSpec spec = PlayerSpec::parse(text);
    if (spec.kind == PlayerSpec::Kind::You) {
        return ValidSelector::PlayerWord::You;
    }
    if (spec.kind == PlayerSpec::Kind::Each) {
        return ValidSelector::PlayerWord::Player;
    }
    if (spec.isOpponentsOnly()) {
        return ValidSelector::PlayerWord::Opponent;
    }
    return ValidSelector::PlayerWord::None;
}
} // namespace

CantTargetStatic CantTargetStatic::parse(const ScriptAbility &ability)
{
    CantTargetStatic out;
    if (ability.api != QLatin1String("CantTarget")) {
        return out;
    }
    out.present = true;

    static const QSet<QString> plain = {"Mode",         "Description",        "Secondary", "EffectZone",
                                        "ValidTarget",  "ValidSource",        "ValidSA",   "Activator",
                                        "AffectedZone", "SourceCanOnlyTarget"};
    static const QSet<QString> conditionKeys = {"Condition", "CheckSVar",      "SVarCompare",
                                                "IsPresent", "PresentCompare", "PresentZone"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!plain.contains(key) && !conditionKeys.contains(key)) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }
    const QString effectZone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (effectZone == QLatin1String("Stack")) {
        out.fromStack = true; // the static works while its own spell is on the stack
    } else if (effectZone != QLatin1String("Battlefield")) {
        out.reasons.append(QStringLiteral("zone:") + effectZone);
    }

    // AffectedZone$
    static const QSet<QString> knownZones = {"battlefield", "graveyard", "exile", "hand"};
    for (const QString &zone : ability.param(QStringLiteral("AffectedZone"), QStringLiteral("Battlefield"))
                                   .split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        out.zones.append(zone.trimmed().toLower());
        if (!knownZones.contains(zone.trimmed().toLower())) {
            out.reasons.append(QStringLiteral("affected_zone:") + zone.trimmed());
        }
    }

    // ValidTarget$: card selectors, with bare player words split off.
    if (ability.has(QStringLiteral("ValidTarget"))) {
        QStringList cardParts;
        QSet<int> words;
        for (const QString &part :
             ability.param(QStringLiteral("ValidTarget")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const auto word = playerWord(part);
            if (word != ValidSelector::PlayerWord::None) {
                words.insert(static_cast<int>(word));
            } else {
                cardParts.append(part.trimmed());
            }
        }
        if (!words.isEmpty()) {
            out.hasPlayer = true;
            out.players = words.size() > 1 ? ValidSelector::PlayerWord::Player
                                           : static_cast<ValidSelector::PlayerWord>(*words.begin());
        }
        if (!cardParts.isEmpty()) {
            out.card = ValidSelector::parse(cardParts.join(QLatin1Char(',')));
            out.hasCard = true;
            for (const QString &why : out.card.unsupported) {
                out.reasons.append(QStringLiteral("selector:") + why);
            }
        }
    } else {
        out.anyCard = true;
        out.hasCard = true;
    }

    if (ability.has(QStringLiteral("ValidSource"))) {
        QString text = ability.param(QStringLiteral("ValidSource")).trimmed();
        // `Spell[.Self]`: a spell source (`.Self`: this card while it is on the stack). A spell is a card here, so the
        // selector is read as `Card[.Self]`; sourceIsSpell keeps abilities from matching it.
        if (text == QLatin1String("Spell") || text.startsWith(QLatin1String("Spell."))) {
            out.sourceIsSpell = true;
            text = QStringLiteral("Card") + text.mid(5);
        }
        out.source = ValidSelector::parse(text);
        out.hasSource = true;
        for (const QString &why : out.source.unsupported) {
            out.reasons.append(QStringLiteral("source:") + why);
        }
    }

    if (ability.has(QStringLiteral("ValidSA"))) {
        out.spell = out.activated = out.triggered = false;
        for (const QString &part :
             ability.param(QStringLiteral("ValidSA")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString sa = part.trimmed();
            if (sa == QLatin1String("Spell")) {
                out.spell = true;
            } else if (sa == QLatin1String("Activated")) {
                out.activated = true;
            } else if (sa == QLatin1String("Triggered")) {
                out.triggered = true;
            } else {
                out.reasons.append(QStringLiteral("valid_sa:") + sa);
            }
        }
    }

    if (ability.has(QStringLiteral("SourceCanOnlyTarget"))) {
        // CANT-TARGET: "can't be the target of spells or abilities that can target only <sel>". The targeting
        // object's own `ValidTgts$` lines are read on the server when a target is picked.
        out.hasSourceCanOnlyTarget = true;
        out.sourceCanOnlyTarget = ValidSelector::parse(ability.param(QStringLiteral("SourceCanOnlyTarget")).trimmed());
        for (const QString &why : out.sourceCanOnlyTarget.unsupported) {
            out.reasons.append(QStringLiteral("source_only_target:") + why);
        }
    }

    if (ability.has(QStringLiteral("Activator"))) {
        out.hasActivator = true;
        out.activator = playerWord(ability.param(QStringLiteral("Activator")));
        if (out.activator == ValidSelector::PlayerWord::None) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Activator")));
            out.activator = ValidSelector::PlayerWord::Player;
        }
    }

    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

MustTargetStatic MustTargetStatic::parse(const ScriptAbility &ability)
{
    MustTargetStatic out;
    if (!ability.isValid() || ability.api != QLatin1String("MustTarget")) {
        return out;
    }
    out.present = true;
    static const QSet<QString> plain = {"Mode", "Description", "Secondary", "ValidSA", "ValidTarget", "ValidZone"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!plain.contains(key)) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }
    if (ability.param(QStringLiteral("ValidZone")).trimmed() != QLatin1String("Battlefield")) {
        out.reasons.append(QStringLiteral("valid_zone"));
    }
    if (!ability.has(QStringLiteral("ValidTarget"))) {
        out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidTarget")));
    } else {
        out.card = ValidSelector::parse(ability.param(QStringLiteral("ValidTarget")).trimmed());
        for (const QString &why : out.card.unsupported) {
            out.reasons.append(QStringLiteral("selector:") + why);
        }
    }
    for (const QString &part : ability.param(QStringLiteral("ValidSA")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString kind = part.trimmed().section(QLatin1Char('.'), 0, 0);
        const QString who =
            part.trimmed().contains(QLatin1Char('.')) ? part.trimmed().section(QLatin1Char('.'), 1) : QString();
        if (kind == QLatin1String("Spell")) {
            out.spell = true;
        } else if (kind == QLatin1String("Activated")) {
            out.activated = true;
        } else {
            out.reasons.append(QStringLiteral("valid_sa:") + part.trimmed());
            continue;
        }
        if (who.isEmpty()) {
            out.fromAny = true;
        } else if (who == QLatin1String("OppCtrl")) {
            out.fromOpp = true;
        } else if (who == QLatin1String("YouCtrl")) {
            out.fromYou = true;
        } else {
            out.reasons.append(QStringLiteral("valid_sa:") + part.trimmed());
        }
    }
    if (!out.spell && !out.activated) {
        out.reasons.append(QStringLiteral("valid_sa"));
    }
    out.reasons.removeDuplicates();
    return out;
}

IgnoreProtectionStatic IgnoreProtectionStatic::parse(const ScriptAbility &ability)
{
    IgnoreProtectionStatic out;
    const bool hexproof = ability.api == QLatin1String("IgnoreHexproof");
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") ||
        (!hexproof && ability.api != QLatin1String("IgnoreShroud"))) {
        return out;
    }
    out.present = true;
    out.hexproof = hexproof;
    static const QSet<QString> plain = {"Mode", "Description", "Secondary", "Activator", "ValidEntity"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!plain.contains(key) && !isIgnoredParam(key)) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }
    if (ability.has(QStringLiteral("Activator"))) {
        out.hasActivator = true;
        const QString who = ability.param(QStringLiteral("Activator")).trimmed();
        if (who == QLatin1String("Player.IsRemembered")) {
            out.rememberedActivator = true;
            out.activator = ValidSelector::PlayerWord::Player;
        } else {
            out.activator = playerWord(who);
            if (out.activator == ValidSelector::PlayerWord::None) {
                out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Activator")));
                out.activator = ValidSelector::PlayerWord::Player;
            }
        }
    }
    if (!ability.has(QStringLiteral("ValidEntity"))) {
        out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidEntity")));
        return out;
    }
    QStringList cardParts;
    QSet<int> words;
    for (const QString &raw :
         ability.param(QStringLiteral("ValidEntity")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString part = raw.trimmed();
        const auto word = playerWord(part);
        if (word != ValidSelector::PlayerWord::None) {
            words.insert(static_cast<int>(word));
        } else if (part == QLatin1String("Card.EffectSource") || part == QLatin1String("Creature.EffectSource") ||
                   part == QLatin1String("Permanent.EffectSource")) {
            out.effectSource = true; // alone: the card itself
        } else {
            cardParts.append(part);
        }
    }
    if (!words.isEmpty()) {
        out.hasPlayer = true;
        out.players = words.size() > 1 ? ValidSelector::PlayerWord::Player
                                       : static_cast<ValidSelector::PlayerWord>(*words.begin());
    }
    if (out.effectSource && !cardParts.isEmpty()) {
        out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidEntity")));
    }
    if (!cardParts.isEmpty()) {
        out.card = ValidSelector::parse(cardParts.join(QLatin1Char(',')));
        for (const QString &why : out.card.unsupported) {
            out.reasons.append(QStringLiteral("selector:") + why);
        }
    }
    out.hasCard = out.effectSource || !cardParts.isEmpty();
    if (!out.hasCard && !out.hasPlayer) {
        out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidEntity")));
    }
    return out;
}

PlayerKeywordStatic PlayerKeywordStatic::parse(const ScriptAbility &ability)
{
    PlayerKeywordStatic out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !ability.has(QStringLiteral("AddKeyword"))) {
        return out;
    }
    bool affectsYou = false;
    for (const QString &part : ability.param(QStringLiteral("Affected")).split(QLatin1Char(','))) {
        affectsYou = affectsYou || part.trimmed() == QLatin1String("You");
    }
    if (!affectsYou || ability.has(QStringLiteral("AffectedDefined")) || ability.has(QStringLiteral("AffectedZone"))) {
        return out;
    }
    out.present = true;
    static const QSet<QString> plain = {"Mode",       "Description", "Secondary", "Affected",
                                        "AddKeyword", "EffectZone",  "AddPower",  "AddToughness"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!plain.contains(key) && !StaticCondition::isGateKey(key) && !isIgnoredParam(key)) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }
    const QString zone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Command")) {
        out.reasons.append(QStringLiteral("zone:") + zone);
    }
    out.condition = StaticCondition::parse(ability);
    out.reasons.append(out.condition.reasons);

    for (const QString &raw : ability.param(QStringLiteral("AddKeyword")).split(QLatin1Char('&'))) {
        const QString keyword = raw.trimmed();
        if (keyword == QLatin1String("Hexproof")) {
            out.hexproof = true;
        } else if (keyword == QLatin1String("Shroud")) {
            out.shroud = true;
        } else if (keyword == QLatin1String("Protection from everything")) {
            // CR 702.16j: every source, so no selector: an emblem or an unknown source is covered too.
            out.everything = true;
        } else if (keyword.startsWith(QLatin1String("Protection:"))) {
            // `Protection:<selector>:<text>`. A quality the server can't judge gives no protection (no objection).
            QString quality = keyword.section(QLatin1Char(':'), 1, 1).trimmed();
            if (PlayerSpec::parse(quality).isOpponentsOnly()) {
                // The protected player's opponent controls the source: facts are relative to that player.
                quality = QStringLiteral("Card.OppCtrl");
            } else if (quality == QLatin1String("Player.You")) {
                quality = QStringLiteral("Card.YouCtrl");
            }
            if (quality == QLatin1String("ChosenName")) {
                // Runed Halo: the name the static's host stored, read as `NamedCard` against the host's facts.
                quality = QStringLiteral("Card.NamedCard");
            }
            if (quality == QLatin1String("ChosenType")) {
                out.chosenTypeProtection = true;
                continue;
            }
            if (quality.isEmpty() || quality.contains(QLatin1String("Chosen")) ||
                quality.startsWith(QLatin1String("Player")) || quality.contains(QLatin1String("Remembered"))) {
                continue;
            }
            const ValidSelector selector = ValidSelector::parse(quality);
            if (selector.unsupported.isEmpty()) {
                out.protections.append(selector);
            }
        }
    }
    out.reasons.removeDuplicates();
    return out;
}

QString PlayerKeywordStatic::permanentPartsOf(const QString &affected)
{
    QStringList kept;
    for (const QString &part : affected.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (part.trimmed() != QLatin1String("You")) {
            kept.append(part.trimmed());
        }
    }
    return kept.join(QLatin1Char(','));
}

LibrarySearchStatic LibrarySearchStatic::parse(const ScriptAbility &ability)
{
    LibrarySearchStatic out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous")) {
        return out;
    }
    const QString keyword = ability.param(QStringLiteral("AddKeyword")).trimmed();
    if (keyword == QLatin1String("CantSearchLibrary")) {
        out.kind = Kind::CantSearch;
    } else if (keyword == QLatin1String("LimitSearchLibrary")) {
        out.kind = Kind::TopFourOnly;
    } else if (keyword == QLatin1String("Spells and abilities you control can't cause you to search your library.")) {
        out.kind = Kind::OwnCauseCantSearch;
    } else {
        return out;
    }
    out.present = true;
    static const QSet<QString> plain = {"Mode", "Description", "Secondary", "Affected", "AddKeyword", "EffectZone"};
    for (const auto &[key, value] : ability.params) {
        if (key == QLatin1String("IgnoreEffectCost")) {
            // Only a generic mana amount can be paid by the server; sacrifice and exile costs stay manual.
            bool number = false;
            out.ignoreCost = value.trimmed().toInt(&number);
            if (number && out.ignoreCost > 0) {
                continue;
            }
            out.ignoreCost = 0;
        }
        if (!plain.contains(key) && !isIgnoredParam(key)) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }
    const QString zone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (zone != QLatin1String("Battlefield")) {
        out.reasons.append(QStringLiteral("zone:") + zone);
    }
    out.who = playerWord(ability.param(QStringLiteral("Affected")));
    if (out.who == ValidSelector::PlayerWord::None) {
        out.reasons.append(QStringLiteral("affected:") + ability.param(QStringLiteral("Affected")).trimmed());
    }
    out.reasons.removeDuplicates();
    return out;
}

PlayerUntapAdjust PlayerUntapAdjust::parse(const ScriptAbility &ability)
{
    PlayerUntapAdjust out;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !ability.param(QStringLiteral("AddKeyword")).trimmed().startsWith(QLatin1String("UntapAdjust:"))) {
        return out;
    }
    out.present = true;
    static const QSet<QString> plain = {"Mode", "Description", "Secondary", "Affected", "AddKeyword", "EffectZone"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!plain.contains(key) && !StaticCondition::isGateKey(key) && !isIgnoredParam(key)) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }
    if (ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed() !=
        QLatin1String("Battlefield")) {
        out.reasons.append(QStringLiteral("zone:") + ability.param(QStringLiteral("EffectZone")).trimmed());
    }
    out.who = playerWord(ability.param(QStringLiteral("Affected")));
    if (out.who == ValidSelector::PlayerWord::None) {
        out.reasons.append(QStringLiteral("affected:") + ability.param(QStringLiteral("Affected")).trimmed());
        out.who = ValidSelector::PlayerWord::Player;
    }
    const QStringList parts = ability.param(QStringLiteral("AddKeyword")).trimmed().split(QLatin1Char(':'));
    bool ok = false;
    out.limit = parts.size() == 3 ? parts[2].trimmed().toInt(&ok) : 0;
    if (!ok || out.limit < 0) {
        out.reasons.append(QStringLiteral("keyword:UntapAdjust"));
    } else {
        out.valid = ValidSelector::parse(parts[1].trimmed());
        for (const QString &why : out.valid.unsupported) {
            out.reasons.append(QStringLiteral("valid:") + why);
        }
    }
    out.condition = StaticCondition::parse(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

} // namespace rules
