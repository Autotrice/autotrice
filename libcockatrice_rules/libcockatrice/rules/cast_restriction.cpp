// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "cast_restriction.h"

#include "keyword_grant.h"
#include "script_support.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{
QStringList zoneWords(const QString &text)
{
    QStringList out;
    for (const QString &part : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        out.append(part.trimmed().toLower());
    }
    return out;
}
} // namespace

CastRestrictionStatic CastRestrictionStatic::parse(const ScriptAbility &ability)
{
    return parseImpl(ability, false);
}

CastRestrictionStatic CastRestrictionStatic::parseImpl(const ScriptAbility &ability, bool forEffect)
{
    CastRestrictionStatic out;
    const QStringList modes = ability.api.split(QLatin1Char(','), Qt::SkipEmptyParts);
    const bool combined = modes.size() > 1;
    // A `Continuous`-led line hosts one static per mode; the Continuous part's Affected$ keys
    // belong to it, not to this reader.
    const bool hosted = combined && modes.contains(QLatin1String("Continuous"));
    // The CantPlayLand part of the same line reads Player$ itself.
    const bool landPart = combined && modes.contains(QLatin1String("CantPlayLand"));
    if (combined) {
        // `...CantBeCast` and `...CantBeActivated` are read; the combat part belongs to CombatRestriction.
        if (modes.contains(QLatin1String("CantBeCast"))) {
            out.kind = CantBeCast;
        } else if (modes.contains(QLatin1String("CantBeActivated"))) {
            out.kind = CantBeActivated;
        } else {
            return out;
        }
    } else if (ability.api == QLatin1String("CantBeCast")) {
        out.kind = CantBeCast;
    } else if (ability.api == QLatin1String("CantBeActivated")) {
        out.kind = CantBeActivated;
    } else if (ability.api == QLatin1String("CastWithFlash")) {
        out.kind = CastWithFlash;
    } else if (ability.api == QLatin1String("NumLoyaltyAct")) {
        out.kind = NumLoyaltyAct;
    } else if (ability.api == QLatin1String("ActivateAbilityAsIfHaste")) {
        out.kind = ActivateAsIfHaste;
    } else {
        return out;
    }

    static const QSet<QString> plain = {"Description", "Secondary",     "EffectZone",       "ValidCard", "ValidSA",
                                        "Caster",      "Activator",     "NumLimitEachTurn", "Origin",    "AffectedZone",
                                        "Mode",        "Phases",        "OnlySorcerySpeed", "Twice",     "Additional",
                                        "cmcGT",       "OnlySourceAbs", "PlayerTurn"};
    static const QSet<QString> conditionKeys = {"Condition", "CheckSVar",      "SVarCompare",
                                                "IsPresent", "PresentCompare", "PresentZone"};
    if (hosted && (ability.has(QStringLiteral("Affected")) || ability.has(QStringLiteral("AffectedDefined")))) {
        continuousAffectedSelector(ability, out.reasons); // the Continuous part's affected set must be nameable
    }
    for (const auto &[key, value] : ability.params) {
        if (!plain.contains(key) && !conditionKeys.contains(key)) {
            if (hosted && (key == QLatin1String("Affected") || key == QLatin1String("AffectedDefined"))) {
                continue; // judged above
            }
            if (landPart && key == QLatin1String("Player")) {
                continue; // the CantPlayLand part's player
            }
            if (hosted && key == QLatin1String("IgnoreEffectCost")) {
                // The payment to ignore the static is not offered, so the lock is left to the players.
                out.reasons.append(QStringLiteral("param:Continuous.IgnoreEffectCost"));
                continue;
            }
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }

    // The zones the static is active in, read by the one shared helper. A flash grant from an emblem or
    // effect in the command zone is read; `All` (every zone) is kept as a flag.
    QSet<QString> activeZones = {QStringLiteral("Battlefield")};
    if (out.kind == CastWithFlash || out.kind == CantBeCast) {
        activeZones.insert(QStringLiteral("Command"));
    }
    bool commandZone = false;
    // `EffectZone$ Stack` on a cast or activation restriction is active while the card is on the stack.
    if (out.kind == CantBeCast || out.kind == CantBeActivated) {
        const QStringList zoneWords =
            ability.param(QStringLiteral("EffectZone")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (const QString &zone : zoneWords) {
            if (zone.trimmed().compare(QLatin1String("Stack"), Qt::CaseInsensitive) == 0) {
                out.stackZone = true;
                activeZones.insert(QStringLiteral("Stack"));
            }
        }
    }
    // A `Card.Self` CantBeCast on a list of off-battlefield zones (Haakon: `EffectZone$ Graveyard,Hand,Library,Command,
    // Stack`) restricts the card itself wherever it is cast from, so it reads as the every-zone self static.
    bool selfZoneList = false;
    if (out.kind == CantBeCast && ability.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self") &&
        ability.has(QStringLiteral("EffectZone"))) {
        static const QSet<QString> offBattlefield = {"graveyard", "hand", "library", "stack", "command", "exile"};
        const QStringList zones =
            ability.param(QStringLiteral("EffectZone")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        selfZoneList = !zones.isEmpty();
        for (const QString &zone : zones) {
            selfZoneList = selfZoneList && offBattlefield.contains(zone.trimmed().toLower());
        }
    }
    if (selfZoneList) {
        out.everyZone = true;
    } else {
        staticZoneOk(ability, activeZones, out.reasons, QStringLiteral("EffectZone"), &out.everyZone, &commandZone);
    }
    out.commandZone = out.commandZone || commandZone;

    if (ability.has(QStringLiteral("ValidCard"))) {
        QString validCard = ability.param(QStringLiteral("ValidCard"));
        // `Card.!wasCastFromTheirHand` (CantBeCast, one clause): the spell is refused unless it came from the caster's
        // hand. The cast origin is known when the cast is checked, so the term is read here and left out of the
        // selector.
        static const QString notFromHand = QStringLiteral("!wasCastFromTheirHand");
        if (out.kind == CantBeCast && !validCard.contains(QLatin1Char(',')) && validCard.contains(notFromHand)) {
            validCard.replace(QLatin1Char('.') + notFromHand + QLatin1Char('+'), QStringLiteral("."));
            validCard.remove(QLatin1Char('.') + notFromHand);
            validCard.remove(QLatin1Char('+') + notFromHand);
            out.notFromCasterHand = true;
        }
        // NumLoyaltyAct `Card.EffectSource` (Comet, Kaito): the card the hosting Effect came from. The plain
        // selector is matched against it and the server compares the result with the line's source. `!EffectSource`
        // is the negation, which nothing would enforce.
        if (out.kind == NumLoyaltyAct) {
            static const QRegularExpression effectSource(QStringLiteral("(^|[.+])(!?)EffectSource\\b"));
            const QRegularExpressionMatch match = effectSource.match(validCard);
            if (match.hasMatch() && match.captured(2).isEmpty()) {
                out.effectSource = true;
                validCard.remove(match.capturedStart(), match.capturedLength());
                if (validCard.isEmpty()) {
                    validCard = QStringLiteral("Card");
                } else if (validCard.startsWith(QLatin1Char('.')) || validCard.startsWith(QLatin1Char('+'))) {
                    validCard = QStringLiteral("Card") + validCard;
                }
            } else if (match.hasMatch()) {
                out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidCard")));
            }
        }
        out.card = ValidSelector::parse(validCard);
        out.hasCard = true;
        for (const QString &why : out.card.unsupported) {
            out.reasons.append(QStringLiteral("selector:") + why);
        }
    }

    if (out.kind == ActivateAsIfHaste) {
        // Only `ValidCard$` (+ `Description$`/`Mode$`) is read: the server asks whether the activating creature
        // matches. Anything that narrows the static another way (ValidSA, Caster, zones, conditions) is not enforced.
        static const QStringList unread = {"ValidSA",   "Caster",      "Activator",      "AffectedZone", "EffectZone",
                                           "Origin",    "Phases",      "PlayerTurn",     "Condition",    "CheckSVar",
                                           "IsPresent", "SVarCompare", "PresentCompare", "PresentZone"};
        for (const QString &key : unread) {
            if (ability.has(key)) {
                out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        }
        if (!out.hasCard) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidCard")));
        }
    }
    if (out.kind == NumLoyaltyAct) {
        // `Twice$ True` or `Additional$ N` (N >= 1), not both. Planeswalker-only: it needs a ValidCard$ to say whose.
        if (ability.has(QStringLiteral("Twice"))) {
            out.loyaltyTwice = ability.param(QStringLiteral("Twice")).trimmed() == QLatin1String("True");
            if (!out.loyaltyTwice) {
                out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Twice")));
            }
        }
        if (ability.has(QStringLiteral("Additional"))) {
            bool ok = false;
            out.loyaltyAdditional = ability.param(QStringLiteral("Additional")).trimmed().toInt(&ok);
            if (!ok || out.loyaltyAdditional < 1) {
                out.loyaltyAdditional = 0;
                out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Additional")));
            }
        }
        if (out.loyaltyTwice == (out.loyaltyAdditional > 0)) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Twice|Additional")));
        }
        if (ability.has(QStringLiteral("OnlySourceAbs"))) {
            // The extra activations are the source's alone. Only the explicit True is read.
            out.onlySourceAbs = ability.param(QStringLiteral("OnlySourceAbs")).trimmed() == QLatin1String("True");
            if (!out.onlySourceAbs) {
                out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:OnlySourceAbs")));
            }
        }
        if (!out.hasCard) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidCard")));
        }
    } else if (ability.has(QStringLiteral("Twice")) || ability.has(QStringLiteral("Additional"))) {
        out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Twice|Additional")));
    }
    if (ability.has(QStringLiteral("cmcGT"))) {
        const QString cmc = ability.param(QStringLiteral("cmcGT")).trimmed();
        bool ok = false;
        const int fixed = cmc.toInt(&ok);
        if (out.kind != CantBeCast) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:cmcGT")));
        } else if (cmc == QLatin1String("Land")) {
            out.cmcGreater = CmcGreater::CasterLands;
        } else if (ok && fixed >= 0) {
            out.cmcGreater = CmcGreater::Fixed;
            out.cmcFixed = fixed;
        } else {
            out.reasons.append(attributedParamReason(
                ability.api, QStringLiteral("param:cmcGT"))); // `Turns` and other counts stay manual
        }
    }

    const QString playerKey = out.kind == CantBeActivated ? QStringLiteral("Activator") : QStringLiteral("Caster");
    if (ability.has(playerKey)) {
        // Caster$ may carry player words: `Player.Opponent`, `Player.Other`, `Player.You` and `.Active` / `.!Active`.
        // Anything else after a dot (EnchantedBy, attackedWith..., withMoreX) is unreadable.
        const QStringList pieces = ability.param(playerKey).trimmed().split(QLatin1Char('.'));
        {
            out.who = ValidSelector::parsePlayerWord(pieces.first());
            for (int i = 1; i < pieces.size() && out.who != ValidSelector::PlayerWord::None; ++i) {
                const QString &word = pieces[i];
                if (out.casterSuffix != CasterSuffix::None) {
                    // One source-relative suffix only: a further property would not be enforced.
                    out.who = ValidSelector::PlayerWord::None;
                } else if (word == QLatin1String("Active") && out.activeFilter == ActiveFilter::Any) {
                    out.activeFilter = ActiveFilter::Active;
                } else if (word == QLatin1String("!Active") && out.activeFilter == ActiveFilter::Any) {
                    out.activeFilter = ActiveFilter::NotActive;
                } else if (i == 1 && out.who == ValidSelector::PlayerWord::Player &&
                           word == QLatin1String("Opponent")) {
                    out.who = ValidSelector::PlayerWord::Opponent;
                } else if (i == 1 && out.who == ValidSelector::PlayerWord::Player && word == QLatin1String("Other")) {
                    out.who = ValidSelector::PlayerWord::Opponent;
                } else if (i == 1 && out.who == ValidSelector::PlayerWord::Player && word == QLatin1String("You")) {
                    out.who = ValidSelector::PlayerWord::You;
                } else if (i == 1 && (out.kind == CantBeCast || out.kind == CantBeActivated) &&
                           out.who == ValidSelector::PlayerWord::Player && word == QLatin1String("IsRemembered")) {
                    // Only an Effect that remembered players can read this; a printed static has none, so the reason
                    // stays until the Effect reader (effectOnlyReasons) takes it off.
                    out.rememberedCaster = true;
                } else if (i == 1 && out.kind == CantBeCast && out.who == ValidSelector::PlayerWord::Opponent &&
                           word == QLatin1String("withMoreCreaturesThanYou")) {
                    out.qualifier = CasterQualifier::MoreCreatures;
                } else if (i == 1 && out.kind == CantBeCast && out.who == ValidSelector::PlayerWord::Opponent &&
                           word == QLatin1String("withMoreArtifactsThanYou")) {
                    out.qualifier = CasterQualifier::MoreArtifacts;
                } else if (i == 1 && out.kind == CantBeCast && out.who == ValidSelector::PlayerWord::Opponent &&
                           word == QLatin1String("withMoreEnchantmentsThanYou")) {
                    out.qualifier = CasterQualifier::MoreEnchantments;
                } else if (i == 1 && out.kind == CantBeCast &&
                           (out.who == ValidSelector::PlayerWord::Opponent ||
                            out.who == ValidSelector::PlayerWord::You) &&
                           word == QLatin1String("attackedWithCreaturesThisTurn")) {
                    out.casterAttackedThisTurn = true;
                } else if (i == 1 && out.kind == CantBeCast && out.who == ValidSelector::PlayerWord::Player &&
                           word == QLatin1String("withMostPermanentInPlay")) {
                    out.casterMostPermanents = true;
                } else if (i == 1 && (out.kind == CantBeCast || out.kind == CantBeActivated) &&
                           out.who == ValidSelector::PlayerWord::Player && word == QLatin1String("EnchantedBy")) {
                    out.casterSuffix = CasterSuffix::EnchantedBy;
                } else if (i == 1 && out.kind == CantBeCast && out.who == ValidSelector::PlayerWord::Player &&
                           word == QLatin1String("EnchantedController")) {
                    out.casterSuffix = CasterSuffix::EnchantedController;
                } else if (i == 1 && out.kind == CantBeCast && out.who == ValidSelector::PlayerWord::Player &&
                           word == QLatin1String("attackedBySourceThisCombat")) {
                    out.casterSuffix = CasterSuffix::AttackedBySourceThisCombat;
                } else {
                    out.who = ValidSelector::PlayerWord::None;
                }
            }
        }
        if (out.who == ValidSelector::PlayerWord::None) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + playerKey));
        } else if (out.rememberedCaster && !forEffect) {
            out.reasons.append(QStringLiteral("param:Caster.IsRemembered"));
        }
    }

    if (ability.has(QStringLiteral("ValidSA"))) {
        const QString sa = ability.param(QStringLiteral("ValidSA")).trimmed();
        if (sa == QLatin1String("Spell")) {
            out.sa = SaKind::Spell;
        } else if (sa == QLatin1String("Activated")) {
            out.sa = SaKind::Activated;
        } else if (sa == QLatin1String("Activated.!ManaAbility")) {
            out.sa = SaKind::ActivatedNoMana;
        } else if (sa == QLatin1String("Activated.Loyalty")) {
            out.sa = SaKind::Loyalty;
        } else if (sa == QLatin1String("Activated.hasTapCost") && out.kind == CantBeActivated) {
            out.sa = SaKind::ActivatedTapCost;
        } else if (sa == QLatin1String("Activated.Equip") && out.kind == CastWithFlash) {
            // Leonin Shikari: equip abilities at instant speed. The server asks activationHasFlash when an equip is
            // activated, exactly as it does for loyalty abilities.
            out.sa = SaKind::Equip;
        } else {
            // The shared spell/ability selector: a CastWithFlash naming spell properties is judged when the
            // spell is cast, and a CantBeActivated naming activated-ability kinds the activation check reads is
            // judged when the ability is activated (CastRestrictionStatic::saSelector). The other kinds keep
            // their own server check, which the enum above is, so a form it does not name stays a reason.
            SpellAbilitySelector selector = SpellAbilitySelector::parse(sa);
            static const QSet<QString> activationKinds = {"ManaAbility", "Loyalty", "hasTapCost", "PowerUp", "Cycling"};
            bool withinActivationKinds = true;
            for (const QString &kind : selector.namedActivatedKinds()) {
                withinActivationKinds = withinActivationKinds && activationKinds.contains(kind);
            }
            const bool activationReadable =
                selector.isSupported() && selector.namesActivated() && !selector.namesSpell() && withinActivationKinds;
            if (out.kind == CastWithFlash && selector.isSupported() && selector.namesSpell() &&
                !selector.namesActivated()) {
                out.saSelector = selector;
            } else if (out.kind == CantBeActivated && activationReadable) {
                out.saSelector = selector;
            } else {
                out.reasons.append(QStringLiteral("valid_sa:") + sa);
            }
        }
    }

    if (ability.has(QStringLiteral("NumLimitEachTurn"))) {
        bool ok = false;
        out.numLimit = ability.param(QStringLiteral("NumLimitEachTurn")).trimmed().toInt(&ok);
        // ValidCard$ may be a selector (`Card.nonCreature`): only the caster's earlier matching spells count.
        if (!ok || out.numLimit < 1 || out.kind != CantBeCast) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:NumLimitEachTurn")));
        }
    }
    if (ability.has(QStringLiteral("Phases"))) {
        // Only the whole-combat window is read: a spell cast, or (not in a combined mode line) an ability activated,
        // during combat.
        if (out.kind == CastWithFlash &&
            ability.param(QStringLiteral("Phases")).trimmed() == QLatin1String("End of Turn")) {
            out.flashPhase = 10; // checked with the spell's timing; loyalty and equip flash reads stay below
        } else if ((out.kind == CantBeCast || (out.kind == CantBeActivated && !combined)) &&
                   ability.param(QStringLiteral("Phases")).trimmed() == QLatin1String("BeginCombat->EndCombat")) {
            out.combatOnly = true;
        } else {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Phases")));
        }
    }
    if (ability.has(QStringLiteral("PlayerTurn"))) {
        const QString turn = ability.param(QStringLiteral("PlayerTurn")).trimmed();
        if (out.kind == CastWithFlash && turn == QLatin1String("Opponent")) {
            out.turnOwner = CastRestrictionStatic::TurnOwner::Opponent;
        } else if (out.kind == CastWithFlash && turn == QLatin1String("You")) {
            out.turnOwner = CastRestrictionStatic::TurnOwner::You;
        } else {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:PlayerTurn")));
        }
    }
    if ((out.flashPhase >= 0 || out.turnOwner != CastRestrictionStatic::TurnOwner::Any) && out.sa != SaKind::Spell &&
        out.sa != SaKind::Any) {
        // Only the spell-timing check reads the phase and turn; loyalty and equip flash would ignore them.
        out.reasons.append(QStringLiteral("flash:phase-turn"));
    }
    if (ability.has(QStringLiteral("OnlySorcerySpeed"))) {
        if (out.kind == CantBeCast &&
            ability.param(QStringLiteral("OnlySorcerySpeed")).trimmed() == QLatin1String("True")) {
            out.sorcerySpeedOnly = true;
        } else {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:OnlySorcerySpeed")));
        }
    }
    if (ability.has(QStringLiteral("Origin"))) {
        out.origins = zoneWords(ability.param(QStringLiteral("Origin")));
        static const QSet<QString> known = {"hand", "graveyard", "library", "exile", "command"};
        for (const QString &zone : out.origins) {
            if (!known.contains(zone)) {
                out.reasons.append(QStringLiteral("origin:") + zone);
            }
        }
        if (out.kind != CantBeCast) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Origin")));
        }
    }
    // Overwhelming Splendor: a CantBeActivated with Activator$ and no ValidCard$ (and no explicit AffectedZone$)
    // applies in every zone.
    const bool allZones = out.kind == CantBeActivated && !ability.has(QStringLiteral("ValidCard")) &&
                          (ability.has(QStringLiteral("Activator")) ||
                           ability.param(QStringLiteral("ValidSA")).contains(QLatin1String("Cycling")));
    if (!ability.has(QStringLiteral("AffectedZone"))) {
        out.affectedZones =
            allZones ? QStringList{"battlefield", "hand", "graveyard", "exile"} : QStringList{"battlefield"};
    } else {
        out.affectedZones = zoneWords(ability.param(QStringLiteral("AffectedZone")));
    }
    static const QSet<QString> activationZones = {"battlefield", "hand", "graveyard", "exile"};
    for (const QString &zone : out.affectedZones) {
        if (!activationZones.contains(zone)) {
            out.reasons.append(QStringLiteral("affected_zone:") + zone);
        }
    }

    // Spell-timing flash (ValidSA$ Spell, or none) is read by castTimingRefusal; only ValidSA$ forms for
    // other kinds of ability (Activated, ActivatedNoMana) stay manual.
    if (out.kind == CastWithFlash && out.sa != SaKind::Equip && out.sa != SaKind::Loyalty && out.sa != SaKind::Spell &&
        out.sa != SaKind::Any) {
        out.reasons.append(QStringLiteral("flash:spell-timing"));
    }
    if (out.kind == CantBeCast && out.sa != SaKind::Any && out.sa != SaKind::Spell) {
        out.reasons.append(QStringLiteral("valid_sa:CantBeCast"));
    }
    if (out.kind == CantBeActivated && out.sa == SaKind::Spell) {
        out.reasons.append(QStringLiteral("valid_sa:Spell"));
    }

    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

} // namespace rules
