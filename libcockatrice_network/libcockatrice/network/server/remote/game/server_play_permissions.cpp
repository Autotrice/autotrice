#include "server_play_permissions.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "server_abstract_player.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_cast_options.h"
#include "server_combat.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <algorithm>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/land_play_static.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

namespace serverrules
{

bool samePlayPermission(const PlayPermission &a, const PlayPermission &b)
{
    return a.playerId == b.playerId && a.cardPlayerId == b.cardPlayerId && a.zone == b.zone && a.cardId == b.cardId &&
           a.sourcePlayerId == b.sourcePlayerId && a.sourceCardId == b.sourceCardId;
}

QString playPermissionKey(const PlayPermission &g)
{
    return QStringLiteral("%1,%2,%3,%4,%5,%6")
        .arg(g.playerId)
        .arg(g.cardPlayerId)
        .arg(g.zone)
        .arg(g.cardId)
        .arg(g.sourcePlayerId)
        .arg(g.sourceCardId);
}

PlayPermission playPermissionFromKey(const QString &key)
{
    PlayPermission g;
    const QStringList parts = key.split(QLatin1Char(','));
    if (parts.size() == 6) {
        g.playerId = parts[0].toInt();
        g.cardPlayerId = parts[1].toInt();
        g.zone = parts[2];
        g.cardId = parts[3].toInt();
        g.sourcePlayerId = parts[4].toInt();
        g.sourceCardId = parts[5].toInt();
    }
    return g;
}

namespace
{
constexpr int kMaxPermissionsPerPlayer = 200; // bounded output (design principle 8)

const rules::CardScriptLibrary *libraryOf(Server_Game *game)
{
    return game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
}

/// The end step's phase number: Server_Game::END_PHASE, which is private there.
constexpr int kEndStepPhase = 10;
constexpr int kMaxTurnLookahead = 256;

/// How many turns from now (1 = the next one) until @p playerId takes a turn, following nextTurn(): queued extra turns
/// first (the last queued first), else the seat order after the active player, a turn its player skips not counting.
/// 0 when the player will not get one. Extra turns queued later are unknown, so the answer is a prediction.
int turnsUntilTurnOf(Server_Game *game, int playerId)
{
    const QMap<int, Server_AbstractPlayer *> players = game->getPlayers();
    const QList<int> seats = game->seatsFrom(game->getActivePlayer(), game->turnOrderStep());
    QList<int> extras = game->getExtraTurnQueue();
    QHash<int, int> skips;
    int pos = seats.indexOf(game->getActivePlayer());
    if (pos < 0) {
        pos = int(seats.size()) - 1;
    }
    int taken = 0;
    for (int step = 0; step < kMaxTurnLookahead; ++step) {
        int next = -1;
        if (!extras.isEmpty()) {
            next = extras.takeLast();
        } else if (!seats.isEmpty()) {
            pos = (pos + 1) % seats.size();
            next = seats.at(pos);
        } else {
            return 0;
        }
        const Server_AbstractPlayer *p = players.value(next, nullptr);
        if (!p || p->getConceded()) {
            continue;
        }
        if (!skips.contains(next)) {
            skips.insert(next, game->getTurnsToSkip(next));
        }
        if (skips[next] > 0) {
            --skips[next];
            continue;
        }
        ++taken;
        if (next == playerId) {
            return taken;
        }
    }
    return 0;
}

QString zoneNameFor(const QString &affectedZone)
{
    if (affectedZone == QLatin1String("Graveyard")) {
        return ZoneNames::GRAVE;
    }
    if (affectedZone == QLatin1String("Exile")) {
        return ZoneNames::EXILE;
    }
    if (affectedZone == QLatin1String("Sideboard")) {
        return ZoneNames::SIDEBOARD; // "outside the game"
    }
    if (affectedZone == QLatin1String("Hand")) {
        return ZoneNames::HAND;
    }
    return ZoneNames::DECK;
}

/// Whether a permission's AffectedZone$ (one word or a list) covers @p zoneName, the zone a card is cast from.
bool permissionCoversZone(const rules::PlayPermissionStatic &spec, const QString &zoneName)
{
    if (zoneName == ZoneNames::GRAVE) {
        return spec.coversZone(QStringLiteral("Graveyard"));
    }
    if (zoneName == ZoneNames::EXILE) {
        return spec.coversZone(QStringLiteral("Exile"));
    }
    if (zoneName == ZoneNames::DECK) {
        return spec.coversZone(QStringLiteral("Library"));
    }
    if (zoneName == ZoneNames::SIDEBOARD) {
        return spec.coversZone(QStringLiteral("Sideboard"));
    }
    if (zoneName == ZoneNames::HAND) {
        return spec.coversZone(QStringLiteral("Hand"));
    }
    return false;
}

const Server_Card *findCard(Server_Game *game, int playerId, const QString &zone, int cardId)
{
    Server_AbstractPlayer *player = game->getPlayer(playerId);
    Server_CardZone *z = player ? player->getZones().value(zone, nullptr) : nullptr;
    if (!z) {
        return nullptr;
    }
    // A hidden zone (library, sideboard) addresses getCard() by position, not id: look the id up by hand.
    for (Server_Card *card : z->getCards()) {
        if (card->getId() == cardId) {
            return card;
        }
    }
    return nullptr;
}

/// Escape is another way out of the graveyard, and its spell isn't exiled. A granted Escape counts too: the card
/// may be cast with it this turn, so a Flashback permission beside it must not mark the spell exile-after.
bool hasEscape(Server_Game *game, const Server_Card *card)
{
    const rules::CardScriptLibrary *library = libraryOf(game);
    const rules::CardFace *face = library ? faceOf(*library, card) : nullptr;
    if (face &&
        rules::AltCastSpec::firstSupported(*face, rules::AltCastSpec::Escape).kind != rules::AltCastSpec::None) {
        return true;
    }
    // GRAVEYARD-KEYWORDS: an Escape a Pump granted the card in the graveyard (grantedGraveyardKeywordsOf).
    return library &&
           grantedGraveyardAltOf(game, *library, card, rules::AltCastSpec::Escape).kind != rules::AltCastSpec::None;
}

/// Whether the gate of a stored grant holds right now; a gate that can't be told offers nothing.
bool gateHolds(Server_Game *game, const rules::CardScriptLibrary &library, const PlayPermission &grant)
{
    if (!grant.gate) {
        return true;
    }
    const QList<Server_Player *> players = livePlayers(game);
    for (const Server_Player *player : players) {
        if (player->getPlayerId() == grant.playerId) {
            const std::shared_ptr<const rules::BoardView> board =
                buildBoardShared(players, library, player, nullptr, anyTypeChangingStatic(players, library));
            const rules::StaticCondition &condition = *grant.gate->condition;
            return condition.evaluate(condition.measure(*board, grant.gate->svars)) == rules::Match::Yes;
        }
    }
    return false;
}

/// Where a static's host may sit for the static to apply. EffectZone$ may name a list (`Exile,Graveyard`).
bool hostZoneMatches(const QString &effectZones, const QString &zoneName)
{
    for (const QString &word : effectZones.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString effectZone = word.trimmed();
        if (effectZone == QLatin1String("All")) {
            return true;
        }
        if (effectZone == QLatin1String("Battlefield") && zoneName == ZoneNames::TABLE) {
            return true;
        }
        if (effectZone == QLatin1String("Graveyard") && zoneName == ZoneNames::GRAVE) {
            return true;
        }
        if (effectZone == QLatin1String("Exile") && zoneName == ZoneNames::EXILE) {
            return true;
        }
    }
    return false;
}

/// MayPlayPlayer$: who may play a card of @p cardOwner through @p spec hosted by @p host's static. @p forPlayerId
/// is the player the permission is being listed for (the one `MayPlayPlayer$ Player` names, whoever asks).
int permittedPlayerOf(Server_Game *game,
                      const rules::PlayPermissionStatic &spec,
                      const Server_Player *host,
                      const Server_Player *cardOwner,
                      int forPlayerId)
{
    switch (spec.who) {
        case rules::PlayPermissionStatic::Who::CardOwner:
            return cardOwner->getPlayerId();
        case rules::PlayPermissionStatic::Who::ActivePlayer:
            return game->getActivePlayer();
        case rules::PlayPermissionStatic::Who::AnyPlayer:
            return forPlayerId;
        case rules::PlayPermissionStatic::Who::You:
            break;
    }
    return host->getPlayerId();
}

/// The cards @p spec lets @p host play, over every player's zone: each goes to @p out, or, with a live limit @p group,
/// to @p fresh (recorded by the caller and added to its answer). @p source is the card whose script holds the static;
/// for an Effect it is the spell or ability that made it, and @p hostZoneName is the zone it is in now.
void collectCandidates(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       const QList<Server_Player *> &players,
                       Server_Player *host,
                       const Server_Card *source,
                       const QString &hostZoneName,
                       const rules::PlayPermissionStatic &spec,
                       int group,
                       QList<PlayPermission> &out,
                       QList<PlayPermission> &fresh,
                       int forPlayerId,
                       const EffectStaticSource *effect = nullptr)
{
    const int epoch = game->getTurnHistoryEpoch();
    // AffectedZone$ may name a list (`Graveyard,Exile`): the permission is listed from every zone it names.
    for (const QString &zoneWord : spec.zone.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString zone = zoneNameFor(zoneWord.trimmed());
        for (Server_Player *owner : players) {
            const Server_CardZone *z = owner->getZones().value(zone, nullptr);
            if (!z) {
                continue;
            }
            if (zone == ZoneNames::SIDEBOARD && (owner != host || owner->getPlayerId() != forPlayerId)) {
                continue; // an opponent's sideboard is hidden: only the host's own is "outside the game" to them
            }
            // PHASING: a phased-out permanent on the battlefield is not a card of the battlefield for rules reads.
            QList<Server_Card *> candidates =
                zone == ZoneNames::TABLE ? permanentsOf(owner) : z->getCards();
            if (zoneWord.trimmed() == QLatin1String("Library")) {
                if (candidates.isEmpty()) {
                    continue;
                }
                // The top card is offered only to a player who can see it: it is publicly revealed, this line lets
                // everyone look, or it is the player's own library and they may look at its top card. An opponent's
                // unrevealed top card is never named.
                const bool visible =
                    z->getAlwaysRevealTopCard() || spec.mayLookPublic ||
                    (owner->getPlayerId() == forPlayerId &&
                     (z->getAlwaysLookAtTopCard() || (spec.mayLookPrivate && host->getPlayerId() == forPlayerId)));
                if (!visible) {
                    continue;
                }
                candidates = {candidates.first()};
            }
            for (const Server_Card *card : candidates) {
                // A face-down card in exile (Gonti, Lord of Luxury) may be cast by the one the permission is for, who
                // may look at it. The list is that player's own and names the card by id only. In any other zone a
                // face-down card says nothing of itself.
                if (card->getFaceDown() && zone != ZoneNames::EXILE) {
                    continue;
                }
                const bool yours = owner == host;
                rules::CardFacts facts = factsOf(library, card, yours, card == source, false, source);
                facts.ownerKnown = true; // in these zones "YouCtrl" and "YouOwn" both mean the owner
                facts.youOwn = yours;
                facts.offBattlefield = true;   // Permanent must match permanent types, not instants/sorceries
                facts.exiledByYouKnown = true; // `ExiledByYou`: exiled by an effect the host's controller controlled
                facts.exiledByYou = zone == ZoneNames::EXILE && card->getExiledByPlayerId() == host->getPlayerId();
                facts.surveilledKnown = true; // `surveilledThisTurn`
                facts.surveilledThisTurn =
                    yours && zone == ZoneNames::GRAVE && card->getSurveilledEpoch() == game->getTurnHistoryEpoch();
                if (effect) {
                    markRemembered(facts, *effect, card); // `Card.IsRemembered` names what the Effect exiled
                }
                if (spec.affected.matches(facts) != rules::Match::Yes) {
                    continue;
                }
                if (permittedPlayerOf(game, spec, host, owner, forPlayerId) != forPlayerId) {
                    continue; // `MayPlayPlayer$`: the permission is another player's
                }
                if (spec.flashback && spec.altCost.isEmpty() && !canFlashbackForManaCost(library, card)) {
                    continue;
                }
                if (card->getFaceDown() && spec.mayLookPrivate) {
                    // The line itself grants the look: the permitted player sees the face of what they may play. Only
                    // once the selector and MayPlayPlayer$ have accepted the card, so nothing else is revealed.
                    const_cast<Server_Card *>(card)->addMayLookFaceDown(forPlayerId);
                }
                PlayPermission p;
                p.playerId = forPlayerId;
                p.cardPlayerId = owner->getPlayerId();
                p.zone = zone;
                p.cardId = card->getId();
                p.sourcePlayerId = host->getPlayerId();
                p.sourceCardId = source->getId();
                p.sourceZone = hostZoneName;
                p.withoutManaCost = spec.withoutManaCost;
                p.ignoreColor = spec.ignoreColor;
                p.ignoreType = spec.ignoreType;
                p.exileAfter = spec.exileAfter;
                p.withFlash = spec.withFlash;
                p.castMode = spec.castMode;
                if (group > 0) {
                    // LIVE-LIMIT: derived (ThisTurn, grouped), never stored in grants: the caller records the
                    // card as a member of the group and appends the offer to its answer.
                    p.duration = PlayDuration::ThisTurn;
                    p.epoch = epoch;
                    p.limitGroup = group;
                    p.card = const_cast<Server_Card *>(card);
                    p.cardZoneChanges = card->getZoneChanges();
                    fresh.append(p);
                } else {
                    p.duration = PlayDuration::WhileSource;
                    out.append(p);
                }
            }
        }
    }
}

void addStaticPermissions(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const QList<Server_Player *> &players,
                          int forPlayerId,
                          QList<PlayPermission> &out)
{
    Server_Player *forPlayer = nullptr;
    for (Server_Player *p : players) {
        if (p->getPlayerId() == forPlayerId) {
            forPlayer = p;
        }
    }
    if (!forPlayer) {
        return;
    }
    PlayPermissionBook &book = game->getPlayBook();
    // R6a: MayPlay statics other permanents grant (`AddStaticAbility$`), read for each receiver as its own.
    const StaticGrants playGrants(game, library, false, false, true);
    // A static grants to the controller of its host (the player whose battlefield it is on, else the owner), unless
    // `MayPlayPlayer$` names someone else: then the hosts of every player are read.
    for (Server_Player *host : players) {
        for (const QString &hostZoneName : {QString(ZoneNames::TABLE), QString(ZoneNames::GRAVE),
                                            QString(ZoneNames::EXILE), QString(ZoneNames::DECK)}) {
            const Server_CardZone *hostZone = host->getZones().value(hostZoneName, nullptr);
            if (!hostZone) {
                continue;
            }
            // PHASING: a phased-out permanent is treated as though it doesn't exist, so its static grants nothing
            // (CR 702.26b). The battlefield walk goes through permanentsOf.
            QList<Server_Card *> hosts =
                hostZoneName == ZoneNames::TABLE ? permanentsOf(host) : hostZone->getCards();
            if (hostZoneName == ZoneNames::DECK) {
                // Only the top card of a library hosts anything, and only where everyone can see it.
                if (hosts.isEmpty() || !hostZone->getAlwaysRevealTopCard()) {
                    continue;
                }
                hosts = {hosts.first()};
            }
            for (const Server_Card *source : hosts) {
                if (source->getFaceDown()) {
                    continue;
                }
                const rules::CardFace *printed = printedFaceOf(library, source);
                if (!printed) {
                    continue;
                }
                const rules::CardFace *face = faceOf(library, source);
                if (!face) {
                    continue;
                }
                std::shared_ptr<const rules::BoardView>
                    board; // built only for a gated or X-using static, once per host
                auto ensureBoard = [&]() -> const rules::BoardView & {
                    if (!board) {
                        board =
                            buildBoardShared(players, library, host, source, anyTypeChangingStatic(players, library));
                    }
                    return *board;
                };
                // R6a: @p svarFace holds the line's SVars (the host's own face, or the grantor's for a granted line);
                // @p grantSvar names the granted line, empty for a printed one.
                auto handleStatic = [&](const rules::CardFace &svarFace, const rules::ScriptAbility &ability, int si,
                                        const QString &grantSvar) {
                    if (ability.api != QLatin1String("Continuous") ||
                        (!ability.has(QStringLiteral("MayPlay")) && !ability.has(QStringLiteral("AddKeyword")))) {
                        return;
                    }
                    if (host != forPlayer && !ability.has(QStringLiteral("MayPlayPlayer"))) {
                        return; // another player's static is no business of this one's unless it names a player
                    }
                    // "You" is the zone holder (the card's owner); the static's "you" is its controller. They coincide
                    // for a Dig from your own library.
                    rules::PlayPermissionStatic spec = rules::PlayPermissionStatic::parse(ability);
                    if (!spec.isSupported() || !hostZoneMatches(spec.effectZone, hostZoneName) ||
                        (host != forPlayer && spec.who == rules::PlayPermissionStatic::Who::You)) {
                        return;
                    }
                    if (spec.affected.usesX()) {
                        // VALID-TAIL: `cmcLEX` reads SVar X from the host's own script (Maralen, Fae Ascendant).
                        const rules::CountExpr expr =
                            rules::CountExpr::parseAmount(QStringLiteral("X"), svarFace.svars);
                        const std::optional<int> x = expr.isSupported() ? expr.evaluate(ensureBoard()) : std::nullopt;
                        if (!x) {
                            return; // X can't be worked out from the board right now: nothing to offer
                        }
                        spec.affected.bindX(*x);
                    }
                    if (spec.condition.conditional && spec.condition.evaluate(spec.condition.measure(
                                                          ensureBoard(), svarFace.svars)) != rules::Match::Yes) {
                        // A gated permission lists nothing while the gate fails, and nothing while it can't be told.
                        return;
                    }
                    // LIVE-LIMIT: `MayPlayLimit$ N` shares one group id across every card this static matches, stable
                    // for the rest of the turn (see PlayPermissionBook::liveLimitGroup); once its N plays are spent,
                    // nothing more is offered for the rest of the turn.
                    int group = 0;
                    if (spec.limit > 0) {
                        const QString key =
                            (grantSvar.isEmpty()
                                 ? QStringLiteral("%1/%2/%3/%4").arg(host->getPlayerId()).arg(source->getId()).arg(si)
                                 : QStringLiteral("%1/%2/g:%3/%4")
                                       .arg(host->getPlayerId())
                                       .arg(source->getId())
                                       .arg(grantSvar))
                                .arg(spec.who == rules::PlayPermissionStatic::Who::You ? -1 : forPlayerId);
                        group = book.liveLimitGroup(key, spec.limit);
                        if (book.liveLimitSpent(group)) {
                            return;
                        }
                    }
                    QList<PlayPermission> freshForGroup;
                    collectCandidates(game, library, players, host, source, hostZoneName, spec, group, out,
                                      freshForGroup, forPlayerId);
                    if (group > 0) {
                        out.append(book.liveLimitOffers(group, freshForGroup));
                    }
                };
                // R6a: liveStaticsOf adds a Station line's grants while its threshold holds (Exploration Broodship);
                // a Station permanent is on the battlefield, so the other zones keep the plain printed list.
                const bool onTable = hostZoneName == ZoneNames::TABLE;
                const QList<rules::ScriptAbility> live = onTable ? liveStaticsOf(source, *face) : face->statics;
                for (int si = 0; si < live.size(); ++si) {
                    handleStatic(*face, live[si], si, {});
                }
                // R6a: AddStaticAbility$ MayPlay lines other permanents grant this one, and (t8-1036) the
                // `staticAbilities$` MayPlay line an Animate gave a card kept in exile (Monk Class).
                if ((onTable || hostZoneName == ZoneNames::EXILE) && !playGrants.empty()) {
                    for (const GrantedStatic &granted : playGrants.of(source)) {
                        if (!granted.uncertain && granted.face) {
                            handleStatic(*granted.face, granted.ability, -1, granted.svar);
                        }
                    }
                }
            }
        }
    }
}

/// MAYPLAY-LIVE: the permissions of the Effects in force whose `MayPlay$` static names a whole zone ("until end of
/// turn, you may play cards from your graveyard"). Judged from the board each time, like a printed static, so a card
/// that arrives later is covered; the effect's own duration, pruning and undo end it.
void addEffectPermissions(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const QList<Server_Player *> &players,
                          int forPlayerId,
                          QList<PlayPermission> &out)
{
    if (game->getEffectStatics().isEmpty()) {
        return;
    }
    PlayPermissionBook &book = game->getPlayBook();
    for (const EffectStaticSource &effect : effectStaticSources(game, library)) {
        if (!effect.controller || !effect.ability.has(QStringLiteral("MayPlay")) || !effect.card || !effect.face ||
            (effect.controller->getPlayerId() != forPlayerId && !effect.ability.has(QStringLiteral("MayPlayPlayer")))) {
            continue;
        }
        rules::PlayPermissionStatic spec = rules::PlayPermissionStatic::parse(effect.ability);
        if (!spec.isSupported() ||
            (effect.controller->getPlayerId() != forPlayerId && spec.who == rules::PlayPermissionStatic::Who::You)) {
            continue;
        }
        const Server_CardZone *sourceZone = effect.card->getZone();
        const QString sourceZoneName = sourceZone ? sourceZone->getName() : QString();
        std::shared_ptr<const rules::BoardView> board;
        auto ensureBoard = [&]() -> const rules::BoardView & {
            if (!board) {
                board = buildBoardShared(players, library, effect.controller, effect.card,
                                         anyTypeChangingStatic(players, library));
            }
            return *board;
        };
        if (spec.affected.usesX()) {
            if (effect.chosenNumber && spec.affected.readsChosenNumber(effect.face->svars)) {
                // `Card.cmcLTX` with `X:Count$ChosenNumber`: the number this Effect stamped.
                spec.affected.bindX(*effect.chosenNumber);
            } else {
                const rules::CountExpr expr = rules::CountExpr::parseAmount(spec.affected.xVar, effect.face->svars);
                const std::optional<int> x = expr.isSupported() ? expr.evaluate(ensureBoard()) : std::nullopt;
                if (!x) {
                    continue;
                }
                spec.affected.bindX(*x);
            }
        }
        if (spec.condition.conditional &&
            spec.condition.evaluate(spec.condition.measure(ensureBoard(), effect.face->svars)) != rules::Match::Yes) {
            continue;
        }
        int group = 0;
        if (spec.limit > 0) {
            // One group per effect line: the card, when it was made and what the line says never repeat in a turn.
            const QString key = QStringLiteral("fx/%1/%2/%3/%4/%5")
                                    .arg(effect.controller->getPlayerId())
                                    .arg(effect.card->getId())
                                    .arg(effect.timestamp)
                                    .arg(qHash(effect.ability.param(QStringLiteral("Affected")) +
                                               effect.ability.param(QStringLiteral("Description"))))
                                    .arg(spec.who == rules::PlayPermissionStatic::Who::You ? -1 : forPlayerId);
            group = book.liveLimitGroup(key, spec.limit);
            if (book.liveLimitSpent(group)) {
                continue;
            }
        }
        QList<PlayPermission> fresh;
        collectCandidates(game, library, players, effect.controller, effect.card, sourceZoneName, spec, group, out,
                          fresh, forPlayerId, &effect);
        if (group > 0) {
            out.append(book.liveLimitOffers(group, fresh));
        }
    }
}

/// CASTABLE-REASON: the casts from the player's own exile and graveyard that a keyword or a mark on the card allows
/// right now, by the same reads the payment prices them with (server_mana.cpp). Listed for the client only: they are
/// not in playPermissionsOf, which also drives spend offers and the Aftermath check. A card that already has a
/// permission is skipped, so its own reason stays.
void addKeywordCasts(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     int playerId,
                     const QList<PlayPermission> &have,
                     QList<PlayPermission> &out)
{
    Server_AbstractPlayer *player = game->getPlayer(playerId);
    if (!player) {
        return;
    }
    const auto listed = [&](const QString &zone, int cardId) {
        const auto same = [&](const PlayPermission &p) {
            return p.cardPlayerId == playerId && p.zone == zone && p.cardId == cardId;
        };
        return std::any_of(have.cbegin(), have.cend(), same) || std::any_of(out.cbegin(), out.cend(), same);
    };
    const auto add = [&](const QString &zone, const Server_Card *card, PlayReason reason) {
        PlayPermission p;
        p.playerId = playerId;
        p.cardPlayerId = playerId;
        p.zone = zone;
        p.cardId = card->getId();
        p.sourcePlayerId = -1;
        p.sourceCardId = -1;
        p.duration = PlayDuration::WhileSource;
        p.reason = reason;
        out.append(p);
    };
    const auto faceFor = [&](const Server_Card *card) -> const rules::CardFace * {
        const FaceChoice choice = chooseFace(library, card);
        return choice ? &choice.script->faces[choice.face] : nullptr;
    };
    // Whether the pick of a graveyard keyword can be paid from the zone @p from: @p exclude is not counted.
    const auto pickAvailable = [&](const rules::AltCostPick &pick, const QString &from, const Server_Card *exclude) {
        const Server_CardZone *zone = player->getZones().value(from, nullptr);
        int found = 0;
        for (const Server_Card *c : zone ? zone->getCards() : QList<Server_Card *>()) {
            if (c != exclude && pick.accepts(factsOf(library, c, true))) {
                ++found;
            }
        }
        return found >= pick.count;
    };

    if (const Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE, nullptr)) {
        const bool myMain = game->getActivePlayer() == playerId &&
                            (game->getActivePhase() == 3 || game->getActivePhase() == 9) &&
                            game->getStackOrder().isEmpty();
        for (const Server_Card *card : exile->getCards()) {
            if (listed(ZoneNames::EXILE, card->getId())) {
                continue;
            }
            if (card->getAnnotation() == QLatin1String("On an adventure")) {
                add(ZoneNames::EXILE, card, PlayReason::Adventure);
            } else if (card->getForetoldEpoch() >= 0 && card->getForetoldEpoch() < game->getTurnEpoch()) {
                // CR 702.143a: not in the turn it was foretold; a granted foretell cost counts like the keyword.
                const rules::CardFace *face = faceFor(card);
                if ((face && rules::AltCastSpec::firstSupported(*face, rules::AltCastSpec::Foretell).kind !=
                                 rules::AltCastSpec::None) ||
                    !card->getForetoldGrantedCost().isEmpty()) {
                    add(ZoneNames::EXILE, card, PlayReason::Foretell);
                }
            } else if (card->getPlottedEpoch() >= 0 && card->getPlottedEpoch() < game->getTurnEpoch() && myMain) {
                // CR 702.170d: a later turn, in the owner's main phase with an empty stack.
                add(ZoneNames::EXILE, card, PlayReason::Plot);
            }
        }
    }

    if (const Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE, nullptr)) {
        using Alt = rules::AltCastSpec;
        for (const Server_Card *card : grave->getCards()) {
            const rules::CardFace *face = listed(ZoneNames::GRAVE, card->getId()) ? nullptr : faceFor(card);
            if (!face) {
                continue;
            }
            const auto printed = [&](Alt::Kind kind) { return Alt::firstSupported(*face, kind); };
            const auto granted = [&](Alt::Kind kind) { return grantedGraveyardAltOf(game, library, card, kind); };
            const auto has = [](const Alt &alt) { return alt.kind != Alt::None; };
            rules::AltCostPick pick;
            if (has(printed(Alt::Flashback))) {
                add(ZoneNames::GRAVE, card, PlayReason::Flashback);
            } else if (const Alt escape = has(printed(Alt::Escape)) ? printed(Alt::Escape) : granted(Alt::Escape);
                       has(escape)) {
                // The other cards the cost exiles must be there (CR 702.138).
                if (rules::escapeExilePick(escape, pick) && pickAvailable(pick, ZoneNames::GRAVE, card)) {
                    add(ZoneNames::GRAVE, card, PlayReason::Escape);
                }
            } else if (const Alt jump =
                           has(printed(Alt::JumpStart)) ? printed(Alt::JumpStart) : granted(Alt::JumpStart);
                       has(jump)) {
                if (rules::graveyardKeywordPick(jump, pick) && pickAvailable(pick, ZoneNames::HAND, nullptr)) {
                    add(ZoneNames::GRAVE, card, PlayReason::JumpStart);
                }
            } else if (has(printed(Alt::Retrace))) {
                // Listed without checking for a land in hand: the play state is sent to every player, and whether the
                // owner holds a land is hidden information.
                add(ZoneNames::GRAVE, card, PlayReason::Retrace);
            } else if (has(printed(Alt::Harmonize)) || has(granted(Alt::Harmonize))) {
                add(ZoneNames::GRAVE, card, PlayReason::Harmonize);
            } else if (has(printed(Alt::Mayhem)) && game->getTurnHistory() &&
                       game->getTurnHistory()->wasDiscarded(card->getSerial())) {
                add(ZoneNames::GRAVE, card, PlayReason::Mayhem);
            }
        }
    }
}

// A PlayDuration without its own case here doesn't compile, in a release build either: a value the protocol doesn't
// have aborts a debug server and is dropped by the clients.
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic error "-Wswitch"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(error : 4062)
#endif
/// The protocol's value for @p duration.
ServerInfo_PlayPermission::Duration protoDuration(PlayDuration duration)
{
    switch (duration) { // no default: see above
        case PlayDuration::ThisTurn:
            return ServerInfo_PlayPermission::THIS_TURN;
        case PlayDuration::UntilYourNextTurn:
            return ServerInfo_PlayPermission::UNTIL_YOUR_NEXT_TURN;
        case PlayDuration::WhileSource:
            return ServerInfo_PlayPermission::WHILE_SOURCE;
        case PlayDuration::UntilEndOfYourNextTurn:
            return ServerInfo_PlayPermission::UNTIL_END_OF_YOUR_NEXT_TURN;
        case PlayDuration::UntilYourNextEndStep:
            return ServerInfo_PlayPermission::UNTIL_YOUR_NEXT_END_STEP;
        case PlayDuration::UntilEndOfCombatOfYourNextTurn:
            return ServerInfo_PlayPermission::UNTIL_END_OF_COMBAT_OF_YOUR_NEXT_TURN;
    }
    return ServerInfo_PlayPermission::THIS_TURN; // not reached: every PlayDuration has a case
}
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

ServerInfo_PlayState stateOf(Server_Game *game, const rules::CardScriptLibrary &library, int playerId)
{
    ServerInfo_PlayState state;
    const auto history = game->getTurnHistory();
    state.set_lands_played(history ? history->landPlays.value(playerId, 0) : 0);
    state.set_max_land_plays(maxLandPlays(game, playerId));
    QSet<QString> listed; // a card in two limited groups is still listed once
    QList<PlayPermission> permissions = playPermissionsOf(game, library, playerId);
    if (game->getAutomateCardEffects()) {
        QList<PlayPermission> keyword;
        addKeywordCasts(game, library, playerId, permissions, keyword);
        permissions.append(keyword);
    }
    for (const PlayPermission &p : permissions) {
        const QString key = QStringLiteral("%1/%2/%3/%4/%5")
                                .arg(p.cardPlayerId)
                                .arg(p.zone)
                                .arg(p.cardId)
                                .arg(p.sourcePlayerId)
                                .arg(p.sourceCardId);
        if (listed.contains(key)) {
            continue;
        }
        listed.insert(key);
        auto *out = state.add_permissions();
        out->set_card_player_id(p.cardPlayerId);
        out->set_zone(p.zone.toStdString());
        out->set_card_id(p.cardId);
        out->set_source_player_id(p.sourcePlayerId);
        out->set_source_card_id(p.sourceCardId);
        out->set_duration(protoDuration(p.duration));
        out->set_reason(static_cast<ServerInfo_PlayPermission::Reason>(p.reason));
    }
    return state;
}
} // namespace

void PlayPermissionBook::remove(const PlayPermission &grant)
{
    for (int i = grants.size() - 1; i >= 0; --i) {
        if (samePlayPermission(grants[i], grant)) {
            grants.removeAt(i);
        }
    }
}

void PlayPermissionBook::add(const PlayPermission &grant)
{
    for (PlayPermission &existing : grants) {
        if (samePlayPermission(existing, grant) && (existing.limitGroup > 0) == (grant.limitGroup > 0) &&
            (grant.limitGroup == 0 || existing.limitGroup == grant.limitGroup)) {
            existing = grant;
            return;
        }
    }
    grants.append(grant);
}

void PlayPermissionBook::pruneExpired(Server_Game *game)
{
    noteSpendCasts();
    const int epoch = game->getTurnHistoryEpoch();
    const bool turnBegan = epoch != lastEpoch;
    lastEpoch = epoch;
    if (turnBegan) {
        // LIVE-LIMIT: a per-turn budget starts over. Stored groups that outlive the turn keep their limit; the
        // rest are dropped with their group.
        liveGroups.clear();
        limitMembers.clear();
        QSet<int> stillUsed;
        for (const PlayPermission &g : grants) {
            if (g.limitGroup > 0) {
                stillUsed.insert(g.limitGroup);
            }
        }
        for (auto it = limitBudget.begin(); it != limitBudget.end();) {
            if (!stillUsed.contains(it.key())) {
                it = limitBudget.erase(it);
            } else {
                ++it;
            }
        }
    }
    // LIVE-LIMIT: every card a group has offered is recorded (from the grant, or found by id when a restored grant
    // carries no card), so a later play, or its undo, can be seen.
    for (const PlayPermission &g : grants) {
        if (g.limitGroup <= 0) {
            continue;
        }
        const Server_Card *card = qobject_cast<const Server_Card *>(g.card.data());
        if (!card) {
            card = findCard(game, g.cardPlayerId, g.zone, g.cardId);
        }
        if (!card) {
            continue;
        }
        QList<LimitMember> &members = limitMembers[g.limitGroup];
        const bool known = std::any_of(members.cbegin(), members.cend(),
                                       [card](const LimitMember &member) { return member.card.data() == card; });
        if (!known) {
            members.append({QPointer<QObject>(const_cast<Server_Card *>(card)), g.zone,
                            g.cardZoneChanges >= 0 ? g.cardZoneChanges : card->getZoneChanges()});
        }
    }
    // LIVE-LIMIT: a member that is on the stack or the battlefield has been played, and so has one that left the
    // zone it was offered from and came back (a resolved spell, a destroyed permanent). A slot stays spent for the
    // turn: only a cast actually taken back (giveBackLimit) gives it back. A card that came back from the library
    // (a mill redone after its undo, or milled again) is a fresh object put into the zone, not a played card.
    const auto history = game->getTurnHistory();
    for (auto it = limitMembers.begin(); it != limitMembers.end(); ++it) {
        for (LimitMember &member : it.value()) {
            const auto *card = qobject_cast<const Server_Card *>(member.card.data());
            const Server_CardZone *zone = card ? card->getZone() : nullptr;
            if (!zone) {
                continue;
            }
            if (zone->getName() == ZoneNames::STACK || zone->getName() == ZoneNames::TABLE) {
                member.spent = true;
                continue;
            }
            if (zone->getName() == member.zone && member.zoneChanges >= 0 &&
                card->getZoneChanges() != member.zoneChanges) {
                const bool milledAgain = history && !history->movesTruncated &&
                                         history->entered.value(card->getSerial()) == QLatin1String(ZoneNames::DECK);
                if (!milledAgain) {
                    member.spent = true;
                }
            }
        }
    }
    // A grant whose card has been played is dropped; the member stays recorded so the play still counts. A group
    // with no play left drops everything it still holds.
    QSet<const QObject *> spentCards;
    for (const QList<LimitMember> &members : limitMembers) {
        for (const LimitMember &member : members) {
            if (member.spent) {
                spentCards.insert(member.card.data());
            }
        }
    }
    QSet<int> exhausted;
    for (auto it = limitBudget.cbegin(); it != limitBudget.cend(); ++it) {
        if (spentInLimitGroup(it.key()) >= it.value()) {
            exhausted.insert(it.key());
        }
    }
    QList<PlayPermission> kept;
    for (PlayPermission g : grants) {
        if (g.limitGroup > 0 && (spentCards.contains(g.card.data()) || exhausted.contains(g.limitGroup))) {
            continue;
        }
        if (g.duration == PlayDuration::UntilEndOfYourNextTurn && turnBegan && g.epoch != epoch) {
            if (g.started) {
                continue; // the permitted player's turn that began after the grant has ended
            }
            g.started = game->getActivePlayer() == g.playerId;
        }
        if (g.duration == PlayDuration::UntilYourNextEndStep) {
            // Judged from the turn counter and the phase alone, so a turn nobody read permissions in still counts. A
            // turn that ended without an end step (skipped) ends it too.
            if (epoch > g.lapseEpoch) {
                continue;
            }
            if (epoch == g.lapseEpoch) {
                if (game->getActivePlayer() == g.playerId) {
                    if (game->getActivePhase() >= kEndStepPhase) {
                        continue;
                    }
                } else {
                    // Not their turn though one was expected (an extra or skipped turn came in): look again from here.
                    const int ahead = turnsUntilTurnOf(game, g.playerId);
                    if (ahead == 0) {
                        continue;
                    }
                    g.lapseEpoch = epoch + ahead;
                }
            }
        }
        if (g.duration == PlayDuration::UntilEndOfCombatOfYourNextTurn) {
            // Judged from the turn counter and the phase alone, so a turn nobody read permissions in still counts.
            if (epoch > g.lapseEpoch) {
                continue; // the turn it was to end in has passed (its combat was never read)
            }
            if (epoch == g.lapseEpoch) {
                if (game->getActivePlayer() == g.playerId) {
                    if (game->getActivePhase() > combat::LAST_PHASE) {
                        continue; // the combat of that turn is over
                    }
                } else {
                    // Not their turn though one was expected (an extra or skipped turn came in): look again from here.
                    const int ahead = turnsUntilTurnOf(game, g.playerId);
                    if (ahead == 0) {
                        continue;
                    }
                    g.lapseEpoch = epoch + ahead;
                }
            }
        }
        if (g.duration == PlayDuration::ThisTurn && g.epoch != epoch) {
            continue;
        }
        if (g.duration == PlayDuration::UntilYourNextTurn && turnBegan && g.epoch != epoch &&
            game->getActivePlayer() == g.playerId) {
            continue;
        }
        if (!findCard(game, g.cardPlayerId, g.zone, g.cardId)) {
            continue; // the card left the zone: the permission went with it
        }
        if (const auto *granted = qobject_cast<const Server_Card *>(g.card.data());
            granted && g.cardZoneChanges >= 0 && granted->getZoneChanges() != g.cardZoneChanges) {
            continue; // it left and came back: a new object (CR 400.7)
        }
        if (g.sourceZoneChanges >= 0) {
            const auto *source = qobject_cast<const Server_Card *>(g.source.data());
            if (!source || source->getZoneChanges() != g.sourceZoneChanges) {
                continue;
            }
        }
        if (g.duration == PlayDuration::WhileSource && g.sourceCardId >= 0 &&
            !findCard(game, g.sourcePlayerId, g.sourceZone, g.sourceCardId)) {
            continue;
        }
        kept.append(g);
    }
    grants = kept;
}

void PlayPermissionBook::setSpendOffers(Server_Game *game, int playerId, const QList<PlayPermission> &permissions)
{
    spendOffers.removeIf([playerId](const SpendAllowance &a) { return a.playerId == playerId; });
    exileOffers.removeIf([playerId](const SpendAllowance &a) { return a.playerId == playerId; });
    // A card that may also be cast another way is left out: which permission a cast used is the player's to say.
    QHash<const Server_Card *, bool> onlyExiling;
    for (const PlayPermission &p : permissions) {
        if (const Server_Card *card = findCard(game, p.cardPlayerId, p.zone, p.cardId)) {
            onlyExiling[card] = onlyExiling.value(card, true) && p.exileAfter;
        }
    }
    for (auto it = onlyExiling.cbegin(); it != onlyExiling.cend(); ++it) {
        if (it.value() && !hasEscape(game, it.key())) {
            exileOffers.append({playerId, it.key()->getZone()->getName(), const_cast<Server_Card *>(it.key()),
                                it.key()->getZoneChanges(), false});
        }
    }
    for (const PlayPermission &p : permissions) {
        if (const Server_Card *card = findCard(game, p.cardPlayerId, p.zone, p.cardId)) {
            spendOffers.append({p.playerId, p.zone, const_cast<Server_Card *>(card), card->getZoneChanges(),
                                p.ignoreType, p.ignoreColor || p.ignoreType, p.withFlash, p.altManaCost, p.castMode});
        }
    }
}

void PlayPermissionBook::noteSpendCasts()
{
    auto isItsSpell = [](const SpendAllowance &a) {
        const auto *card = qobject_cast<const Server_Card *>(a.card.data());
        return card && card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
               card->getCastFromZone() == a.zone && card->getZoneChanges() == a.zoneChanges + 1;
    };
    exileOffers.removeIf([&](const SpendAllowance &a) {
        auto *card = qobject_cast<Server_Card *>(a.card.data());
        if (isItsSpell(a) && card->getZone()->getPlayer()->getPlayerId() == a.playerId) {
            card->setExileInsteadOfGrave(true);
            return true;
        }
        return !card;
    });
    castSpends.removeIf([&](const SpendAllowance &a) { return !isItsSpell(a); });
    spendOffers.removeIf([&](const SpendAllowance &a) {
        if (isItsSpell(a)) {
            castSpends.append(a);
            return true;
        }
        return a.card.isNull();
    });
}

rules::ManaConversion PlayPermissionBook::castSpendOf(int playerId, const Server_Card *spell) const
{
    rules::ManaConversion conversion;
    for (const SpendAllowance &a : castSpends) {
        if (a.playerId == playerId && a.card == spell && a.convert) {
            a.anyType ? conversion.allowAnyType() : conversion.allowAnyColor();
        }
    }
    return conversion;
}

bool PlayPermissionBook::castFlashOf(int playerId, const Server_Card *spell) const
{
    return std::any_of(castSpends.cbegin(), castSpends.cend(),
                       [&](const SpendAllowance &a) { return a.playerId == playerId && a.card == spell && a.flash; });
}

QString PlayPermissionBook::castAltManaOf(int playerId, const Server_Card *spell) const
{
    for (const SpendAllowance &a : castSpends) {
        if (a.playerId == playerId && a.card == spell && !a.altManaCost.isEmpty()) {
            return a.altManaCost;
        }
    }
    // The cast may not have been noted yet (nothing pruned since): judge the outstanding offer the same way.
    for (const SpendAllowance &a : spendOffers) {
        const auto *card = qobject_cast<const Server_Card *>(a.card.data());
        if (a.playerId == playerId && card == spell && !a.altManaCost.isEmpty() && card->getZone() &&
            card->getZone()->getName() == QLatin1String(ZoneNames::STACK) && card->getCastFromZone() == a.zone &&
            card->getZoneChanges() == a.zoneChanges + 1) {
            return a.altManaCost;
        }
    }
    return {};
}

QString PlayPermissionBook::castModeOf(int playerId, const Server_Card *spell) const
{
    for (const SpendAllowance &a : castSpends) {
        if (a.playerId == playerId && a.card == spell && !a.castMode.isEmpty()) {
            return a.castMode;
        }
    }
    // The cast may not have been noted yet (nothing pruned since): judge the outstanding offer the same way.
    for (const SpendAllowance &a : spendOffers) {
        const auto *card = qobject_cast<const Server_Card *>(a.card.data());
        if (a.playerId == playerId && card == spell && !a.castMode.isEmpty() && card->getZone() &&
            card->getZone()->getName() == QLatin1String(ZoneNames::STACK) && card->getCastFromZone() == a.zone &&
            card->getZoneChanges() == a.zoneChanges + 1) {
            return a.castMode;
        }
    }
    return {};
}

bool PlayPermissionBook::castPermittedOf(int playerId, const Server_Card *spell) const
{
    if (!spell) {
        return false;
    }
    const Server_CardZone *zone = spell->getZone();
    if (!zone) {
        return false;
    }
    if (zone->getName() == QLatin1String(ZoneNames::STACK)) {
        const QString fromZone = spell->getCastFromZone();
        for (const SpendAllowance &a : castSpends) {
            if (a.playerId == playerId && a.card == spell && a.zone == fromZone &&
                spell->getZoneChanges() == a.zoneChanges + 1) {
                return true;
            }
        }
        // The cast may not have been noted yet (nothing pruned since): judge the outstanding offer the same way.
        for (const SpendAllowance &a : spendOffers) {
            if (a.playerId == playerId && a.card == spell && a.zone == fromZone &&
                spell->getZoneChanges() == a.zoneChanges + 1) {
                return true;
            }
        }
        return false;
    }
    // Cost preview of a card still in its origin zone: a pending offer matches at its current zone-change count.
    for (const SpendAllowance &a : spendOffers) {
        if (a.playerId == playerId && a.card == spell && a.zone == zone->getName() &&
            spell->getZoneChanges() == a.zoneChanges) {
            return true;
        }
    }
    return false;
}

bool castFlashThroughPriceOnlyStatic(Server_Game *game,
                                     const rules::CardScriptLibrary &library,
                                     int casterId,
                                     const Server_Card *spell)
{
    if (!game->getAutomateCardEffects() || !spell || !spell->getZone()) {
        return false;
    }
    const QList<Server_Player *> players = livePlayers(game);
    const QString spellZone = spell->getZone()->getName();
    // On the stack the zone's player is the caster, not necessarily the owner: read the owner from the card.
    const Server_Player *owner = qobject_cast<const Server_Player *>(spell->getZone()->getPlayer());
    if (spellZone == ZoneNames::STACK && spell->getOwnerPlayerId() >= 0) {
        owner = qobject_cast<const Server_Player *>(game->getPlayer(spell->getOwnerPlayerId()));
    }
    if (!owner) {
        return false;
    }
    // Where the spell is cast from: its own zone, or the zone it was put on the stack from.
    const QString originZone = spellZone == ZoneNames::STACK ? spell->getCastFromZone() : spellZone;
    // A price-only line (`MayPlayDontGrantZonePermissions$`) lists no permission, so the flash it names is read here,
    // from the lines of the battlefield and of the spell itself. Nothing is stored: it ends with the host.
    auto grants = [&](Server_Player *host, const Server_Card *source, const QString &hostZoneName) {
        if (source->getFaceDown()) {
            return false;
        }
        const rules::CardFace *face = faceOf(library, source);
        if (!face) {
            return false;
        }
        for (const rules::ScriptAbility &ability : face->statics) {
            if (ability.api != QLatin1String("Continuous") || !ability.has(QStringLiteral("MayPlay")) ||
                !ability.has(QStringLiteral("MayPlayWithFlash"))) {
                continue;
            }
            rules::PlayPermissionStatic spec = rules::PlayPermissionStatic::parse(ability);
            if (!spec.present || !spec.reasons.isEmpty() || !spec.costOnly || !spec.withFlash ||
                // A line on the spell itself with no EffectZone$ is read from wherever the card is cast from.
                (!(source == spell && !ability.has(QStringLiteral("EffectZone"))) &&
                 !hostZoneMatches(spec.effectZone, hostZoneName)) ||
                permittedPlayerOf(game, spec, host, owner, casterId) != casterId) {
                continue;
            }
            // The zone the spell is cast from (on the stack: the zone it was cast from; unrecorded means no check).
            if (!spec.zone.isEmpty() && !originZone.isEmpty()) {
                bool covered = false;
                for (const QString &word : spec.zone.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                    const QString trimmed = word.trimmed();
                    const QString name = trimmed == QLatin1String("Hand")      ? QString(ZoneNames::HAND)
                                         : trimmed == QLatin1String("Command") ? QString(ZoneNames::COMMAND)
                                                                               : zoneNameFor(trimmed);
                    covered = covered || name == originZone;
                }
                if (!covered) {
                    continue;
                }
            }
            if (spec.affected.usesX()) {
                continue; // not worked out here: no flash is granted on a number this reader does not have
            }
            const std::shared_ptr<const rules::BoardView> board =
                buildBoardShared(players, library, host, source, anyTypeChangingStatic(players, library));
            if (spec.condition.conditional &&
                spec.condition.evaluate(spec.condition.measure(*board, face->svars)) != rules::Match::Yes) {
                continue;
            }
            rules::CardFacts facts =
                factsOf(library, spell, casterId == host->getPlayerId(), spell == source, false, source);
            facts.ownerKnown = true;
            facts.youOwn = owner == host;
            facts.offBattlefield = spellZone != ZoneNames::TABLE;
            if (spec.affected.matches(facts) == rules::Match::Yes) {
                return true;
            }
        }
        return false;
    };
    for (Server_Player *host : players) {
        for (const Server_Card *source : permanentsOf(host)) {
            if (grants(host, source, ZoneNames::TABLE)) {
                return true;
            }
        }
    }
    if (spellZone != ZoneNames::TABLE) {
        return grants(const_cast<Server_Player *>(owner), spell, originZone);
    }
    return false;
}

bool castFlashThroughPermission(Server_Game *game, int casterId, const Server_Card *spell)
{
    if (!game->getAutomateCardEffects() || !spell) {
        return false;
    }
    PlayPermissionBook &book = game->getPlayBook();
    book.pruneExpired(game);
    return book.castFlashOf(casterId, spell);
}

int PlayPermissionBook::spentInLimitGroup(int group) const
{
    int spent = 0;
    for (const LimitMember &member : limitMembers.value(group)) {
        spent += member.spent ? 1 : 0;
    }
    return spent;
}

int PlayPermissionBook::liveLimitGroup(const QString &key, int limit)
{
    auto it = liveGroups.find(key);
    const int id = it != liveGroups.end() ? it.value() : (liveGroups[key] = newLimitGroup(limit));
    limitBudget[id] = limit;
    return id;
}

bool PlayPermissionBook::liveLimitSpent(int group) const
{
    return spentInLimitGroup(group) >= limitBudget.value(group, 1);
}

QList<PlayPermission> PlayPermissionBook::liveLimitOffers(int group, const QList<PlayPermission> &fresh)
{
    QList<PlayPermission> out;
    if (fresh.isEmpty()) {
        return out;
    }
    QList<LimitMember> &members = limitMembers[group];
    for (const PlayPermission &g : fresh) {
        const auto *card = qobject_cast<const Server_Card *>(g.card.data());
        if (card && limitMemberSpent(group, card)) {
            continue; // already played this turn: a fresh offer of it is not listed again
        }
        if (card && std::none_of(members.cbegin(), members.cend(),
                                 [card](const LimitMember &member) { return member.card.data() == card; })) {
            members.append({QPointer<QObject>(const_cast<Server_Card *>(card)), g.zone,
                            g.cardZoneChanges >= 0 ? g.cardZoneChanges : card->getZoneChanges()});
        }
        out.append(g);
    }
    return out;
}

bool PlayPermissionBook::limitMemberSpent(int group, const Server_Card *card) const
{
    for (const LimitMember &member : limitMembers.value(group)) {
        if (member.spent && member.card.data() == card) {
            return true;
        }
    }
    return false;
}

void PlayPermissionBook::giveBackLimit(const Server_Card *card)
{
    if (!card) {
        return;
    }
    for (QList<LimitMember> &members : limitMembers) {
        for (LimitMember &member : members) {
            if (member.card.data() == card) {
                member.spent = false;
                member.zoneChanges = card->getZoneChanges();
            }
        }
    }
}

int maxLandPlays(Server_Game *game, int playerId, const QString &fromZone, const Server_Card *played)
{
    const rules::CardScriptLibrary *library = libraryOf(game);
    if (!library || !game->getAutomateCardEffects()) {
        return 1;
    }
    int extra = 0;
    bool unlimited = false;
    bool forbidden = false; // a CantPlayLand static wins over any number of extra plays
    // The player whose land plays are counted, for a `withMoreLandsThanYou` static (it compares with that player).
    Server_Player *limited = nullptr;
    for (Server_Player *p : livePlayers(game)) {
        if (p->getPlayerId() == playerId) {
            limited = p;
        }
    }
    // The attack record of the player whose land plays are counted, for an `attackedWithCreaturesThisTurn` term (the
    // same record the target legality and the cast restriction read).
    bool limitedAttacked = false;
    if (const auto history = game->getTurnHistory()) {
        limitedAttacked = !history->attackedOpponentsByPlayer.value(playerId).isEmpty();
    }
    // The more-lands answer for @p controller's static: unset when it doesn't ask or the board can't be read, which
    // never restricts.
    auto moreLandsFor = [&](const rules::LandPlayStatic &spec, const Server_Player *controller) -> std::optional<bool> {
        if (!spec.target.moreLandsThanYou || !controller || !limited) {
            return std::nullopt;
        }
        return serverrules::controlsMoreLandsThanYou(*library, limited, controller);
    };
    // The most-permanents answer for a `withMostPermanentInPlay` Player$: whether the counted player leads, which
    // only the board can tell (a tie is not a lead).
    auto mostPermanentsFor = [&](const rules::LandPlayStatic &spec) -> std::optional<bool> {
        if (!spec.target.mostPermanents || !limited) {
            return std::nullopt;
        }
        return serverrules::controlsMostPermanents(limited);
    };
    // A gated static applies only while its condition holds (the board is read only for a gated line).
    auto conditionHolds = [&](const rules::LandPlayStatic &spec, const rules::CardFace &face, Server_Player *controller,
                              const Server_Card *card) -> bool {
        if (!spec.condition.conditional) {
            return true;
        }
        if (!controller || !card) {
            return false;
        }
        const QList<Server_Player *> players = livePlayers(game);
        const std::shared_ptr<const rules::BoardView> shared =
            buildBoardShared(players, *library, controller, card, anyTypeChangingStatic(players, *library));
        // buildBoard already reads yourTurn from the controller's own game; only copy when @p game is a different one.
        if (controller->getGame() == game) {
            return spec.condition.evaluate(spec.condition.measure(*shared, face.svars)) == rules::Match::Yes;
        }
        rules::BoardView board = *shared;
        board.yourTurn = game->getActivePlayer() == controller->getPlayerId();
        return spec.condition.evaluate(spec.condition.measure(board, face.svars)) == rules::Match::Yes;
    };
    // @p commandZone: the card is read from the command zone, so only an `EffectZone$ Command` line applies (and a
    // battlefield card never carries one for this static).
    auto checkCard = [&](Server_Player *controller, const Server_Card *card, bool commandZone) -> bool {
        const bool isController = controller && controller->getPlayerId() == playerId;
        const rules::CardFace *face = faceOf(*library, card);
        if (!face) {
            return false;
        }
        for (const rules::ScriptAbility &ability : liveStaticsOf(card, *face)) {
            const rules::LandPlayStatic spec = rules::LandPlayStatic::parse(ability);
            const bool rememberedPlayer = spec.rememberedPlayer && permanentMemoryOf(card).players.contains(playerId);
            if (!spec.isSupported() || spec.commandZone != commandZone ||
                !conditionHolds(spec, *face, controller, card) ||
                !spec.affects(isController, moreLandsFor(spec, controller), rememberedPlayer, limitedAttacked,
                              mostPermanentsFor(spec))) {
                continue;
            }
            if (spec.filtered) {
                // PLAYED-LAND-FILTER: the forbid names only the lands its selector matches; with no land to judge,
                // or an answer that isn't a plain yes, it forbids nothing.
                if (!played) {
                    continue;
                }
                rules::CardFacts facts = factsOf(*library, played, isController);
                // finishManualPlay judges the land after the move, so it is already on the battlefield and in the
                // NonToken name set: the land must not share a name with itself, only with the other permanents.
                if (played->getZone() && played->getZone()->getName() == ZoneNames::TABLE) {
                    rules::CardFacts::NameRef others = nonTokenNamesExcluding(game, *library, played);
                    others.manaValues = facts.nonTokenNames.manaValues;
                    facts.nonTokenNames = others;
                }
                if (spec.playedFilter.matches(facts) != rules::Match::Yes) {
                    continue;
                }
            }
            if (spec.forbids && spec.appliesFrom(fromZone)) {
                forbidden = true;
            } else if (spec.unlimited) {
                unlimited = true;
            } else {
                extra += spec.extra;
            }
        }
        return false;
    };
    if (BoardEvalCache *cache = activeEvalCache(game, *library)) {
        ensureStaticIndex(*cache);
        for (const BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
            checkCard(ref.player, ref.card, false);
        }
        for (const BoardEvalCache::OffBoardStaticRef &ref : cache->offBoardStaticCards) {
            if (ref.zoneWord == QLatin1String("Command")) {
                checkCard(ref.player, ref.card, true);
            }
        }
    } else {
        for (Server_Player *controller : livePlayers(game)) {
            for (const Server_Card *card : permanentsOf(controller)) {
                if (card->getFaceDown() || card->isOfferedTrigger()) {
                    continue;
                }
                const rules::CardFace *printed = printedFaceOf(*library, card);
                if (!printed || printed->statics.isEmpty()) {
                    continue;
                }
                checkCard(controller, card, false);
            }
            const Server_CardZone *command = controller->getZones().value(ZoneNames::COMMAND, nullptr);
            for (const Server_Card *card : command ? command->getCards() : QList<Server_Card *>()) {
                const rules::CardFace *printed = printedFaceOf(*library, card);
                if (card->getFaceDown() || !printed || printed->statics.isEmpty()) {
                    continue;
                }
                checkCard(controller, card, true);
            }
        }
    }
    // AG3: an Animate's `staticAbilities$` AdjustLandPlays line. The buff is the grant (it ends with its duration, the
    // permanent leaving or the resolve being undone); the line is the animating card's SVar, held by the permanent's
    // controller. A later lose-all-abilities on the permanent drops it.
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.sourceName.isEmpty() || buff.targetCardId < 0) {
            continue;
        }
        const Server_Card *host = findCard(game, buff.targetPlayerId, ZoneNames::TABLE, buff.targetCardId);
        if (!host || host->getFaceDown()) {
            continue;
        }
        const QList<LiveGrantedLine> grantedLines = liveGrantedLines(game, buff, host, GrantedLineKind::Statics);
        if (grantedLines.isEmpty() || !grantedLines.first().certain) {
            continue; // lost, or only maybe kept: never grant a land play on a guess
        }
        const LiveGrantedLine &granted = grantedLines.first();
        const rules::CardScriptLibrary::Lookup lookup = library->find(buff.sourceName);
        if (!lookup) {
            continue;
        }
        const int index = lookup.script->faceIndex(buff.sourceName);
        const rules::CardFace &source = lookup.script->faces[index >= 0 ? index : lookup.face];
        for (const QString &name : granted.lines) {
            if (!source.svars.contains(name)) {
                continue;
            }
            const rules::LandPlayStatic spec = rules::LandPlayStatic::parse(rules::grantedAbilityLine(source, name));
            Server_Player *hostController =
                host->getZone() ? qobject_cast<Server_Player *>(host->getZone()->getPlayer()) : nullptr;
            if (!spec.isSupported() || !conditionHolds(spec, source, hostController, host) ||
                !spec.affects(buff.targetPlayerId == playerId, moreLandsFor(spec, hostController), false,
                              limitedAttacked, mostPermanentsFor(spec))) {
                continue;
            }
            if (spec.forbids && spec.appliesFrom(fromZone)) {
                forbidden = true;
            } else if (spec.unlimited) {
                unlimited = true;
            } else {
                extra += spec.extra;
            }
        }
    }
    // The statics of an Effect lasting this turn ("you may play an additional land this turn").
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, *library)) {
        const rules::LandPlayStatic spec = rules::LandPlayStatic::forEffect(effect.ability, &effect.face->svars);
        const bool rememberedPlayer =
            spec.rememberedPlayer && effect.remembersPlayer && effect.rememberedPlayers.contains(playerId);
        if (!spec.isSupported() || !effect.controller ||
            !conditionHolds(spec, *effect.face, effect.controller, effect.card) ||
            !spec.affects(effect.controller->getPlayerId() == playerId, moreLandsFor(spec, effect.controller),
                          rememberedPlayer, limitedAttacked, mostPermanentsFor(spec))) {
            continue;
        }
        if (spec.namedCardOnly) {
            // The land must carry the name the Effect's spell chose; no card to judge, or no name chosen, never
            // forbids.
            if (!played || effect.chosenName.isEmpty()) {
                continue;
            }
            rules::CardFacts facts = factsOf(*library, played, true);
            facts.sourceChosenKnown = true;
            facts.sourceChosenName = effect.chosenName;
            if (spec.namedCard.matches(facts) != rules::Match::Yes) {
                continue;
            }
        }
        if (spec.forbids && spec.appliesFrom(fromZone)) {
            forbidden = true;
        } else if (spec.unlimited) {
            unlimited = true;
        } else {
            extra += spec.chosenAmount ? effect.chosenNumber.value_or(0) : spec.extra;
        }
    }
    return forbidden ? 0 : unlimited ? kUnlimitedLandPlays : 1 + extra;
}

int endStepEpochFor(Server_Game *game, int playerId)
{
    const int epoch = game->getTurnHistoryEpoch();
    if (game->getActivePlayer() == playerId && game->getActivePhase() < kEndStepPhase) {
        return epoch;
    }
    return epoch + turnsUntilTurnOf(game, playerId); // 0 (nobody left to take it): lapses with this turn
}

int endOfCombatEpochFor(Server_Game *game, int playerId)
{
    const int epoch = game->getTurnHistoryEpoch();
    // This turn's combat has not ended yet: its end of combat step ends the permission.
    if (game->getActivePlayer() == playerId && game->getActivePhase() <= combat::LAST_PHASE) {
        return epoch;
    }
    return epoch + turnsUntilTurnOf(game, playerId); // 0 (nobody left to take it): lapses with this turn
}

bool canFlashbackForManaCost(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (const rules::CardFace *face = faceOf(library, card)) {
        return rules::hasPayableManaCost(face->manaCost);
    }
    if (const auto split = splitAwayFromStack(library, card)) {
        return std::any_of(split->faces.cbegin(), split->faces.cend(),
                           [](const rules::CardFace &f) { return rules::hasPayableManaCost(f.manaCost); });
    }
    return false;
}

QList<PlayPermission> playPermissionsOf(Server_Game *game, const rules::CardScriptLibrary &library, int playerId)
{
    QList<PlayPermission> result;
    if (!game->getAutomateCardEffects()) {
        return result;
    }
    PlayPermissionBook &book = game->getPlayBook();
    book.pruneExpired(game);
    addStaticPermissions(game, library, livePlayers(game), playerId, result);
    addEffectPermissions(game, library, livePlayers(game), playerId, result);
    for (const PlayPermission &g : book.grants) {
        // A limited group with no play left lists nothing more, even if some of its grants are still stored.
        if (g.playerId != playerId || book.liveLimitSpent(g.limitGroup) || !gateHolds(game, library, g)) {
            continue;
        }
        if (g.laterTurnOnly && g.epoch == game->getTurnHistoryEpoch()) {
            continue; // WARP: not on the turn the card was exiled
        }
        // A face-down exiled card the player may play is one they may look at: the list is theirs alone.
        if (g.zone == ZoneNames::EXILE) {
            if (const Server_Card *card = findCard(game, g.cardPlayerId, g.zone, g.cardId);
                card && card->getFaceDown()) {
                const_cast<Server_Card *>(card)->addMayLookFaceDown(g.playerId);
            }
        }
        result.append(g);
    }
    if (result.size() > kMaxPermissionsPerPlayer) {
        result = result.mid(0, kMaxPermissionsPerPlayer);
    }
    book.setSpendOffers(game, playerId, result);
    return result;
}

void PlayPermissionBook::noteCastSources(const Server_Card *card,
                                         const QList<QPointer<QObject>> &sources,
                                         const QList<QPointer<QObject>> &effectHosts)
{
    castSources.removeIf([card](const CastSources &known) {
        const auto *c = qobject_cast<const Server_Card *>(known.card.data());
        return !c || c == card || c->getZoneChanges() > known.zoneChanges + 1;
    });
    if (!sources.isEmpty() || !effectHosts.isEmpty()) {
        castSources.append(
            {QPointer<QObject>(const_cast<Server_Card *>(card)), card->getZoneChanges(), sources, effectHosts});
    }
}

bool PlayPermissionBook::castThroughEffectOf(const Server_Card *spell, const Server_Card *host) const
{
    return std::any_of(castSources.cbegin(), castSources.cend(), [spell, host](const CastSources &known) {
        return known.card.data() == spell && spell->getZoneChanges() == known.zoneChanges + 1 &&
               known.effectHosts.contains(const_cast<Server_Card *>(host));
    });
}

QList<const Server_Card *> PlayPermissionBook::castSourcesOf(const Server_Card *spell) const
{
    QList<const Server_Card *> result;
    for (const CastSources &known : castSources) {
        if (known.card.data() != spell || spell->getZoneChanges() != known.zoneChanges + 1) {
            continue;
        }
        // A stored grant (an Effect remembering the card) has no source permanent of its own, so the Effect's host
        // card stands for it: the card whose script holds the Effect's replacement line (Quintorius, Loremaster).
        for (const QList<QPointer<QObject>> *list : {&known.sources, &known.effectHosts}) {
            for (const QPointer<QObject> &source : *list) {
                if (const auto *card = qobject_cast<const Server_Card *>(source.data());
                    card && !result.contains(card)) {
                    result.append(card);
                }
            }
        }
    }
    return result;
}

rules::ManaConversion castSpendConversion(Server_Game *game, int casterId, const Server_Card *spell)
{
    if (!game->getAutomateCardEffects()) {
        return {};
    }
    PlayPermissionBook &book = game->getPlayBook();
    book.pruneExpired(game);
    return book.castSpendOf(casterId, spell);
}

bool castFreeThroughStatic(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           int casterId,
                           const Server_Card *spell)
{
    return castPriceThroughStatic(game, library, casterId, spell).free;
}

CastPrice castPriceThroughStatic(Server_Game *game,
                                 const rules::CardScriptLibrary &library,
                                 int casterId,
                                 const Server_Card *spell)
{
    CastPrice price;
    if (!game->getAutomateCardEffects() || !spell) {
        return price;
    }
    const QString from = spell->getCastFromZone();
    if (from != ZoneNames::GRAVE && from != ZoneNames::EXILE && from != ZoneNames::DECK &&
        from != ZoneNames::SIDEBOARD) {
        return price;
    }
    const QList<Server_Player *> players = livePlayers(game);
    Server_Player *caster = nullptr;
    for (Server_Player *p : players) {
        if (p->getPlayerId() == casterId) {
            caster = p;
        }
    }
    if (!caster) {
        return price;
    }
    if (from == ZoneNames::DECK) {
        // A hidden top card cannot be played (or priced) by someone who may not see it: revealed, or their own
        // private look.
        const Server_CardZone *fromDeck = caster->getZones().value(ZoneNames::DECK, nullptr);
        if (!fromDeck || !(fromDeck->getAlwaysRevealTopCard() || fromDeck->getAlwaysLookAtTopCard())) {
            return price;
        }
    }
    // Judges one MayPlay line hosted by @p host: it prices the cast when it names @p caster, wherever its host is
    // (a permanent of another player with `MayPlayPlayer$`, or an Effect's static).
    auto judge = [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *host,
                     const Server_Card *source, const QString &hostZoneName, bool fromEffect = false) {
        if (ability.api != QLatin1String("Continuous") ||
            (!ability.has(QStringLiteral("MayPlay")) && !ability.has(QStringLiteral("AddKeyword")))) {
            return;
        }
        rules::PlayPermissionStatic spec = rules::PlayPermissionStatic::parse(ability);
        if (!spec.isSupported() || (!spec.withoutManaCost && spec.altCost.isEmpty()) || spec.costOnly ||
            (!fromEffect && !hostZoneMatches(spec.effectZone, hostZoneName)) || !permissionCoversZone(spec, from) ||
            permittedPlayerOf(game, spec, host, caster, casterId) != casterId) {
            return;
        }
        const std::shared_ptr<const rules::BoardView> board =
            buildBoardShared(players, library, host, source, anyTypeChangingStatic(players, library));
        if (spec.affected.usesX()) {
            const rules::CountExpr expr = rules::CountExpr::parseAmount(QStringLiteral("X"), face.svars);
            const std::optional<int> x = expr.isSupported() ? expr.evaluate(*board) : std::nullopt;
            if (!x) {
                return;
            }
            spec.affected.bindX(*x);
        }
        if (spec.condition.conditional &&
            spec.condition.evaluate(spec.condition.measure(*board, face.svars)) != rules::Match::Yes) {
            return;
        }
        rules::CardFacts facts = factsOf(library, spell, true, spell == source, false, source);
        facts.ownerKnown = true;
        facts.youOwn = true;
        facts.offBattlefield = true;
        if (spec.affected.matches(facts) != rules::Match::Yes) {
            return;
        }
        if (spec.withoutManaCost) {
            price.free = true; // free beats any alternative price
            return;
        }
        const rules::ManaCost alt = rules::ManaCost::parse(spec.altCost);
        if (price.altMana.isEmpty() && alt.valid && !alt.noCost && !alt.isEmpty() && alt.xCount() == 0) {
            price.altMana = spec.altCost; // plain mana only: anything else is paid by hand
        }
    };
    for (Server_Player *host : players) {
        for (const QString &hostZoneName : {QString(ZoneNames::TABLE), QString(ZoneNames::GRAVE),
                                            QString(ZoneNames::EXILE), QString(ZoneNames::DECK)}) {
            const Server_CardZone *hostZone = host->getZones().value(hostZoneName, nullptr);
            if (!hostZone) {
                continue;
            }
            QList<Server_Card *> hosts =
                hostZoneName == ZoneNames::TABLE ? permanentsOf(host) : hostZone->getCards();
            if (hostZoneName == ZoneNames::DECK) {
                if (hosts.isEmpty() || !hostZone->getAlwaysRevealTopCard()) {
                    continue;
                }
                hosts = {hosts.first()};
            }
            for (const Server_Card *source : hosts) {
                if (source->getFaceDown()) {
                    continue;
                }
                const rules::CardFace *printed = printedFaceOf(library, source);
                if (!printed || printed->statics.isEmpty()) {
                    continue;
                }
                const rules::CardFace *face = faceOf(library, source);
                if (!face) {
                    continue;
                }
                for (const rules::ScriptAbility &ability : face->statics) {
                    judge(ability, *face, host, source, hostZoneName);
                    if (price.free) {
                        return price;
                    }
                }
            }
        }
    }
    // An Effect's own MayPlay static (the cards it exiled, a whole zone this turn) prices the cast too.
    for (const EffectStaticSource &effect : effectStaticSources(game, library)) {
        if (!effect.controller || !effect.card || !effect.face) {
            continue;
        }
        const Server_CardZone *sourceZone = effect.card->getZone();
        judge(effect.ability, *effect.face, effect.controller, effect.card,
              sourceZone ? sourceZone->getName() : QString(), /*fromEffect=*/true);
        if (price.free) {
            return price;
        }
    }
    // MAYPLAY-ALT: a stored grant carries an alternative mana cost too (an airbent card exiled with {2} to cast).
    if (price.altMana.isEmpty()) {
        price.altMana = game->getPlayBook().castAltManaOf(casterId, spell);
    }
    return price;
}

QList<CastOption> castPermissionOptions(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        const Server_Player *caster,
                                        const Server_Card *card,
                                        const QString &zone)
{
    QList<CastOption> result;
    if (!game || !game->getAutomateCardEffects() || !caster || !card || card->getFaceDown() ||
        card->isOfferedAbility() || card->isOfferedTrigger()) {
        return result;
    }
    QString from = zone;
    if (from.isEmpty() && card->getZone()) {
        from = card->getZone()->getName();
    }
    if (from == QLatin1String(ZoneNames::STACK) && !card->getCastFromZone().isEmpty()) {
        from = card->getCastFromZone();
    }
    if (from == QLatin1String(ZoneNames::STACK)) {
        from = QLatin1String(ZoneNames::HAND);
    }
    const int casterId = caster->getPlayerId();
    const QList<Server_Player *> players = livePlayers(game);
    Server_Player *pricedCaster = nullptr;
    for (Server_Player *p : players) {
        if (p->getPlayerId() == casterId) {
            pricedCaster = p;
        }
    }
    if (!pricedCaster) {
        return result;
    }
    if (from == QLatin1String(ZoneNames::DECK)) {
        const Server_CardZone *fromDeck = pricedCaster->getZones().value(ZoneNames::DECK, nullptr);
        if (!fromDeck || !(fromDeck->getAlwaysRevealTopCard() || fromDeck->getAlwaysLookAtTopCard())) {
            return result;
        }
    }
    auto addPermission = [&](const QString &key, const rules::PlayPermissionStatic &spec, int sourcePlayerId,
                             int sourceCardId, const QString &sourceZone, bool exileAfter) {
        CastOption opt;
        opt.kind = CastOptionKind::Permission;
        opt.key = key;
        opt.zone = from;
        opt.sourcePlayerId = sourcePlayerId;
        opt.sourceCardId = sourceCardId;
        opt.sourceZone = sourceZone;
        opt.priceOnly = spec.costOnly;
        opt.castMode = spec.castMode;
        opt.exileAfter = exileAfter || spec.exileAfter;
        opt.text = spec.withoutManaCost      ? QStringLiteral("Cast without paying its mana cost")
                   : !spec.altCost.isEmpty() ? QStringLiteral("Cast for the alternative mana cost %1").arg(spec.altCost)
                   : !spec.castMode.isEmpty() ? QStringLiteral("Cast with the %1 mode").arg(spec.castMode)
                                              : QStringLiteral("Cast from %1").arg(from);
        if (spec.withoutManaCost) {
            opt.free = true;
            opt.costText = QStringLiteral("0");
        } else if (!spec.altCost.isEmpty()) {
            const rules::ManaCost alt = rules::ManaCost::parse(spec.altCost);
            if (alt.valid && !alt.noCost && !alt.isEmpty() && alt.xCount() == 0) {
                opt.altMana = spec.altCost;
                opt.costText = spec.altCost;
            } else {
                opt.automated = false;
                opt.available = false;
                opt.reason = QStringLiteral("an alternative mana cost the server cannot read (%1)").arg(spec.altCost);
            }
        } else {
            opt.plainPermission = true;
            opt.costText = card->getFaceDown() ? QString() : QString();
        }
        if (opt.exileAfter) {
            opt.exilesOnLeave = true;
            opt.leaveReason = QStringLiteral("permission");
        }
        result.append(opt);
    };
    // The static MayPlay lines: every host card and Effect line, judged for this card as if it sat in @p from.
    for (Server_Player *host : players) {
        for (const QString &hostZoneName : {QString(ZoneNames::TABLE), QString(ZoneNames::GRAVE),
                                            QString(ZoneNames::EXILE), QString(ZoneNames::DECK)}) {
            const Server_CardZone *hostZone = host->getZones().value(hostZoneName, nullptr);
            if (!hostZone) {
                continue;
            }
            QList<Server_Card *> hosts =
                hostZoneName == ZoneNames::TABLE ? permanentsOf(host) : hostZone->getCards();
            if (hostZoneName == ZoneNames::DECK) {
                if (hosts.isEmpty() || !hostZone->getAlwaysRevealTopCard()) {
                    continue;
                }
                hosts = {hosts.first()};
            }
            for (const Server_Card *source : hosts) {
                if (source->getFaceDown()) {
                    continue;
                }
                const rules::CardFace *printed = printedFaceOf(library, source);
                if (!printed || printed->statics.isEmpty()) {
                    continue;
                }
                const rules::CardFace *face = faceOf(library, source);
                if (!face) {
                    continue;
                }
                for (int si = 0; si < face->statics.size(); ++si) {
                    const rules::ScriptAbility &ability = face->statics.at(si);
                    if (ability.api != QLatin1String("Continuous") || !ability.has(QStringLiteral("MayPlay"))) {
                        continue;
                    }
                    const rules::PlayPermissionStatic spec = rules::PlayPermissionStatic::parse(ability);
                    if (!spec.present || !spec.reasons.isEmpty() || (!spec.costOnly && !spec.isSupported()) ||
                        (!spec.withoutManaCost && spec.altCost.isEmpty() && spec.castMode.isEmpty() &&
                         !spec.isSupported())) {
                        continue;
                    }
                    if (spec.costOnly && !spec.withoutManaCost && spec.altCost.isEmpty()) {
                        continue;
                    }
                    if (!hostZoneMatches(spec.effectZone, hostZoneName) || !permissionCoversZone(spec, from) ||
                        permittedPlayerOf(game, spec, host, pricedCaster, casterId) != casterId) {
                        continue;
                    }
                    rules::PlayPermissionStatic judge = spec;
                    const std::shared_ptr<const rules::BoardView> board =
                        buildBoardShared(players, library, host, source, anyTypeChangingStatic(players, library));
                    if (judge.affected.usesX()) {
                        const rules::CountExpr expr = rules::CountExpr::parseAmount(QStringLiteral("X"), face->svars);
                        const std::optional<int> x = expr.isSupported() ? expr.evaluate(*board) : std::nullopt;
                        if (!x) {
                            continue;
                        }
                        judge.affected.bindX(*x);
                    }
                    if (judge.condition.conditional &&
                        judge.condition.evaluate(judge.condition.measure(*board, face->svars)) != rules::Match::Yes) {
                        continue;
                    }
                    rules::CardFacts facts = factsOf(library, card, true, card == source, false, source);
                    facts.ownerKnown = true;
                    facts.youOwn = true;
                    facts.offBattlefield = true;
                    if (judge.affected.matches(facts) != rules::Match::Yes) {
                        continue;
                    }
                    const QString key = QStringLiteral("perm:%1:%2:%3:%4:%5")
                                            .arg(host->getPlayerId())
                                            .arg(source->getId())
                                            .arg(from)
                                            .arg(si)
                                            .arg(spec.withoutManaCost      ? QStringLiteral("free")
                                                 : !spec.altCost.isEmpty() ? QStringLiteral("alt")
                                                                           : QStringLiteral("plain"));
                    addPermission(key, judge, host->getPlayerId(), source->getId(), hostZoneName, false);
                }
            }
        }
    }
    // An Effect's own MayPlay static (the cards it exiled, a whole zone this turn).
    for (const EffectStaticSource &effect : effectStaticSources(game, library)) {
        if (!effect.controller || !effect.card || !effect.face || !effect.ability.has(QStringLiteral("MayPlay"))) {
            continue;
        }
        const rules::PlayPermissionStatic spec = rules::PlayPermissionStatic::parse(effect.ability);
        if (!spec.present || !spec.reasons.isEmpty() || (!spec.costOnly && !spec.isSupported()) ||
            (spec.costOnly && !spec.withoutManaCost && spec.altCost.isEmpty())) {
            continue;
        }
        const Server_CardZone *sourceZone = effect.card->getZone();
        const QString sourceZoneName = sourceZone ? sourceZone->getName() : QString();
        if (!permissionCoversZone(spec, from) ||
            permittedPlayerOf(game, spec, effect.controller, pricedCaster, casterId) != casterId) {
            continue;
        }
        rules::PlayPermissionStatic judge = spec;
        const std::shared_ptr<const rules::BoardView> board =
            buildBoardShared(players, library, effect.controller, effect.card, anyTypeChangingStatic(players, library));
        if (judge.affected.usesX()) {
            const rules::CountExpr expr = rules::CountExpr::parseAmount(QStringLiteral("X"), effect.face->svars);
            const std::optional<int> x = expr.isSupported() ? expr.evaluate(*board) : std::nullopt;
            if (!x) {
                continue;
            }
            judge.affected.bindX(*x);
        }
        if (judge.condition.conditional &&
            judge.condition.evaluate(judge.condition.measure(*board, effect.face->svars)) != rules::Match::Yes) {
            continue;
        }
        rules::CardFacts facts = factsOf(library, card, true, false, false, effect.card);
        facts.ownerKnown = true;
        facts.youOwn = true;
        facts.offBattlefield = true;
        markRemembered(facts, effect, card);
        if (judge.affected.matches(facts) != rules::Match::Yes) {
            continue;
        }
        const QString key = QStringLiteral("perm:%1:%2:%3:fx:%4")
                                .arg(effect.controller->getPlayerId())
                                .arg(effect.card->getId())
                                .arg(from)
                                .arg(spec.withoutManaCost      ? QStringLiteral("free")
                                     : !spec.altCost.isEmpty() ? QStringLiteral("alt")
                                                               : QStringLiteral("plain"));
        addPermission(key, judge, effect.controller->getPlayerId(), effect.card->getId(), sourceZoneName, false);
    }
    // Stored grants and the cast notes (an effect that lets the card be played from a zone).
    QSet<QString> seen;
    for (const CastOption &opt : result) {
        seen.insert(QStringLiteral("%1:%2:%3:%4:%5")
                        .arg(opt.sourcePlayerId)
                        .arg(opt.sourceCardId)
                        .arg(opt.free)
                        .arg(opt.altMana)
                        .arg(opt.castMode));
    }
    for (const PlayPermission &p : playPermissionsOf(game, library, casterId)) {
        if (p.cardId != card->getId() || p.zone != from) {
            continue;
        }
        CastOption opt;
        opt.kind = CastOptionKind::Permission;
        opt.zone = from;
        opt.sourcePlayerId = p.sourcePlayerId;
        opt.sourceCardId = p.sourceCardId;
        opt.sourceZone = p.sourceZone;
        opt.castMode = p.castMode;
        opt.exileAfter = p.exileAfter;
        opt.free = p.withoutManaCost;
        opt.altMana = p.altManaCost;
        opt.plainPermission = !opt.free && opt.altMana.isEmpty() && opt.castMode.isEmpty();
        if (!opt.free && !opt.altMana.isEmpty()) {
            const rules::ManaCost alt = rules::ManaCost::parse(opt.altMana);
            if (!alt.valid || alt.noCost || alt.isEmpty() || alt.xCount() > 0) {
                opt.automated = false;
                opt.available = false;
                opt.reason = QStringLiteral("an alternative mana cost the server cannot read (%1)").arg(opt.altMana);
            }
        }
        const QString priceKind = opt.free                 ? QStringLiteral("free")
                                  : !opt.altMana.isEmpty() ? QStringLiteral("alt")
                                                           : QStringLiteral("plain");
        const QString tuple = QStringLiteral("%1:%2:%3:%4:%5")
                                  .arg(opt.sourcePlayerId)
                                  .arg(opt.sourceCardId)
                                  .arg(opt.free)
                                  .arg(opt.altMana)
                                  .arg(opt.castMode);
        if (seen.contains(tuple)) {
            continue;
        }
        seen.insert(tuple);
        opt.key = QStringLiteral("perm:%1:%2:%3:%4:%5")
                      .arg(p.sourcePlayerId)
                      .arg(p.sourceCardId)
                      .arg(from)
                      .arg(priceKind)
                      .arg(p.castMode);
        opt.text = opt.free                  ? QStringLiteral("Cast without paying its mana cost")
                   : !opt.altMana.isEmpty()  ? QStringLiteral("Cast for the alternative mana cost %1").arg(opt.altMana)
                   : !opt.castMode.isEmpty() ? QStringLiteral("Cast with the %1 mode").arg(opt.castMode)
                                             : QStringLiteral("Cast from %1").arg(from);
        opt.costText = opt.free ? QStringLiteral("0") : opt.altMana;
        if (opt.exileAfter) {
            opt.exilesOnLeave = true;
            opt.leaveReason = QStringLiteral("permission");
        }
        result.append(opt);
    }
    // A cast already noted by the play book (the spell is on the stack after using a permission).
    const QString castAlt = game->getPlayBook().castAltManaOf(casterId, card);
    const QString castMode = game->getPlayBook().castModeOf(casterId, card);
    const bool castPermitted = game->getPlayBook().castPermittedOf(casterId, card);
    if (!castAlt.isEmpty() || !castMode.isEmpty() || castPermitted) {
        const QString priceKind = !castAlt.isEmpty()    ? QStringLiteral("alt")
                                  : !castMode.isEmpty() ? QStringLiteral("mode")
                                                        : QStringLiteral("plain");
        const QString tuple = QStringLiteral("cast:%1:%2").arg(priceKind, castAlt.isEmpty() ? castMode : castAlt);
        bool duplicate = false;
        for (const CastOption &opt : result) {
            if ((opt.free && priceKind == QLatin1String("free")) ||
                (!opt.altMana.isEmpty() && opt.altMana == castAlt) ||
                (!opt.castMode.isEmpty() && opt.castMode == castMode && castAlt.isEmpty())) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            CastOption opt;
            opt.kind = CastOptionKind::Permission;
            opt.zone = from;
            opt.key = QStringLiteral("perm:cast:%1:%2").arg(priceKind, castAlt.isEmpty() ? castMode : castAlt);
            opt.sourcePlayerId = casterId;
            opt.sourceCardId = -1;
            opt.castMode = castMode;
            opt.altMana = castAlt;
            opt.plainPermission = priceKind == QLatin1String("plain");
            opt.text = priceKind == QLatin1String("alt")
                           ? QStringLiteral("Cast for the alternative mana cost %1").arg(castAlt)
                       : priceKind == QLatin1String("mode") ? QStringLiteral("Cast with the %1 mode").arg(castMode)
                                                            : QStringLiteral("Cast from %1").arg(from);
            opt.costText = castAlt;
            result.append(opt);
        }
        Q_UNUSED(tuple);
    }
    return result;
}

void fillPlayState(Server_Game *game, int playerId, ServerInfo_PlayerProperties &props)
{
    const rules::CardScriptLibrary *library = libraryOf(game);
    if (!library || !game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    props.mutable_play_state()->CopyFrom(stateOf(game, *library, playerId));
}

namespace
{
/// M1-4: notes, for each card of @p move, the permanents whose permission lets @p playerId play it from where it is.
void noteCastThroughSources(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            int playerId,
                            int startId,
                            const Command_MoveCard &move)
{
    const QString zone = QString::fromStdString(move.start_zone());
    const QList<PlayPermission> permissions = playPermissionsOf(game, library, playerId);
    PlayPermissionBook &book = game->getPlayBook();
    for (const CardToMove &entry : move.cards_to_move().card()) {
        // Command_MoveCard addresses a hidden zone (library, sideboard) by position, so go through getCard().
        Server_AbstractPlayer *startPlayer = game->getPlayer(startId);
        Server_CardZone *startZone = startPlayer ? startPlayer->getZones().value(zone, nullptr) : nullptr;
        const Server_Card *card = startZone ? startZone->getCard(entry.card_id()) : nullptr;
        if (!card) {
            continue;
        }
        QList<QPointer<QObject>> sources;
        QList<QPointer<QObject>> effectHosts;
        for (const PlayPermission &p : permissions) {
            if (p.cardPlayerId != startId || p.zone != zone || p.cardId != card->getId()) {
                continue;
            }
            if (p.effectHost) {
                effectHosts.append(p.effectHost);
            }
            if (p.sourceCardId < 0) {
                continue;
            }
            const Server_Card *source = qobject_cast<const Server_Card *>(p.source.data())
                                            ? qobject_cast<const Server_Card *>(p.source.data())
                                            : findCard(game, p.sourcePlayerId, p.sourceZone, p.sourceCardId);
            if (source && !sources.contains(const_cast<Server_Card *>(source))) {
                sources.append(const_cast<Server_Card *>(source));
            }
        }
        book.noteCastSources(card, sources, effectHosts);
    }
}
} // namespace

PlayCheck beginManualPlay(Server_Game *game, int playerId, const GameCommand &command)
{
    PlayCheck check;
    const rules::CardScriptLibrary *library = libraryOf(game);
    if (!library || !game->getAutomateCardEffects() || !command.HasExtension(Command_MoveCard::ext)) {
        return check;
    }
    const Command_MoveCard &move = command.GetExtension(Command_MoveCard::ext);
    const int startId = move.has_start_player_id() ? move.start_player_id() : playerId;
    // M1-4: a card put on the caster's stack from a zone it may be cast from through a permission. The permitting
    // sources are noted now: "exiled with this" and a spent once-per-turn permission cannot be read after the move.
    if (move.target_zone() == ZoneNames::STACK && move.target_player_id() == playerId &&
        (move.start_zone() == ZoneNames::GRAVE || move.start_zone() == ZoneNames::EXILE ||
         move.start_zone() == ZoneNames::DECK || move.start_zone() == ZoneNames::SIDEBOARD)) {
        noteCastThroughSources(game, *library, playerId, startId, move);
        return check;
    }
    if (move.target_zone() != ZoneNames::TABLE || move.target_player_id() != playerId || startId != playerId ||
        move.start_zone() == ZoneNames::TABLE) {
        return check;
    }
    check.relevant = true;
    if (move.start_zone() != ZoneNames::HAND) {
        for (const PlayPermission &p : playPermissionsOf(game, *library, playerId)) {
            if (p.cardPlayerId == playerId && p.zone == QString::fromStdString(move.start_zone())) {
                check.permittedCardIds.insert(p.cardId);
            }
        }
    }
    check.startZone = QString::fromStdString(move.start_zone());
    // CS7: a land played through a permission notes its sources like a spell cast through one (the move is one zone
    // change; finishManualPlay raises LandPlayed once it has happened).
    if (move.start_zone() == ZoneNames::GRAVE || move.start_zone() == ZoneNames::EXILE ||
        move.start_zone() == ZoneNames::DECK || move.start_zone() == ZoneNames::SIDEBOARD) {
        noteCastThroughSources(game, *library, playerId, startId, move);
    }
    return check;
}

void finishManualPlay(Server_Game *game, int playerId, const PlayCheck &check, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = libraryOf(game);
    if (!check.relevant || !library) {
        return;
    }
    for (const QPointer<QObject> &entered : game->enteredCards()) {
        const auto *card = qobject_cast<const Server_Card *>(entered.data());
        if (!card || card->getFaceDown() || card->getDestroyOnZoneChange() || !card->getZone() ||
            card->getZone()->getPlayer()->getPlayerId() != playerId || card->getZone()->getName() != ZoneNames::TABLE) {
            continue;
        }
        if (check.startZone != ZoneNames::HAND && !check.permittedCardIds.contains(card->getId())) {
            continue; // a land put onto the battlefield by hand from a zone it may not be played from is not a play
        }
        const rules::CardFacts facts = factsOf(*library, card, true);
        if (!facts.typesKnown || !facts.types.contains(QStringLiteral("Land"))) {
            continue;
        }
        const int played = game->noteLandPlayed(playerId);
        // The ChangesZoneAll batch of this move is a land play: `ValidCause$ LandAbility` and its inversion read it.
        game->markLandPlayBatch(const_cast<Server_Card *>(card), check.startZone);
        if (game->getAutomateCardEffects()) {
            game->noteCardEvent(rules::TriggerSpec::Event::LandPlayed, const_cast<Server_Card *>(card), -1, nullptr,
                                check.startZone, QString(), played);
        }
        const int most = maxLandPlays(game, playerId, affectedZoneWordOf(check.startZone), card);
        if (most != kUnlimitedLandPlays && played > most) {
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::LAND_PLAY_LIMIT);
            notice.set_value(played);
            notice.set_card_id(card->getId());
            notice.set_card_name(effecthandlers::nameOf(card).toStdString());
            ges.enqueueGameEvent(notice, playerId);
        }
    }
}

void flushPlayState(Server_Game *game, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = libraryOf(game);
    if (!library || !game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    PlayPermissionBook &book = game->getPlayBook();
    static const QByteArray baseline = [] {
        ServerInfo_PlayState state;
        state.set_lands_played(0);
        state.set_max_land_plays(1);
        return QByteArray::fromStdString(state.SerializeAsString());
    }();
    BoardEvalScope evalScope(game, *library);
    for (Server_Player *player : livePlayers(game)) {
        const ServerInfo_PlayState state = stateOf(game, *library, player->getPlayerId());
        const QByteArray bytes = QByteArray::fromStdString(state.SerializeAsString());
        if (bytes == book.sent.value(player->getPlayerId(), baseline)) {
            continue;
        }
        book.sent.insert(player->getPlayerId(), bytes);
        Event_PlayerPropertiesChanged event;
        event.mutable_player_properties()->mutable_play_state()->CopyFrom(state);
        ges.enqueueGameEvent(event, player->getPlayerId());
    }
}

} // namespace serverrules
