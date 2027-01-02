// Library card-move helpers shared by the handlers that walk a library (cascade, discover, ripple, dig until, library
// look): id lists for undo data, a card's position, and moves between a library and another zone. Header-only inline
// functions so no CMake entry is needed.
#pragma once

#include "../effect_handler.h"
#include "../server_abstract_player.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_turn_service.h"

#include <QList>
#include <QString>
#include <QVariant>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/utility/zone_names.h>

namespace librarymoves
{

inline QVariantList toVariants(const QList<int> &ids)
{
    QVariantList list;
    for (int id : ids) {
        list.append(id);
    }
    return list;
}

inline QList<int> fromVariants(const QVariant &value)
{
    QList<int> ids;
    for (const QVariant &v : value.toList()) {
        ids.append(v.toInt());
    }
    return ids;
}

inline QList<int> libraryIds(const Server_CardZone *deck)
{
    QList<int> ids;
    for (const Server_Card *card : deck->getCards()) {
        ids.append(card->getId());
    }
    return ids;
}

/// The card ids of the top @p n cards of @p deck, top first.
inline QList<int> topIds(const Server_CardZone *deck, int n)
{
    QList<int> ids;
    for (const Server_Card *card : deck->getCards().mid(0, n)) {
        ids.append(card->getId());
    }
    return ids;
}

inline int positionOf(const Server_CardZone *deck, int cardId)
{
    const QList<Server_Card *> &cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getId() == cardId) {
            return i;
        }
    }
    return -1;
}

/// Moves the library card @p cardId from @p libraryOwner's library to @p target at @p x (the library's own bottom is
/// size - 1), @p mover making the move: only a card a player moves onto their own battlefield is noted as entered,
/// which its enter triggers and replacements need. A card moved onto the battlefield gets a table row; @p tapped and
/// @p faceDown apply where named. When @p landedId is set it receives the card's id in @p target, or -1 when the card
/// did not arrive. Returns true when the move succeeded.
inline bool moveLibraryCard(Server_AbstractPlayer *mover,
                            Server_Player *libraryOwner,
                            GameEventStorage &ges,
                            int cardId,
                            Server_CardZone *target,
                            int x,
                            bool faceDown = false,
                            bool tapped = false,
                            int *landedId = nullptr)
{
    Server_CardZone *deck = libraryOwner->getZones().value(ZoneNames::DECK);
    const int pos = positionOf(deck, cardId);
    if (pos < 0) {
        if (landedId) {
            *landedId = -1;
        }
        return false;
    }
    Server_Card *card = deck->getCards().at(pos);
    CardToMove move;
    move.set_card_id(pos); // the library addresses cards by position
    if (faceDown) {
        move.set_face_down(true);
    }
    const bool table = target->getName() == QLatin1String(ZoneNames::TABLE);
    if (tapped && table) {
        move.set_tapped(true);
    }
    const qsizetype libraryBefore = deck->getCards().size();
    // RespOk is also what a refused enter onto a battlefield answers (the card stays), so the library must have shrunk.
    const bool moved =
        mutators::moveCard(mover, ges, deck, {&move}, target, x, table ? kAutoTableRow : 0) == Response::RespOk &&
        (!table || deck->getCards().size() < libraryBefore);
    if (landedId) {
        *landedId = moved && target->getCard(card->getId()) ? card->getId() : -1;
    }
    return moved;
}

/// Convenience for a library owner moving one of their own cards.
inline bool moveFromLibrary(Server_Player *player,
                            GameEventStorage &ges,
                            int cardId,
                            Server_CardZone *target,
                            int x,
                            bool faceDown = false)
{
    return moveLibraryCard(player, player, ges, cardId, target, x, faceDown);
}

/// Moves a card from @p from back into @p player's library at @p x.
inline bool moveToLibrary(Server_Player *player, GameEventStorage &ges, Server_CardZone *from, int cardId, int x)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(cardId);
    return mutators::moveCard(player, ges, from, {&move}, deck, x, 0, false) == Response::RespOk;
}

/// Puts @p ids at the top of the library in the order given, first on top.
inline void arrangeTop(Server_Player *player, GameEventStorage &ges, const QList<int> &ids)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    if (libraryIds(deck).mid(0, ids.size()) == ids) {
        return;
    }
    for (int i = ids.size() - 1; i >= 0; --i) {
        moveFromLibrary(player, ges, ids[i], deck, 0);
    }
}

/// Picks who a creature entering via Attacking$ attacks (CR 508.4). Stays -1 with no reason when @p owner is not the
/// active player (CR 506.3b). Sets @p pending when unanswered. A non-empty return is why it stays manual.
inline QString
chooseAttackDefender(const EffectPlanContext &ctx, Server_Player *owner, int &defenderPlayerId, bool &pending)
{
    defenderPlayerId = -1;
    pending = false;
    if (!ctx.game || !ctx.game->getCombat().isActive()) {
        return QStringLiteral("this creature doesn't enter the battlefield during combat; resolve its attack by hand");
    }
    if (!owner || owner->getPlayerId() != ctx.game->turn().getActivePlayer()) {
        return {};
    }
    QList<Server_Player *> opponents;
    for (Server_Player *p : ctx.players) {
        if (p != owner) {
            opponents.append(p);
        }
    }
    if (opponents.size() == 1) {
        defenderPlayerId = opponents.first()->getPlayerId();
    } else if (opponents.size() > 1) {
        PromptSpec spec;
        spec.kind = PromptSpec::PickPlayer;
        spec.text = QStringLiteral("Choose the player this creature attacks");
        if (owner != ctx.caster) {
            spec.responderId = owner->getPlayerId();
        }
        for (Server_Player *p : opponents) {
            spec.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                 QString::fromStdString(p->getUserInfo()->name()), p->getPlayerId()});
        }
        QStringList keys;
        if (!ctx.ask(spec, keys)) {
            pending = true;
            return {};
        }
        if (!keys.isEmpty()) {
            defenderPlayerId = keys.first().mid(1).toInt();
        }
    }
    return {};
}

} // namespace librarymoves
