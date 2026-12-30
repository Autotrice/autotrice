// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// ChangeZoneAll and SacrificeAll: the support side. The resolve side is game/effects/zone_all_handler.cpp in the
// network library.

#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../repeat_each.h"
#include "../target_spec.h"
#include "../valid_selector.h"
#include "../zone_move_spec.h"

#include <QRegularExpression>

namespace rules
{

namespace
{

/// The links after a shuffle (or a move into a library) are planned against the library as it was before it, so only
/// links that read no library card may follow. @p shuffled says the link before the chain already shuffles it: a Mill
/// then runs after the resolver's pause, planned on the shuffled library.
bool shuffleChainSafe(const ScriptAbility &ability, const QMap<QString, QString> *svars, bool shuffled = false)
{
    static const QSet<QString> safe = {"Draw",       "GainLife",      "LoseLife",   "Fog",         "Cleanup",
                                       "Nothing",    "SetLife",       "Untap",      "Tap",         "Effect",
                                       "PutCounter", "RemoveCounter", "DealDamage", "Bookkeeping", "EndTurn"};
    // A move that empties a library into a hand before a later shuffle reads no order: the cards it takes were
    // already there while planning, and the shuffle discards the order the earlier move left (Mordenkainen's
    // "exchange your hand and library, then shuffle").
    auto takesLibraryIntoHand = [](const ScriptAbility &link) {
        if (link.api != QLatin1String("ChangeZone") && link.api != QLatin1String("ChangeZoneAll")) {
            return false;
        }
        if (link.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Library") ||
            link.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Hand")) {
            return false;
        }
        const QString named = link.param(QStringLiteral("ChangeType")) + QLatin1Char(' ') +
                              link.param(QStringLiteral("ValidCards")) + QLatin1Char(' ') +
                              link.param(QStringLiteral("Defined"));
        return named.contains(QLatin1String("!IsRemembered"));
    };
    // Whether a later link of the same chain shuffles the library.
    auto laterShuffles = [&](const ScriptAbility &from) {
        QString next = from.param(QStringLiteral("SubAbility")).trimmed();
        for (int depth = 0; !next.isEmpty() && depth < 8; ++depth) {
            if (!svars || !svars->contains(next)) {
                return false;
            }
            const ScriptAbility link = ScriptAbility::parse(svars->value(next));
            if (link.api == QLatin1String("Shuffle")) {
                return true;
            }
            next = link.param(QStringLiteral("SubAbility")).trimmed();
        }
        return false;
    };
    QString next = ability.param(QStringLiteral("SubAbility")).trimmed();
    for (int depth = 0; !next.isEmpty(); ++depth) {
        if (!svars || !svars->contains(next) || depth >= 8) {
            return false;
        }
        const ScriptAbility link = ScriptAbility::parse(svars->value(next));
        // A later link that shuffles the library makes the earlier insertion order irrelevant: an explicit
        // `DB$ Shuffle`, a move that shuffles into or out of a library, or a plain library search (it shuffles
        // unless it says not to, and a `Reorder$` search orders the cards instead).
        const bool searchShuffles = link.api == QLatin1String("ChangeZone") &&
                                    link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library") &&
                                    !link.has(QStringLiteral("Defined")) && !link.has(QStringLiteral("Reorder")) &&
                                    link.param(QStringLiteral("Shuffle")).trimmed() != QLatin1String("False") &&
                                    link.param(QStringLiteral("NoShuffle")).trimmed() != QLatin1String("True");
        const bool moveShuffles =
            (link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("ChangeZoneAll")) &&
            link.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True") &&
            (link.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Library") ||
             link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library"));
        if (link.api == QLatin1String("Shuffle") || searchShuffles || moveShuffles) {
            return true;
        }
        const bool nonLibMove =
            (link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("ChangeZoneAll")) &&
            !link.param(QStringLiteral("Origin")).contains(QLatin1String("Library"));
        // T8-480: a Mill after the shuffle is planned once the shuffle has run (the resolver pauses), so it reads
        // the library the shuffle leaves. Other library readers stay manual here.
        const bool millAfterShuffle = shuffled && link.api == QLatin1String("Mill");
        // T8-512: the same for a Dig: the resolver pauses before it, so it exiles from the shuffled library, and
        // the Draw after it runs in the resumed part too. DigUntil reveals from the shuffled library the same way.
        const bool digAfterShuffle =
            shuffled && (link.api == QLatin1String("Dig") || link.api == QLatin1String("DigUntil"));
        const bool exchangeBeforeShuffle = takesLibraryIntoHand(link) && laterShuffles(link);
        // T8-601: a Play of cards the chain already holds (`Defined$ Imprinted`) reads no library, like the server's
        // linkTouchesLibrary test: no library `ValidZone$` and no top-of-library `Defined$`.
        const QString playDefined = link.param(QStringLiteral("Defined")).trimmed();
        const bool playReadsNoLibrary = link.api == QLatin1String("Play") &&
                                        !link.param(QStringLiteral("ValidZone")).contains(QLatin1String("Library")) &&
                                        !link.param(QStringLiteral("Valid")).contains(QLatin1String("Library")) &&
                                        !playDefined.contains(QLatin1String("Library")) &&
                                        !link.param(QStringLiteral("Origin")).contains(QLatin1String("Library")) &&
                                        !link.param(QStringLiteral("Destination")).contains(QLatin1String("Library"));
        if (!safe.contains(link.api) && !nonLibMove && !millAfterShuffle && !digAfterShuffle &&
            !exchangeBeforeShuffle && !playReadsNoLibrary) {
            return false;
        }
        next = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    return true;
}

/// Validates one ChangeType$ alternative, supporting `TargetedPlayerOwn` (only when @p playerTargeted) and
/// `AttachedTo <hostSelector>` forms beyond ValidSelector's plain-type host check. The SVar scope is passed: the
/// resolver reads `cmcLEX`-style tests through the selector's own SVar (zone_all_handler).
void checkChangeTypeAlternative(const QString &alt,
                                bool playerTargeted,
                                const QMap<QString, QString> *svars,
                                QStringList &reasons)
{
    QString prefix = alt;
    QString host;
    const int plusAt = alt.indexOf(QLatin1String("+AttachedTo "));
    const int dotAt = alt.indexOf(QLatin1String(".AttachedTo "));
    const int attachedIdx = plusAt >= 0 && dotAt >= 0 ? qMin(plusAt, dotAt) : qMax(plusAt, dotAt);
    if (attachedIdx >= 0) {
        prefix = alt.left(attachedIdx);
        host = alt.mid(attachedIdx + 1 + QStringLiteral("AttachedTo ").size()).trimmed();
    }
    QString checkPrefix = prefix;
    if (playerTargeted) {
        const int dot = prefix.indexOf(QLatin1Char('.'));
        if (dot >= 0) {
            const QString base = prefix.left(dot);
            QStringList props = prefix.mid(dot + 1).split(QLatin1Char('+'));
            if (props.removeAll(QStringLiteral("TargetedPlayerOwn")) > 0) {
                checkPrefix = props.isEmpty() ? base : base + QLatin1Char('.') + props.join(QLatin1Char('+'));
            }
        }
    }
    for (const QString &part : ValidSelector::parseWithSVars(checkPrefix, svars).unsupported) {
        reasons.append(QStringLiteral("valid:") + part);
    }
    if (attachedIdx >= 0) {
        if (host.isEmpty()) {
            reasons.append(QStringLiteral("valid:AttachedTo"));
        } else {
            for (const QString &part : ValidSelector::parseWithSVars(host, svars).unsupported) {
                reasons.append(QStringLiteral("valid:") + part);
            }
        }
    }
}

/// True when every ChangeType$ alternative names the targeted permanent itself (`TargetedCard.Self`) or what is
/// attached to it (`AttachedTo Targeted`), so a card target narrows the move to that permanent and its attachments.
bool changeTypeNamesTargetedCard(const QString &changeType)
{
    for (const QString &alt : changeType.split(QLatin1Char(','))) {
        const QString trimmed = alt.trimmed();
        if (trimmed != QLatin1String("TargetedCard.Self") && !trimmed.endsWith(QLatin1String(".AttachedTo Targeted")) &&
            !trimmed.endsWith(QLatin1String("+AttachedTo Targeted"))) {
            return false;
        }
    }
    return true;
}

/// ChangeZoneAll from the battlefield, one graveyard, exile, hand or library to the battlefield, a graveyard, exile,
/// hand, library or the command zone, chosen by ChangeType$ at resolve. A library is entered shuffled (Shuffle$ True),
/// on the bottom in a random order (LibraryPosition$ -1 with RandomOrder$ True), or ordered at top (0) / bottom (-1).
/// `UseAllOriginZones$ True` with 2-3 origins among Hand/Graveyard/Battlefield shuffles all into the library. Library
/// origins may also shuffle afterward (Shuffle$ True). Other library positions, Defined$ (beyond You/Opponent/Player)
/// and ChangeNum$ keep the link manual. STAPLES-1 / W24-8: `ValidTgts$ Player` / `Opponent` acts on the targeted
/// player's graveyard/hand/library, or on permanents controlled (or owned, with `TargetedPlayerOwn`) by that player on
/// the battlefield. A `ValidTgts$` naming one permanent moves that permanent and/or what is attached to it, from the
/// battlefield to a hand, graveyard or exile (changeTypeNamesTargetedCard).
QStringList checkChangeZoneAll(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ChangeType",
                                          "Origin",
                                          "Destination",
                                          "GainControl",
                                          "ValidTgts",
                                          "Shuffle",
                                          "RememberChanged",
                                          "LibraryPosition",
                                          "RandomOrder",
                                          "Random",
                                          "UseAllOriginZones",
                                          "Tapped",
                                          "Defined",
                                          "TargetMin",
                                          "TargetMax",
                                          "Duration",
                                          "AtEOT",
                                          "ForgetOtherRemembered",
                                          "ForgetChanged",
                                          "RememberLKI",
                                          "Imprint",
                                          "ExileFaceDown",
                                          "Hidden",
                                          "WithCountersType",
                                          "WithCountersAmount",
                                          "StaticEffect"};
    // t8-084: `DefinedPlayer$` beside a `Defined$` that names the same player only restates whose zone it is
    // (Teferi's Puzzle Box); a different or lone DefinedPlayer$ stays refused.
    QSet<QString> allowedHere = allowed;
    if (ability.has(QStringLiteral("DefinedPlayer")) && ability.has(QStringLiteral("Defined")) &&
        ability.param(QStringLiteral("DefinedPlayer")).trimmed() ==
            ability.param(QStringLiteral("Defined")).trimmed()) {
        allowedHere.insert(QStringLiteral("DefinedPlayer"));
    }
    // t8-757: `AbilityCount$ X` only names the SVar the ChangeType$ test (`toughnessLTX`) already reads; the resolver
    // takes the value from the selector. A name no selector test reads stays refused.
    if (ability.has(QStringLiteral("AbilityCount"))) {
        const QString var = ability.param(QStringLiteral("AbilityCount")).trimmed();
        // Only X: the resolver (ZoneAllHandler::planMoveAll) and selectorXReadable evaluate SVar:X alone.
        static const QRegularExpression reads(QStringLiteral("(?:LT|LE|GT|GE|EQ|NE)X(?![A-Za-z0-9_])"));
        if (var == QLatin1String("X") && ability.param(QStringLiteral("ChangeType")).contains(reads)) {
            allowedHere.insert(QStringLiteral("AbilityCount"));
        }
    }
    // T8-293: the mass move never reads `ChangeNum$` (it moves every card ChangeType$ matches), so a literal 1 is only
    // restated where the selector itself names one card: `TopGraveyardCreature`. Any other ChangeType$ stays refused.
    if (ability.has(QStringLiteral("ChangeNum")) &&
        ability.param(QStringLiteral("ChangeNum")).trimmed() == QLatin1String("1") &&
        ability.param(QStringLiteral("ChangeType")).contains(QLatin1String("TopGraveyardCreature"))) {
        allowedHere.insert(QStringLiteral("ChangeNum"));
    }
    QStringList reasons = checkLinkParams(ability, allowedHere, playerChosen);
    // T5A-REVEAL-VISIBILITY: Hidden$ True keeps the moved cards quiet; a mass move announces nothing, so it changes
    // nothing. Any other value would name them to the table.
    if (ability.has(QStringLiteral("Hidden")) &&
        ability.param(QStringLiteral("Hidden")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZoneAll.Hidden"));
    }
    // Defined$ You / Opponent / Player: whose zone is acted on (the caster's, each opponent's, every player's).
    // Q2a: the player an earlier link targeted (Targeted / TargetedController / ParentTarget) and the trigger's
    // players (TriggeredCardOwner / TriggeredCardController / TriggeredDefendingPlayer) are read at resolve;
    // checkChain keeps them to chains that supply them. A link with its own ValidTgts keeps the form manual.
    if (ability.has(QStringLiteral("Defined"))) {
        const QString who = ability.param(QStringLiteral("Defined")).trimmed();
        const PlayerSpec spec = PlayerSpec::parse(who);
        // Q8a: a RepeatEach iteration's player is a resolved player form, like You/Opponent/Player.
        const bool namedPlayer = who == QLatin1String("You") || spec.kind == PlayerSpec::Kind::Each ||
                                 spec.kind == PlayerSpec::Kind::Opponents || isRememberedPlayer(who);
        // T6-DEFINED-KEY: the other target player forms definedresolver::resolvePlayers reads (the owner of the
        // target card, the target and the caster, the target or its controller) are read the same way as Targeted.
        const bool chainPlayer = who == QLatin1String("Targeted") || who == QLatin1String("TargetedPlayer") ||
                                 who == QLatin1String("TargetedController") || who == QLatin1String("TargetedOwner") ||
                                 who == QLatin1String("TargetedAndYou") ||
                                 who == QLatin1String("TargetedOrController") || who == QLatin1String("ParentTarget") ||
                                 spec.usesTriggered();
        if (ability.has(QStringLiteral("ValidTgts")) || (!namedPlayer && !chainPlayer)) {
            reasons.append(QStringLiteral("param:ChangeZoneAll.Defined"));
        } else if (namedPlayer) {
            // #2456: a target or trigger player form keeps its `defined:` reason here; the chain check
            // (settleRegisteredReasons) clears it only where an earlier target or the trigger's event supplies the
            // player, so a lone `Defined$ TargetedPlayer` is not counted as automated and then refused at resolve.
            reasons.removeAll(QStringLiteral("defined:ChangeZoneAll.") + who);
        }
    }
    if (!ability.has(QStringLiteral("ValidTgts")) &&
        (ability.has(QStringLiteral("TargetMin")) || ability.has(QStringLiteral("TargetMax")))) {
        reasons.append(QStringLiteral("targets:ChangeZoneAll"));
    }
    const ZoneMoveSpec spec = ZoneMoveSpec::parse(ability);
    // Random$ True: the moved cards are put in a random order. A move into a shuffled library already is
    // (Mine, Mine, Mine!); anywhere else the server keeps the script order, so it stays manual.
    if (ability.has(QStringLiteral("Random")) &&
        (ability.param(QStringLiteral("Random")).trimmed() != QLatin1String("True") ||
         ability.param(QStringLiteral("Shuffle")).trimmed() != QLatin1String("True") || !spec.hasDestination ||
         spec.destination != ZoneMoveSpec::Zone::Library)) {
        reasons.append(QStringLiteral("param:ChangeZoneAll.Random"));
    }
    // RememberChanged$ True: the cards the link moves are remembered for the later links of the resolve. A card
    // selector (Collision of Realms: `Card.!token`) remembers only the moved cards it matches, read before the
    // move; anything else (or a leftover from another resolve) stays manual.
    if (ability.has(QStringLiteral("RememberChanged"))) {
        const QString remember = ability.param(QStringLiteral("RememberChanged")).trimmed();
        if (remember != QLatin1String("True") && !ValidSelector::parseWithSVars(remember, svars).isSupported()) {
            reasons.append(QStringLiteral("param:ChangeZoneAll.RememberChanged"));
        }
    }
    // The other link-memory producers: the same "True only" reading (ZoneMoveSpec's zone-param refusal is filtered
    // out below, so each is reported under its own API here).
    for (const char *key : {"ForgetOtherRemembered", "ForgetChanged", "RememberLKI", "Imprint"}) {
        const QString name = QLatin1String(key);
        if (ability.has(name) && ability.param(name).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:ChangeZoneAll.") + name);
        }
    }
    for (const QString &reason : spec.unsupported) {
        // Parameters outside `allowed` were already reported as param:<api>.<key>.
        if (!reason.startsWith(QLatin1String("zone-param:"))) {
            reasons.append(reason);
        }
    }
    // R1b: `Duration$ UntilHostLeavesPlay` on an exile from the battlefield or a graveyard: the cards return when the
    // source leaves the battlefield. Any other duration or move stays manual.
    if (ability.has(QStringLiteral("Duration"))) {
        const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
        if (!spec.untilHostLeaves || ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile") ||
            (origin != QLatin1String("Battlefield") && origin != QLatin1String("Graveyard")) ||
            ability.has(QStringLiteral("GainControl"))) {
            reasons.append(QStringLiteral("param:ChangeZoneAll.Duration"));
        }
    }
    // AtEOT$: only a move onto the battlefield leaves permanents for the end step to clean up.
    if (ability.has(QStringLiteral("AtEOT")) &&
        (!spec.hasDestination || spec.destination != ZoneMoveSpec::Zone::Battlefield)) {
        reasons.append(QStringLiteral("param:ChangeZoneAll.AtEOT"));
    }
    // Tapped$ True: the cards enter the battlefield tapped, from a graveyard, exile or hand.
    if (ability.has(QStringLiteral("Tapped")) &&
        (ability.param(QStringLiteral("Tapped")).trimmed() != QLatin1String("True") || !spec.hasDestination ||
         spec.destination != ZoneMoveSpec::Zone::Battlefield || spec.origins.size() != 1 ||
         spec.origins.first() == ZoneMoveSpec::Zone::Battlefield)) {
        reasons.append(QStringLiteral("param:ChangeZoneAll.Tapped"));
    }
    // ZONE-MOVE-OPTIONS: `WithCountersType$` / `WithCountersAmount$` on a mass move onto the battlefield. The shared
    // reader judges the counter names and the amount; the origin is any zone the batch moves out of (the origin shape
    // itself is checked above).
    reasons.append(
        counterShapeReasons(ability,
                            {QStringLiteral("Hand"), QStringLiteral("Graveyard"), QStringLiteral("Battlefield"),
                             QStringLiteral("Exile"), QStringLiteral("Library")},
                            QStringLiteral("Battlefield"), svars, QStringLiteral("ChangeZoneAll")));
    // CHANGEZONE-STATIC: `StaticEffect$ <SVar>` on a mass move onto the battlefield: the moved cards get the
    // permanent animation the SVar names. The shared reader judges the SVar; every refusal is reported under
    // ChangeZoneAll, the reason the coverage dump knows.
    if (ability.has(QStringLiteral("StaticEffect"))) {
        QStringList staticReasons;
        static const QMap<QString, QString> none;
        (void)ZoneMoveSpec::animateOfStaticEffect(ability.param(QStringLiteral("StaticEffect")).trimmed(),
                                                  svars ? *svars : none, staticReasons);
        if (!staticReasons.isEmpty() ||
            ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield")) {
            reasons.append(QStringLiteral("param:ChangeZoneAll.StaticEffect"));
        }
    }
    if (ability.has(QStringLiteral("GainControl"))) {
        const QString val = ability.param(QStringLiteral("GainControl")).trimmed();
        if ((val != QLatin1String("True") && val != QLatin1String("False")) ||
            (val == QLatin1String("True") &&
             (!spec.hasDestination || spec.destination != ZoneMoveSpec::Zone::Battlefield))) {
            reasons.append(QStringLiteral("param:ChangeZoneAll.GainControl"));
        }
    }
    // ZONE-MOVE-OPTIONS: `ExileFaceDown$ True` exiles the moved cards face down. The spec judges the destination
    // (a move that does not end in exile cannot be face down); only the value is left to check here.
    if (ability.has(QStringLiteral("ExileFaceDown")) &&
        ability.param(QStringLiteral("ExileFaceDown")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZoneAll.ExileFaceDown"));
    }
    bool playerTargeted = false;
    bool cardTargeted = false;
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        // Several targets (TargetMin$ / TargetMax$ above 1): each target player's zone is acted on in turn
        // (zone_all_handler declares multipleTargets). The shared target planner judges the bounds: a plain
        // integer, or an amount the server works out at resolve (TargetMax$ MaxTgt from an SVar). An amount it
        // can't count, or a minimum above the maximum, stays manual.
        const QMap<QString, QString> noSvars;
        playerTargeted = target.players != TargetSpec::None && !target.hasCards && target.isSupported() &&
                         targetCountReasons(ability, svars ? *svars : noSvars).isEmpty();
        cardTargeted =
            target.players == TargetSpec::None && target.hasCards && target.isSupported() &&
            !ability.has(QStringLiteral("TargetMin")) && !ability.has(QStringLiteral("TargetMax")) &&
            !ability.has(QStringLiteral("Defined")) && !ability.has(QStringLiteral("Shuffle")) &&
            spec.origins.size() == 1 && spec.origins.first() == ZoneMoveSpec::Zone::Battlefield &&
            spec.hasDestination &&
            (spec.destination == ZoneMoveSpec::Zone::Hand || spec.destination == ZoneMoveSpec::Zone::Graveyard ||
             spec.destination == ZoneMoveSpec::Zone::Exile) &&
            changeTypeNamesTargetedCard(spec.changeType);
    }
    // A missing ChangeType$ is every card, as the resolver reads it (zone_all_handler.cpp).
    for (const QString &alt :
         (spec.changeType.isEmpty() ? QStringLiteral("Card") : spec.changeType).split(QLatin1Char(','))) {
        // `TargetedCard.Self` is the targeted card itself, which the selector spells `Targeted`.
        const bool self = cardTargeted && alt.trimmed() == QLatin1String("TargetedCard.Self");
        checkChangeTypeAlternative(self ? QStringLiteral("Targeted") : alt.trimmed(), playerTargeted, svars, reasons);
    }
    // UseAllOriginZones$ True: every listed origin zone is moved, not one chosen. Hand + graveyard (+ battlefield)
    // shuffled into the library is resolved.
    // Forge's ChangeZoneAll always moves from every listed origin; UseAllOriginZones only exists on ChangeZone. A
    // plain distinct 2-3 zone Hand/Graveyard/Battlefield list shuffled into the library is therefore the same move
    // (Midnight Clock: `Origin$ Graveyard,Hand | Destination$ Library | Shuffle$ True`). Decided below, once the
    // origins are known.
    const bool explicitUseAll = ability.param(QStringLiteral("UseAllOriginZones")).trimmed() == QLatin1String("True");
    bool useAll = explicitUseAll;
    if (ability.has(QStringLiteral("UseAllOriginZones")) && !useAll) {
        reasons.append(QStringLiteral("param:ChangeZoneAll.UseAllOriginZones"));
    }
    bool allDistinctShufflable = spec.origins.size() >= 2 && spec.origins.size() <= 3;
    QSet<ZoneMoveSpec::Zone> seenOrigins;
    for (const ZoneMoveSpec::Zone z : spec.origins) {
        const bool okOrigin =
            z == ZoneMoveSpec::Zone::Hand || z == ZoneMoveSpec::Zone::Graveyard || z == ZoneMoveSpec::Zone::Battlefield;
        if (!okOrigin || seenOrigins.contains(z)) {
            allDistinctShufflable = false;
            break;
        }
        seenOrigins.insert(z);
    }
    if (!useAll && !ability.has(QStringLiteral("UseAllOriginZones")) && allDistinctShufflable && !playerTargeted &&
        !ability.has(QStringLiteral("ValidTgts")) && spec.hasDestination &&
        spec.destination == ZoneMoveSpec::Zone::Library &&
        ability.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True") &&
        !ability.has(QStringLiteral("LibraryPosition")) && !ability.has(QStringLiteral("RandomOrder"))) {
        useAll = true;
    }
    // A targeted player acting on several origin zones at once (Identity Crisis: `Origin$ Hand,Graveyard` to exile):
    // the handler moves from each origin in turn. Each origin must be one it already moves from for a targeted
    // player, the origins must differ, and the destination must differ from each of them.
    bool multiOriginPlayerTarget = playerTargeted && spec.origins.size() >= 2 && spec.hasDestination;
    QSet<ZoneMoveSpec::Zone> seenTargetOrigins;
    for (const ZoneMoveSpec::Zone z : spec.origins) {
        const bool okOrigin = z == ZoneMoveSpec::Zone::Hand || z == ZoneMoveSpec::Zone::Graveyard ||
                              z == ZoneMoveSpec::Zone::Battlefield || z == ZoneMoveSpec::Zone::Library;
        if (!okOrigin || seenTargetOrigins.contains(z) || z == spec.destination) {
            multiOriginPlayerTarget = false;
        }
        seenTargetOrigins.insert(z);
    }
    if (multiOriginPlayerTarget) {
        const ZoneMoveSpec::Zone to = spec.destination;
        multiOriginPlayerTarget = to == ZoneMoveSpec::Zone::Exile || to == ZoneMoveSpec::Zone::Graveyard ||
                                  to == ZoneMoveSpec::Zone::Hand || to == ZoneMoveSpec::Zone::Battlefield ||
                                  to == ZoneMoveSpec::Zone::Command;
    }
    // Several origin zones moved one after the other (`Origin$ Graveyard,Exile | Destination$ Hand`): no target
    // player and no UseAllOriginZones, so the handler runs one move per origin. Each origin must be a zone it moves
    // from, the origins must differ, and the destination must differ from each; no library placement is involved.
    bool multiOriginList = !playerTargeted && !useAll && spec.origins.size() >= 2 && spec.hasDestination &&
                           !ability.has(QStringLiteral("Shuffle")) && !ability.has(QStringLiteral("LibraryPosition")) &&
                           !ability.has(QStringLiteral("RandomOrder")) && !ability.has(QStringLiteral("ValidTgts"));
    QSet<ZoneMoveSpec::Zone> seenListOrigins;
    for (const ZoneMoveSpec::Zone z : spec.origins) {
        const bool okOrigin = z == ZoneMoveSpec::Zone::Hand || z == ZoneMoveSpec::Zone::Graveyard ||
                              z == ZoneMoveSpec::Zone::Battlefield || z == ZoneMoveSpec::Zone::Exile;
        if (!okOrigin || seenListOrigins.contains(z) || z == spec.destination) {
            multiOriginList = false;
        }
        seenListOrigins.insert(z);
    }
    if (multiOriginList) {
        const ZoneMoveSpec::Zone to = spec.destination;
        multiOriginList = to == ZoneMoveSpec::Zone::Exile || to == ZoneMoveSpec::Zone::Graveyard ||
                          to == ZoneMoveSpec::Zone::Hand || to == ZoneMoveSpec::Zone::Battlefield;
    }
    const QString shuffleVal = ability.param(QStringLiteral("Shuffle")).trimmed();
    const bool hasShuffle = ability.has(QStringLiteral("Shuffle"));
    const bool shuffleTrue = shuffleVal == QLatin1String("True");
    const bool multiOrigin =
        useAll && allDistinctShufflable && spec.hasDestination && spec.destination == ZoneMoveSpec::Zone::Library &&
        shuffleTrue && !ability.has(QStringLiteral("LibraryPosition")) && !ability.has(QStringLiteral("RandomOrder"));
    const bool fromLibrary = spec.origins.size() == 1 && spec.origins.first() == ZoneMoveSpec::Zone::Library;
    const QString libPosVal = ability.param(QStringLiteral("LibraryPosition")).trimmed();
    const bool bottomRandom = !hasShuffle && libPosVal == QLatin1String("-1") &&
                              ability.param(QStringLiteral("RandomOrder")).trimmed() == QLatin1String("True");
    const bool orderedLibPos = !ability.has(QStringLiteral("RandomOrder")) &&
                               (!ability.has(QStringLiteral("LibraryPosition")) || libPosVal == QLatin1String("0") ||
                                libPosVal == QLatin1String("-1"));
    if (multiOrigin) {
        // checked below: Shuffle$ True into the library, no LibraryPosition / RandomOrder
    } else if (multiOriginPlayerTarget) {
        // one move per origin, each one the single-origin rules below already run for a targeted player
    } else if (multiOriginList) {
        // one move per origin, each one the single-origin rules below already run
    } else if (spec.origins.size() == 1 && spec.origins.first() == ZoneMoveSpec::Zone::Command && spec.hasDestination &&
               spec.destination == ZoneMoveSpec::Zone::Battlefield && !playerTargeted &&
               !ability.has(QStringLiteral("ValidTgts"))) {
        // Command zone onto the battlefield ("put all commanders from the command zone onto the battlefield"): the
        // handler scans each player's command zone like any other origin.
    } else if (spec.origins.size() != 1 ||
               (spec.origins.first() != ZoneMoveSpec::Zone::Battlefield &&
                spec.origins.first() != ZoneMoveSpec::Zone::Graveyard &&
                spec.origins.first() != ZoneMoveSpec::Zone::Exile && spec.origins.first() != ZoneMoveSpec::Zone::Hand &&
                spec.origins.first() != ZoneMoveSpec::Zone::Library)) {
        reasons.append(QStringLiteral("zone:ChangeZoneAll.Origin.") +
                       ability.param(QStringLiteral("Origin"), QStringLiteral("(none)")).trimmed());
    } else if (spec.hasDestination) {
        const ZoneMoveSpec::Zone to = spec.destination;
        const bool toBattlefield = to == ZoneMoveSpec::Zone::Battlefield;
        const bool libDestOk = to == ZoneMoveSpec::Zone::Library &&
                               ((shuffleTrue && !ability.has(QStringLiteral("RandomOrder"))) || bottomRandom ||
                                (!hasShuffle && orderedLibPos && shuffleChainSafe(ability, svars)));
        const bool ok = to == ZoneMoveSpec::Zone::Graveyard || to == ZoneMoveSpec::Zone::Exile ||
                        to == ZoneMoveSpec::Zone::Hand || toBattlefield || libDestOk ||
                        to == ZoneMoveSpec::Zone::Command;
        const bool same = to == spec.origins.first() && to != ZoneMoveSpec::Zone::Library;
        if (!ok || same) {
            reasons.append(QStringLiteral("zone:ChangeZoneAll.Destination.") +
                           ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed());
        }
    }
    if (ability.has(QStringLiteral("LibraryPosition")) || ability.has(QStringLiteral("RandomOrder"))) {
        const bool oneOrigin = spec.origins.size() == 1;
        const bool libPosOk = bottomRandom || (!ability.has(QStringLiteral("RandomOrder")) &&
                                               (libPosVal == QLatin1String("0") || libPosVal == QLatin1String("-1")));
        if (!oneOrigin || !spec.hasDestination || spec.destination != ZoneMoveSpec::Zone::Library || !libPosOk) {
            reasons.append(QStringLiteral("param:ChangeZoneAll.LibraryPosition"));
        }
    }
    if (hasShuffle) {
        const bool toLib = spec.hasDestination && spec.destination == ZoneMoveSpec::Zone::Library;
        const bool shuffleFalseNonLib = shuffleVal == QLatin1String("False") && spec.hasDestination && !toLib;
        const bool shuffleTrueOk =
            shuffleTrue && spec.hasDestination && (toLib || fromLibrary) && shuffleChainSafe(ability, svars, true);
        if (!shuffleFalseNonLib && !shuffleTrueOk) {
            reasons.append(QStringLiteral("param:ChangeZoneAll.Shuffle"));
        }
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        // A battlefield origin acts on the permanents the targeted player controls (or owns with TargetedPlayerOwn).
        const bool fromTargetable =
            spec.origins.size() == 1 &&
            (spec.origins.first() == ZoneMoveSpec::Zone::Graveyard ||
             spec.origins.first() == ZoneMoveSpec::Zone::Battlefield ||
             spec.origins.first() == ZoneMoveSpec::Zone::Hand || spec.origins.first() == ZoneMoveSpec::Zone::Library);
        if (!cardTargeted && (!playerTargeted || (!fromTargetable && !multiOriginPlayerTarget))) {
            reasons.append(QStringLiteral("targets:ChangeZoneAll"));
        }
    }
    return reasons;
}

/// SacrificeAll: every permanent matching ValidCards$, or the cards Defined$ names (Self, Enchanted, Equipped), goes
/// to its owner's graveyard. Controller$ You keeps only the caster's own permanents. Defined$ with ValidCards$, other
/// Defined$ / Controller$ forms and targets keep the link manual.
QStringList checkSacrificeAll(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidCards", "Defined", "Controller", "RememberSacrificed",
                                          "ImprintSacrificed"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("RememberSacrificed")) &&
        ability.param(QStringLiteral("RememberSacrificed")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:SacrificeAll.RememberSacrificed"));
    }
    if (ability.has(QStringLiteral("ImprintSacrificed")) &&
        ability.param(QStringLiteral("ImprintSacrificed")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:SacrificeAll.ImprintSacrificed"));
    }
    const bool hasValid = ability.has(QStringLiteral("ValidCards"));
    const bool hasDefined = ability.has(QStringLiteral("Defined"));
    if (!hasValid && !hasDefined) {
        reasons.append(QStringLiteral("valid:SacrificeAll.nothing-valid"));
    }
    if (hasValid && hasDefined) {
        reasons.append(QStringLiteral("param:SacrificeAll.Defined"));
    }
    if (hasDefined && !hasValid) {
        const DefinedSpec spec = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
        // Remembered / Targeted: cards an earlier link remembered or targeted (the chain check keeps them manual when
        // no earlier link produces them); each goes to its owner's graveyard from its controller's battlefield.
        // AttachedBy: the permanent the named card is attached to (definedresolver reads the host).
        // LKI-TRIGGERED: the event's attackers or blockers are read from the offer's record; the chain check keeps
        // them manual when this trigger's event does not supply the named list.
        const bool readable = spec.kind == DefinedSpec::Self || spec.kind == DefinedSpec::Enchanted ||
                              spec.kind == DefinedSpec::Equipped || spec.kind == DefinedSpec::Remembered ||
                              spec.kind == DefinedSpec::Targeted || spec.kind == DefinedSpec::ChosenCard ||
                              // R6a: a granted ability's OriginalHost is the card that granted it (Hold for
                              // Ransom's Aura), which the server's Defined reader resolves.
                              spec.kind == DefinedSpec::OriginalHost || spec.kind == DefinedSpec::AttachedBy ||
                              spec.kind == DefinedSpec::TriggeredAttacker || spec.kind == DefinedSpec::TriggeredBlocker;
        if (!readable) {
            // checkLinkParams may already have named it as defined:SacrificeAll.<form>.
            const QString reason = QStringLiteral("defined:SacrificeAll.") + spec.form;
            if (!reasons.contains(reason)) {
                reasons.append(reason);
            }
        }
    }
    if (ability.has(QStringLiteral("Controller"))) {
        const QString controller = ability.param(QStringLiteral("Controller")).trimmed();
        // OriginalHostController is the controller of the card Defined$ OriginalHost names: the same player the
        // sacrifice below takes the card from (its own controller), so it asks for nothing more.
        const bool hostController =
            controller == QLatin1String("OriginalHostController") && hasDefined && !hasValid &&
            DefinedSpec::parse(ability.param(QStringLiteral("Defined"))).kind == DefinedSpec::OriginalHost;
        // The player whose permanents are sacrificed, through the shared player reader: the caster (`You`) or one
        // player it resolves (the trigger's player, the player an earlier choice picked, ...). The server resolves
        // it with definedresolver::resolvePlayers and keeps only that player's permanents.
        const PlayerSpec who = PlayerSpec::parse(controller);
        bool resolvedPlayer = who.kind != PlayerSpec::Kind::Unsupported && who.namesOnePlayer();
        if (who.kind == PlayerSpec::Kind::OriginalHostController) {
            // It names the controller of the card Defined$ OriginalHost reads; without that card there is nobody.
            resolvedPlayer = hostController;
        } else if (who.kind == PlayerSpec::Kind::TargetedController || who.kind == PlayerSpec::Kind::TargetedOwner ||
                   who.kind == PlayerSpec::Kind::TargetedPlayer || who.kind == PlayerSpec::Kind::TargetedOrController) {
            // The server reads these from this link's target, or from one an earlier link took (Defined$ Targeted).
            resolvedPlayer =
                hasValid || (hasDefined && DefinedSpec::parse(ability.param(QStringLiteral("Defined"))).kind ==
                                               DefinedSpec::Targeted);
        }
        if (controller != QLatin1String("You") && !resolvedPlayer) {
            reasons.append(QStringLiteral("param:SacrificeAll.Controller"));
        }
    }
    // Defined$ Targeted reads the target of an EARLIER link (checkLinkParams keeps a link with its own ValidTgts$
    // manual, as "defined:SacrificeAll.with-ValidTgts"). With a card ValidTgts$ the two name the same subject: the
    // targeted permanent is the one sacrificed (its controller sacrifices it). A player target, another Defined form
    // or a ValidCards$ sweep beside it stays manual.
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const DefinedSpec defined = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
        const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        const bool ownCardTarget = hasDefined && !hasValid && defined.kind == DefinedSpec::Targeted &&
                                   !defined.usesParentTarget() && target.players == TargetSpec::None &&
                                   target.isSupported();
        if (ownCardTarget) {
            reasons.removeAll(QStringLiteral("param:SacrificeAll.ValidTgts"));
        } else {
            reasons.append(QStringLiteral("targets:SacrificeAll"));
        }
    }
    return reasons;
}

} // namespace

void registerZoneAllChecks(EffectRegistry &registry)
{
    EffectCheck change;
    change.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkChangeZoneAll(ability, playerChosen, nullptr);
    };
    change.checkWithSvars = checkChangeZoneAll;
    change.changesHand = true;
    change.changesBoard = true;
    registry.add(QStringLiteral("ChangeZoneAll"), change);

    EffectCheck sacrifice;
    sacrifice.check = checkSacrificeAll;
    sacrifice.changesBoard = true;
    registry.add(QStringLiteral("SacrificeAll"), sacrifice);
}

} // namespace rules
