// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "play_permission_static.h"

#include "cost.h"
#include "script_support.h"
#include "spell_ability_selector.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{

bool isFlashbackPump(const ScriptAbility &ability)
{
    if ((ability.api != QLatin1String("Pump") && ability.api != QLatin1String("PumpAll")) ||
        ability.param(QStringLiteral("PumpZone")).trimmed() != QLatin1String("Graveyard")) {
        return false;
    }
    const QString keyword = ability.param(QStringLiteral("KW")).trimmed();
    if (keyword == QLatin1String("Flashback")) {
        return true;
    }
    // FLASHBACK-GRANT: `Flashback:<plain mana>` (The Fugitive Doctor) prices the cast instead of the card's own cost,
    // the same form a continuous grant reads. A cost with anything but plain mana stays out.
    if (!keyword.startsWith(QLatin1String("Flashback:"))) {
        return false;
    }
    const ManaCost cost = ManaCost::parse(keyword.mid(10).trimmed());
    return cost.valid && !cost.noCost && !cost.isEmpty() && cost.xCount() == 0;
}

bool hasPayableManaCost(const QString &manaCost)
{
    const QString cost = manaCost.trimmed();
    return !cost.isEmpty() && cost.compare(QLatin1String("no cost"), Qt::CaseInsensitive) != 0;
}

namespace
{

/// FLASHBACK-GRANT: "each instant and sorcery card in your graveyard has flashback" (`AffectedZone$ Graveyard |
/// AddKeyword$ Flashback`). Only this exact form is taken over; anything else (another keyword beside it, a printed
/// cost, a selector or a gate that can't be read) is not present here and keeps the reasons of the keyword grants.
PlayPermissionStatic parseFlashbackStatic(const ScriptAbility &ability)
{
    static const QSet<QString> allowed = {"Affected", "AffectedZone", "AddKeyword", "EffectZone", "Secondary"};
    static const QSet<QString> gates = {"Condition",         "CheckSVar", "SVarCompare",    "CheckSecondSVar",
                                        "SecondSVarCompare", "IsPresent", "PresentCompare", "PresentZone"};
    PlayPermissionStatic result;
    const QString keyword = ability.param(QStringLiteral("AddKeyword")).trimmed();
    QString costed; // `Flashback:<plain mana>`: the granted flashback cost replaces the card's mana cost
    if (keyword.startsWith(QLatin1String("Flashback:"))) {
        costed = keyword.mid(10).trimmed();
        const ManaCost cost = ManaCost::parse(costed);
        if (!cost.valid || cost.noCost || cost.isEmpty() || cost.xCount() != 0) {
            return result;
        }
    } else if (keyword != QLatin1String("Flashback")) {
        return result;
    }
    const QString effectZone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (ability.param(QStringLiteral("AffectedZone")).trimmed() != QLatin1String("Graveyard") ||
        (effectZone != QLatin1String("Battlefield") && effectZone != QLatin1String("Graveyard"))) {
        return result;
    }
    bool gated = false;
    for (const auto &pair : ability.params) {
        gated = gated || gates.contains(pair.first);
        if (!isIgnoredParam(pair.first) && !allowed.contains(pair.first) && !gates.contains(pair.first)) {
            return result;
        }
    }
    if (gated) {
        result.condition = StaticCondition::parseParams(ability);
    }
    result.affected = ValidSelector::parse(ability.param(QStringLiteral("Affected")).trimmed());
    if (ability.param(QStringLiteral("Affected")).trimmed().isEmpty() || !result.affected.unsupported.isEmpty() ||
        !result.condition.isSupported()) {
        return PlayPermissionStatic();
    }
    result.zone = QStringLiteral("Graveyard");
    result.effectZone = effectZone;
    result.altCost = costed;
    result.exileAfter = true;
    result.flashback = true;
    result.present = true;
    return result;
}

} // namespace

bool PlayPermissionStatic::coversZone(const QString &zoneWord) const
{
    for (const QString &word : zone.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (word.trimmed() == zoneWord) {
            return true;
        }
    }
    return false;
}

PlayPermissionStatic PlayPermissionStatic::parse(const ScriptAbility &ability)
{
    PlayPermissionStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous")) {
        return result;
    }
    if (!ability.has(QStringLiteral("MayPlay"))) {
        return parseFlashbackStatic(ability);
    }
    result.present = true;
    if (ability.param(QStringLiteral("MayPlay")).trimmed() != QLatin1String("True")) {
        result.reasons.append(QStringLiteral("mayplay:value"));
    }

    // Secondary$ is Forge's "don't print this line's description" flag; it changes nothing about the permission.
    // MayPlayText$ only labels the choice.
    static const QSet<QString> allowed = {"Affected", "AffectedZone", "EffectZone",
                                          "MayPlay",  "MayPlayText",  "Secondary"};
    static const QSet<QString> condition = {
        "Condition",      "CheckSVar",        "SVarCompare", "CheckSecondSVar", "SecondSVarCompare",
        "CheckThirdSVar", "ThirdSVarCompare", "IsPresent",   "PresentCompare",  "PresentZone"};
    bool conditioned = false;
    QString afterStack; ///< ValidAfterStack$: what the spell must be once it is on the stack (lands are not spells)
    QString validSA;    ///< ValidSA$: which spell ability the permission is for
    QStringList activationZones; ///< ActivationZone$: where the host must be for the static to apply, like EffectZone$
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (isIgnoredParam(key) || allowed.contains(key)) {
            continue;
        }
        if (key == QLatin1String("MayPlayWithoutManaCost")) {
            // The price is paid by hand, as for every manual play; the permission itself is what is tracked.
            result.withoutManaCost = ability.param(key).trimmed() == QLatin1String("True");
            if (!result.withoutManaCost) {
                result.reasons.append(QStringLiteral("mayplay:without-mana-cost"));
            }
        } else if (key == QLatin1String("MayPlayPlayer")) {
            const QString who = ability.param(key).trimmed();
            if (who == QLatin1String("CardOwner")) {
                result.who = Who::CardOwner;
            } else if (who == QLatin1String("ActivePlayer") || who == QLatin1String("Player.Active")) {
                result.who = Who::ActivePlayer;
            } else if (who == QLatin1String("Player")) {
                result.who = Who::AnyPlayer; // every player may play the affected card
            } else {
                result.reasons.append(QStringLiteral("mayplay:param.MayPlayPlayer")); // Exiler and the rest stay manual
            }
        } else if (key == QLatin1String("ActivationZone")) {
            for (const QString &raw : ability.param(key).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                activationZones.append(raw.trimmed());
            }
        } else if (key == QLatin1String("Duration")) {
            // A Continuous static has no duration of its own: the effect hosting it ends it. `Permanent` and
            // `UntilHostLeavesPlay` are the two spellings that say exactly that.
            const QString duration = ability.param(key).trimmed();
            if (duration != QLatin1String("Permanent") && duration != QLatin1String("UntilHostLeavesPlay")) {
                result.reasons.append(QStringLiteral("mayplay:param.Duration"));
            }
        } else if (key == QLatin1String("CharacteristicDefining")) {
            // A CDA-like static: it works in every zone. The permission is read from the host wherever it is, so
            // the flag adds nothing here; any other value is not read.
            if (ability.param(key).trimmed() != QLatin1String("True")) {
                result.reasons.append(QStringLiteral("mayplay:param.CharacteristicDefining"));
            }
        } else if (key == QLatin1String("MayPlayLaterTurn")) {
            if (ability.param(key).trimmed() == QLatin1String("True")) {
                result.laterTurn = true;
            } else {
                result.reasons.append(QStringLiteral("mayplay:param.MayPlayLaterTurn"));
            }
        } else if (key == QLatin1String("MayPlayWithFlash")) {
            if (ability.param(key).trimmed() == QLatin1String("True")) {
                result.withFlash = true;
            } else {
                result.reasons.append(QStringLiteral("mayplay:param.MayPlayWithFlash"));
            }
        } else if (key == QLatin1String("MayPlayAltManaCost") || key == QLatin1String("MayPlayAlternativeCost")) {
            // MAYPLAY-ALT: plain mana here replaces the card's mana cost (the server parses plain mana costs with
            // ManaCost::parse); any other price (`PayLife<..>`) is still paid by hand.
            result.altCost = ability.param(key).trimmed();
        } else if (key == QLatin1String("RaiseCost")) {
            result.raiseCost = ability.param(key).trimmed();
        } else if (key == QLatin1String("MayPlayDontGrantZonePermissions")) {
            // A price-only line ("you may cast X without paying"): it grants no right to play from a zone, so it
            // adds nothing to the permission list; the price is paid by hand.
            if (ability.param(key).trimmed() == QLatin1String("True")) {
                result.costOnly = true;
            } else {
                result.reasons.append(QStringLiteral("mayplay:param.") + key);
            }
        } else if (key == QLatin1String("ReplaceGraveyard") && ability.param(key).trimmed() == QLatin1String("Exile")) {
            result.exileAfter = true; // "if that spell would be put into your graveyard, exile it instead"
        } else if (key == QLatin1String("MayPlayIgnoreType")) {
            result.ignoreType = true; // spend mana as though of any type
        } else if (key == QLatin1String("MayPlayIgnoreColor") || key == QLatin1String("MaySpendManaAsAnyColor")) {
            // spend mana as though of any color. MayPlayIgnoreColor keeps its older reading (any value turns it on);
            // MaySpendManaAsAnyColor is strict: only an explicit True turns it on, any other value stays manual.
            if (ability.param(key).trimmed() == QLatin1String("True")) {
                result.ignoreColor = true;
            } else if (key == QLatin1String("MaySpendManaAsAnyColor")) {
                result.reasons.append(QStringLiteral("mayplay:param.") + key);
            } else {
                result.ignoreColor = true;
            }
        } else if (key == QLatin1String("MayLookAt")) {
            const LookTopStatic look = LookTopStatic::parse(ability);
            if (!look.isSupported()) {
                result.reasons.append(QStringLiteral("mayplay:look-at")); // the look part stays manual
            } else if (look.show == LookTopStatic::Show::Reveal) {
                result.mayLookPublic = true;
            } else {
                result.mayLookPrivate = true;
                // Seen only by its controller: playing from the top needs a public top card, or the player's
                // own library (server_play_permissions).
                if (look.allLibraries) {
                    result.reasons.append(QStringLiteral("mayplay:look-at-private"));
                }
            }
        } else if (key == QLatin1String("ValidAfterStack")) {
            afterStack = ability.param(key).trimmed();
        } else if (key == QLatin1String("ValidSA")) {
            validSA = ability.param(key).trimmed();
        } else if (key == QLatin1String("MayPlayLimit")) {
            // LIVE-LIMIT: a per-turn count of N plays among whatever Affected$ matches: a remembered/exiled set an
            // Effect is tracking, or (on a card's own static) every card the selector matches in the zone. Either
            // way the server tracks the count itself, keyed by the host and this static line.
            bool ok = false;
            const int n = ability.param(key).trimmed().toInt(&ok);
            if (ok && n > 0) {
                result.limit = n;
            } else {
                result.reasons.append(QStringLiteral("mayplay:limit"));
            }
        } else if (condition.contains(key)) {
            conditioned = true;
        } else {
            result.reasons.append(QStringLiteral("mayplay:param.") + key);
        }
    }
    if (conditioned) {
        // A gate on the host (CheckSVar$ / IsPresent$ / a named Condition$) is read from the board by the server each
        // time the permissions are listed; a gate StaticCondition can't express keeps the old reason.
        result.condition = StaticCondition::parseParams(ability);
        if (!result.condition.isSupported()) {
            result.reasons.append(QStringLiteral("mayplay:condition"));
        }
    }

    result.zone = ability.param(QStringLiteral("AffectedZone")).trimmed();
    if (result.zone == QLatin1String("Exile,Stack")) {
        result.zone = QStringLiteral("Exile");
    }
    QStringList zoneWords = result.zone.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (QString &word : zoneWords) {
        word = word.trimmed();
    }
    // A flash grant on a price-only line has no permission to carry it (the card is cast from a zone it can already
    // be cast from, and the cast-timing check reads only listed permissions): it stays manual.
    // A hand-only line over the player's own cards grants nothing: a card in your own hand is already castable, so
    // only the price changes (paid by hand). It is judged against the selector below.
    const bool ownHand = !result.costOnly && zoneWords == QStringList{QStringLiteral("Hand")};
    // A `Graveyard,Exile` list (a card may be played from either) is read from both zones.
    const bool graveExileList =
        zoneWords.size() > 1 && std::all_of(zoneWords.cbegin(), zoneWords.cend(), [](const QString &word) {
            return word == QLatin1String("Graveyard") || word == QLatin1String("Exile");
        });
    if (!result.costOnly && !ownHand && !graveExileList) {
        if (zoneWords.isEmpty()) {
            result.reasons.append(QStringLiteral("mayplay:zone.none"));
        }
        for (const QString &word : zoneWords) {
            if (word != QLatin1String("Graveyard") && word != QLatin1String("Exile") &&
                word != QLatin1String("Library") && word != QLatin1String("Sideboard")) {
                result.reasons.append(QStringLiteral("mayplay:zone.") + word);
            }
        }
    }
    // A flash grant on a price-only line has no listed permission to carry it. The server reads it straight from the
    // line instead (castFlashThroughPriceOnlyStatic, beside the CastWithFlash providers). Only a hand-only line over
    // cards that may be another player's (no MayPlayDontGrantZonePermissions$, so not price-only) still has nothing
    // to carry it.
    if (result.withFlash && !result.costOnly && zoneWords == QStringList{QStringLiteral("Hand")}) {
        result.reasons.append(QStringLiteral("mayplay:flash-cost-only"));
    }
    result.effectZone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    for (const QString &word : result.effectZone.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString effectZone = word.trimmed();
        if (effectZone != QLatin1String("Battlefield") && effectZone != QLatin1String("Graveyard") &&
            effectZone != QLatin1String("Exile") && effectZone != QLatin1String("All")) {
            result.reasons.append(QStringLiteral("mayplay:effect-zone.") + effectZone);
        }
    }
    // ActivationZone$ on a static repeats EffectZone$ ("this works from your graveyard"): every zone it names must be
    // one the host is already read in. A zone the server has no place for keeps the reason.
    for (const QString &zone : activationZones) {
        bool covered = false;
        for (const QString &word : result.effectZone.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            covered = covered || word.trimmed() == zone;
        }
        if (!covered) {
            result.reasons.append(QStringLiteral("mayplay:param.ActivationZone"));
            break;
        }
    }

    QString selector = ability.param(QStringLiteral("Affected")).trimmed();
    if (selector.isEmpty()) {
        // Forge's Continuous statics default to the card itself: "you may cast CARDNAME ...".
        selector = QStringLiteral("Card.Self");
    }
    // Two exile references name the same cards from different sides: `ExiledWithEffectSource` is the effect
    // source's point of view of `ExiledWithSource`, and an imprinted card exiled with the source is an imprinted
    // card for the type-sharing properties.
    selector.replace(QLatin1String("Imprinted.ExiledWithSource"), QLatin1String("Imprinted"));
    selector.replace(QLatin1String("ExiledWithEffectSource"), QLatin1String("ExiledWithSource"));
    // TopLibrary is a position, not a type: every alternative must carry it for the permission to be top-only.
    int withTop = 0;
    QStringList alternatives = selector.split(QLatin1Char(','));
    if (ownHand) {
        // Only cards the player owns/controls are in a hand they may already cast from. A selector that can reach
        // another player's hand (no owner word on some alternative) would be a real permission: stays manual.
        bool allOwn = true;
        for (const QString &alt : alternatives) {
            if (!alt.contains(QLatin1String("YouOwn")) && !alt.contains(QLatin1String("YouCtrl"))) {
                allOwn = false;
            }
        }
        if (allOwn) {
            result.costOnly = true;
        } else {
            result.reasons.append(QStringLiteral("mayplay:zone.Hand"));
        }
    }
    static const QRegularExpression afterDot(QStringLiteral("\\.TopLibrary\\+"));
    static const QRegularExpression plusTop(QStringLiteral("\\+TopLibrary"));
    static const QRegularExpression onlyTop(QStringLiteral("\\.TopLibrary$"));
    for (QString &alt : alternatives) {
        if (alt.contains(QLatin1String("TopLibrary"))) {
            ++withTop;
            alt.replace(afterDot, QStringLiteral("."));
            alt.replace(plusTop, QString());
            alt.replace(onlyTop, QString());
        }
    }
    result.topOnly = withTop > 0 && withTop == alternatives.size();
    // A price-only line lists no permission, so where in the zone the card sits changes nothing: a mixed top
    // selector is only a problem for a real library permission (like `library-not-top` below).
    if (!result.costOnly && withTop > 0 && !result.topOnly) {
        result.reasons.append(QStringLiteral("mayplay:top-library-mixed"));
    }
    if (!result.costOnly && zoneWords.contains(QStringLiteral("Library")) && !result.topOnly) {
        result.reasons.append(QStringLiteral("mayplay:library-not-top"));
    }
    // `Card.Permanent+YouOwn`: "permanent card" is a selector base here, not a property of Card; in a hidden or
    // public non-battlefield zone it means a card with a permanent type. Rewrite to `Permanent.YouOwn`.
    for (QString &alt : alternatives) {
        if (!alt.startsWith(QLatin1String("Card."))) {
            continue;
        }
        QStringList words = alt.mid(5).split(QLatin1Char('+'));
        if (words.removeOne(QStringLiteral("Permanent"))) {
            alt = QStringLiteral("Permanent");
            if (!words.isEmpty()) {
                alt += QLatin1Char('.') + words.join(QLatin1Char('+'));
            }
        }
    }
    // MAYPLAY-AFTERSTACK: `ValidAfterStack$ Spell.<props>` limits the spells cast this way; a land is played, not
    // cast, so a land alternative is left as it is. An alternative that can be a land or a spell ("Card.X") is split
    // in two. The test is made on the card in its zone (an X spell's mana value on the stack differs from the card's).
    if (!afterStack.isEmpty()) {
        const bool simple = afterStack.startsWith(QLatin1String("Spell.")) && !afterStack.contains(QLatin1Char(',')) &&
                            afterStack.size() > 6;
        if (!simple) {
            result.reasons.append(QStringLiteral("mayplay:valid-after-stack"));
        } else {
            const QString props = afterStack.mid(6);
            QStringList folded;
            for (const QString &alt : alternatives) {
                const QString base = alt.section(QLatin1Char('.'), 0, 0);
                const QString rest = alt.contains(QLatin1Char('.')) ? alt.section(QLatin1Char('.'), 1) : QString();
                const QStringList words = rest.split(QLatin1Char('+'), Qt::SkipEmptyParts);
                if (base == QLatin1String("Land")) {
                    folded.append(alt);
                    continue;
                }
                const bool mayBeLand = (base == QLatin1String("Card") || base == QLatin1String("Permanent")) &&
                                       !words.contains(QStringLiteral("nonLand"));
                if (mayBeLand) {
                    folded.append(QStringLiteral("Land") + (rest.isEmpty() ? QString() : QLatin1Char('.') + rest));
                }
                folded.append(base + QLatin1Char('.') + (rest.isEmpty() ? QString() : rest + QLatin1Char('+')) +
                              (mayBeLand ? QStringLiteral("nonLand+") : QString()) + props);
            }
            alternatives = folded;
        }
    }
    // `allowX`: `cmcLEX` names the mana value a remembered/exiled card may be played for, bound by the server from
    // SVar X when this static belongs to an Effect (effect_static_handler.cpp); unbound everywhere else.
    // ValidSA$: the plain `Spell` form says the permission is for casting the card, so a land alternative is
    // dropped and the rest must be a nonland card. `Spell.<mode>` names one cast mode: read only for a mode the
    // server runs (`castModeIsRun`), and the permission keeps it so the cast is priced by that mode. A mode the
    // server does not run yet stays manual.
    if (!validSA.isEmpty()) {
        if (validSA != QLatin1String("Spell") &&
            !(validSA.startsWith(QLatin1String("Spell.")) && castModeIsRun(validSA.mid(6).trimmed()))) {
            result.reasons.append(QStringLiteral("mayplay:valid-sa"));
        } else {
            if (validSA != QLatin1String("Spell")) {
                result.castMode = validSA.mid(6).trimmed();
            }
            QStringList spells;
            for (const QString &alt : alternatives) {
                if (alt.section(QLatin1Char('.'), 0, 0) != QLatin1String("Land")) {
                    spells.append(alt + QLatin1String("+nonLand"));
                }
            }
            if (spells.isEmpty()) {
                result.reasons.append(QStringLiteral("mayplay:valid-sa"));
            }
            alternatives = spells;
        }
    }
    result.affected = ValidSelector::parse(alternatives.join(QLatin1Char(',')), /*allowX=*/true);
    for (const QString &part : result.affected.unsupported) {
        result.reasons.append(QStringLiteral("valid:") + part);
    }
    return result;
}

bool LookTopStatic::coversZone(const QString &zoneWord) const
{
    for (const QString &word : zone.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (word.trimmed() == zoneWord) {
            return true;
        }
    }
    return false;
}

LookTopStatic LookTopStatic::parse(const ScriptAbility &ability)
{
    LookTopStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !ability.has(QStringLiteral("MayLookAt"))) {
        return result;
    }
    result.present = true;

    const QString who = ability.param(QStringLiteral("MayLookAt")).trimmed();
    if (who == QLatin1String("You") || who == QLatin1String("True")) {
        // `True` is the plain "you may look at it" (only seen beside MayPlay$ in Forge's scripts).
        result.show = Show::Look;
    } else if (who == QLatin1String("Player")) {
        result.show = Show::Reveal;
    } else {
        result.reasons.append(QStringLiteral("maylookat:who.") + who);
    }

    // EffectZone$: where the host may sit. Battlefield is the default; All is a host that may be anywhere (a card
    // that works while it is on top of a library); Command is a vanguard, plane or emblem.
    const QString effectZones = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    for (const QString &raw : effectZones.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString effectZone = raw.trimmed();
        if (effectZone != QLatin1String("Battlefield") && effectZone != QLatin1String("All") &&
            effectZone != QLatin1String("Command")) {
            result.reasons.append(QStringLiteral("maylookat:effect-zone.") + effectZone);
        }
    }

    if (ability.has(QStringLiteral("GameStage"))) {
        // Every game the server runs is in the play stage (Forge's other stages are setup screens).
        const QString stage = ability.param(QStringLiteral("GameStage")).trimmed();
        if (stage != QLatin1String("Play")) {
            result.reasons.append(QStringLiteral("maylookat:param.GameStage"));
        }
    }

    const QString zoneParam = ability.param(QStringLiteral("AffectedZone")).trimmed();
    result.zone = zoneParam.isEmpty() ? QStringLiteral("none") : zoneParam;

    // On a line that also says MayPlay$ the selector, condition and price words are the play part's, judged by
    // PlayPermissionStatic: only the look itself (who sees it, and where) is read here.
    if (ability.has(QStringLiteral("MayPlay"))) {
        for (const QString &raw : result.zone.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString zone = raw.trimmed();
            if (zone == QLatin1String("Exile")) {
                // A shared look would have to turn the hidden exiled cards face up for everyone.
                if (result.show != Show::Look) {
                    result.reasons.append(QStringLiteral("maylookat:exile-shared"));
                }
            } else if (zone == QLatin1String("Library")) {
                const QString selector = ability.param(QStringLiteral("Affected")).trimmed();
                // A selector naming an owner word (or the host itself) is about one player's library; one without
                // any could be every player's, and a private look there cannot be shown.
                result.allLibraries = !selector.contains(QLatin1String("YouCtrl")) &&
                                      !selector.contains(QLatin1String("YouOwn")) &&
                                      !selector.contains(QLatin1String("Self"));
                if (result.allLibraries && result.show == Show::Look) {
                    result.reasons.append(QStringLiteral("maylookat:look-other-library"));
                }
            } else {
                result.reasons.append(QStringLiteral("maylookat:zone.") + zone);
            }
        }
        return result;
    }

    // The condition is this line's own: the server judges it when it applies the look.
    result.condition = StaticCondition::parseParams(ability);
    for (const QString &reason : result.condition.reasons) {
        result.reasons.append(reason.startsWith(QLatin1String("param:"))
                                  ? QStringLiteral("maylookat:param.") + reason.mid(6)
                                  : QStringLiteral("maylookat:") + reason);
    }

    // MayPlay$ and its price words belong to PlayPermissionStatic, which judges them on the same line.
    static const QSet<QString> allowed = {"Affected",  "AffectedZone", "EffectZone", "GameStage",
                                          "MayLookAt", "Secondary",    "MayPlay"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (isIgnoredParam(key) || allowed.contains(key) || StaticCondition::isGateKey(key, ability) ||
            key.startsWith(QLatin1String("MayPlay")) || key == QLatin1String("RaiseCost") ||
            key == QLatin1String("ValidSA")) {
            continue;
        }
        result.reasons.append(QStringLiteral("maylookat:param.") + key);
    }

    const QString selector = ability.param(QStringLiteral("Affected")).trimmed();
    QStringList topAlternatives;
    QStringList otherAlternatives;
    for (const QString &raw : selector.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString one = raw.trimmed();
        (one.contains(QLatin1String("TopLibrary")) ? topAlternatives : otherAlternatives).append(one);
    }

    for (const QString &raw : result.zone.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString zone = raw.trimmed();
        if (zone == QLatin1String("Exile")) {
            // A private look at hidden exiled cards (a face-down card an effect remembered or exiled with itself).
            // A shared look is not read: the server cannot turn face-down cards face up for everyone from a static.
            if (result.show != Show::Look) {
                result.reasons.append(QStringLiteral("maylookat:exile-shared"));
                continue;
            }
            if (selector.isEmpty()) {
                result.reasons.append(QStringLiteral("maylookat:selector"));
                continue;
            }
            result.exileSelector = ValidSelector::parse(selector);
            for (const QString &part : result.exileSelector.unsupported) {
                result.reasons.append(QStringLiteral("maylookat:selector.") + part);
            }
            continue;
        }

        if (zone == QLatin1String("Battlefield")) {
            // A private look at face-down permanents: the card is sent to the looker with its face.
            if (otherAlternatives.isEmpty()) {
                continue; // nothing on the line is about the battlefield
            }
            result.battlefieldSelector = ValidSelector::parse(otherAlternatives.join(QLatin1Char(',')));
            for (const QString &part : result.battlefieldSelector.unsupported) {
                result.reasons.append(QStringLiteral("maylookat:selector.") + part);
            }
            continue;
        }

        if (zone == QLatin1String("Hand")) {
            // A shared reveal of hands (Revelation, Telepathy). A private look at a hand has no event to stand on.
            if (result.show != Show::Reveal) {
                result.reasons.append(QStringLiteral("maylookat:zone.Hand"));
            } else if (selector.isEmpty()) {
                result.handScope = LookTopStatic::HandScope::All;
            } else if (selector == QLatin1String("Card.OppOwn")) {
                result.handScope = LookTopStatic::HandScope::Opponents;
            } else if (selector == QLatin1String("Card.YouOwn")) {
                result.handScope = LookTopStatic::HandScope::Own;
            } else {
                result.reasons.append(QStringLiteral("maylookat:selector.") + selector);
            }
            continue;
        }

        if (zone != QLatin1String("Library")) {
            // The hand is a hidden zone the server sends only to its owner, so a hand reveal stays manual with its
            // own reason; any other zone has nothing to show.
            result.reasons.append(QStringLiteral("maylookat:zone.") + zone);
            continue;
        }

        // The library properties show the whole top card, so each top alternative must name the top card and
        // nothing narrower: `Card.TopLibrary` plus at most one owner word, in either order.
        if (topAlternatives.isEmpty()) {
            result.reasons.append(QStringLiteral("maylookat:not-top"));
            continue;
        }
        QStringList supported;
        for (const QString &one : topAlternatives) {
            if (!one.startsWith(QLatin1String("Card."))) {
                result.reasons.append(QStringLiteral("maylookat:selector"));
                continue;
            }
            QStringList words = one.mid(5).split(QLatin1Char('+'));
            if (!words.removeOne(QStringLiteral("TopLibrary"))) {
                result.reasons.append(QStringLiteral("maylookat:not-top"));
                continue;
            }
            if (words.isEmpty()) {
                result.allLibraries = true;
            } else if (words.size() != 1 ||
                       (words.first() != QLatin1String("YouCtrl") && words.first() != QLatin1String("YouOwn") &&
                        words.first() != QLatin1String("Self"))) {
                result.reasons.append(QStringLiteral("maylookat:selector.") + words.join(QLatin1Char('+')));
                continue;
            }
            supported.append(one);
        }
        result.librarySelector = ValidSelector::parse(supported.join(QLatin1Char(',')));
        if (result.allLibraries && result.show == Show::Look) {
            // "look at the top card of each library" has no per-player library property to stand on
            result.reasons.append(QStringLiteral("maylookat:look-other-library"));
        }
    }
    return result;
}

PlotZoneStatic PlotZoneStatic::parse(const ScriptAbility &ability)
{
    PlotZoneStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("PlotZone")) {
        return result;
    }
    result.present = true;
    for (const auto &param : ability.params) {
        const QString &key = param.first;
        if (key == QLatin1String("Mode") || key == QLatin1String("ValidCard") || key == QLatin1String("Secondary") ||
            key.startsWith(QLatin1String("AI")) || key.endsWith(QLatin1String("Description"))) {
            continue;
        }
        if (key == QLatin1String("EffectZone") && param.second.trimmed() == QLatin1String("Battlefield")) {
            continue;
        }
        result.reasons.append(QStringLiteral("plotzone:param.") + key);
    }
    QStringList words = ability.param(QStringLiteral("ValidCard")).trimmed().split(QLatin1Char('+'));
    if (words.value(0) != QLatin1String("Card.TopLibrary")) {
        result.reasons.append(QStringLiteral("plotzone:ValidCard.") + ability.param(QStringLiteral("ValidCard")));
        return result;
    }
    words.removeFirst();
    if (!words.removeOne(QStringLiteral("YouCtrl"))) {
        result.reasons.append(QStringLiteral("plotzone:ValidCard.owner"));
    }
    result.nonLand = words.removeOne(QStringLiteral("nonLand"));
    for (const QString &word : words) {
        result.reasons.append(QStringLiteral("plotzone:ValidCard.") + word);
    }
    return result;
}

LibraryPlotGrant LibraryPlotGrant::parse(const ScriptAbility &ability)
{
    LibraryPlotGrant result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        ability.param(QStringLiteral("AffectedZone")).trimmed() != QLatin1String("Library") ||
        !ability.has(QStringLiteral("AddKeyword"))) {
        return result;
    }
    result.present = true;
    if (ability.param(QStringLiteral("AddKeyword")).trimmed() != QLatin1String("Plot:CardManaCost")) {
        result.reasons.append(QStringLiteral("zone-keyword:") +
                              ability.param(QStringLiteral("AddKeyword")).section(QLatin1Char(':'), 0, 0));
    }
    if (ability.param(QStringLiteral("Affected")).trimmed() != QLatin1String("Card.TopLibrary+YouCtrl")) {
        result.reasons.append(QStringLiteral("affected:") + ability.param(QStringLiteral("Affected")));
    }
    for (const auto &param : ability.params) {
        const QString &key = param.first;
        if (key == QLatin1String("Mode") || key == QLatin1String("Affected") || key == QLatin1String("AffectedZone") ||
            key == QLatin1String("AddKeyword") || key == QLatin1String("Secondary") || key.startsWith(QLatin1String("AI")) ||
            key.endsWith(QLatin1String("Description"))) {
            continue;
        }
        result.reasons.append(QStringLiteral("param:") + key);
    }
    return result;
}


} // namespace rules
