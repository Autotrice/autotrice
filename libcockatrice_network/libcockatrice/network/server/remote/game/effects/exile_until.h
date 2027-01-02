// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_SERVER_EFFECTS_EXILE_UNTIL_H
#define COCKATRICE_SERVER_EFFECTS_EXILE_UNTIL_H

// Planning, execution and undo pieces Cascade (cascade_handler.cpp) and Discover (discover_handler.cpp) share:
// both exile cards from the top of a library until they find a non-land card under a mana-value limit, let the
// player cast it for free or put it elsewhere, bottom the rest in random order, and undo as one unit.

#include "../effect_handler.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_offer_lifecycle.h"
#include "../effect_support_replacement_gates.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "library_moves.h"

#include <QPair>
#include <QStringList>
#include <algorithm>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

namespace exileuntil
{

constexpr int kMaxRevealed = 150;

/// Scans @p deck top down and fills @p revealed with the cards exiled until the first non-land card with mana value
/// at most @p limit (the found card last), setting @p found to it. @p what names the effect in the unreadable-card
/// refusal ("cascaded into", "discovered"). Checks that no replacement changes where the exiled cards go. Returns the
/// refusal reason, or an empty string with @p revealed empty when the library is empty.
inline QString revealUntil(const EffectPlanContext &ctx,
                           const Server_CardZone *deck,
                           int limit,
                           const QString &what,
                           QList<Server_Card *> &revealed,
                           Server_Card *&found)
{
    for (Server_Card *card : deck->getCards()) {
        if (revealed.size() >= kMaxRevealed) {
            return QStringLiteral("this would exile more than %1 cards; resolve it by hand").arg(kMaxRevealed);
        }
        const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true, false);
        if (!facts.typesKnown || !facts.cmcKnown) {
            return QStringLiteral("the server can't read %1 to see whether it can be %2; resolve it by hand")
                .arg(effecthandlers::nameOf(card), what);
        }
        revealed.append(card);
        if (!facts.types.contains(QStringLiteral("Land")) && facts.cmc <= limit) {
            found = card;
            break;
        }
    }
    for (const Server_Card *card : revealed) {
        if (const Server_Card *replacer =
                effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, card,
                                                QStringLiteral("Library"), QStringLiteral("Exile"))) {
            return QStringLiteral("%1 changes where cards go; resolve it by hand")
                .arg(effecthandlers::nameOf(replacer));
        }
    }
    return {};
}

/// Shuffles @p rest in random order and puts each card on the bottom of @p deck, filling @p placed with the ids that
/// moved.
inline void bottomRestRandomly(Server_Player *player,
                               GameEventStorage &ges,
                               Server_CardZone *deck,
                               Server_CardZone *exile,
                               QList<int> &rest,
                               QList<int> &placed)
{
    randompick::shuffle(rest);
    placed.clear();
    for (int id : rest) {
        if (exile->getCard(id) && librarymoves::moveToLibrary(player, ges, exile, id, int(deck->getCards().size()))) {
            placed.append(id);
        }
    }
}

/// Moves @p foundId from @p exile to @p foundTo at @p x. When @p cast it was cast for free, so the paid event fires
/// with zero mana and its cast triggers are raised in @p castOffers (to be withdrawn on undo). Returns true when the
/// card was in exile.
inline bool placeFoundCard(Server_Player *player,
                           GameEventStorage &ges,
                           Server_CardZone *exile,
                           Server_CardZone *foundTo,
                           int foundId,
                           bool cast,
                           int x,
                           QList<QPair<int, int>> &castOffers)
{
    Server_Card *card = exile->getCard(foundId);
    if (!card) {
        return false;
    }
    effectsupport::moveCards(ges, player, exile, {card}, foundTo, x);
    if (cast && card->getZone() == foundTo) {
        // CAST-OPTION: cascade / discover is a free cast from exile; the spell records that option.
        card->setCastInfo(ZoneNames::EXILE, 0);
        card->setCastOption(QStringLiteral("cascade:free"));
        // CS3: the free cast pays nothing, so the paid event fires now with zero mana spent.
        card->setManaSpent(QList<int>(6, 0));
        card->setConvoked(0); // nothing to pay, so nothing convoked
        if (Server_Game *game = player->getGame()) {
            game->noteSpellCostPaid(card, &ges);
            // SPELLCAST-ORIGINS: the free cast is a cast like any other, but the prompt answer that finishes this
            // resolve offers only the automated-command events, so its "whenever a spell is cast" triggers are
            // raised here and kept with the undo below.
            castOffers = game->offerCastTriggers(ges, card->getId());
        }
    }
    return true;
}

/// Records the undo step for an exile-until effect: the revealed cards, the found card (when cast/put somewhere), the
/// cards bottomed, the lands put onto the battlefield when @p lands is given, and the cast offers withdrawn on undo.
inline ResolveUndoStep makeUndoStep(const QString &family,
                                    Server_Player *player,
                                    const QList<int> &revealed,
                                    int foundId,
                                    const QString &foundZone,
                                    const QList<int> &rest,
                                    const QList<QPair<int, int>> &castOffers,
                                    const QList<int> *lands = nullptr)
{
    ResolveUndoStep step = effecthandlers::handlerStep(family, player->getPlayerId(), -1);
    step.data.insert(QStringLiteral("revealed"), librarymoves::toVariants(revealed));
    step.data.insert(QStringLiteral("found"), foundId);
    step.data.insert(QStringLiteral("foundZone"), foundZone);
    if (lands) {
        step.data.insert(QStringLiteral("lands"), librarymoves::toVariants(*lands));
    }
    step.data.insert(QStringLiteral("rest"), librarymoves::toVariants(rest));
    QStringList offers;
    for (const auto &offer : castOffers) {
        offers.append(QStringLiteral("%1:%2").arg(offer.first).arg(offer.second));
    }
    if (!offers.isEmpty()) {
        step.data.insert(QStringLiteral("offers"), offers);
    }
    return step;
}

/// Checks @p step can be undone. @p actorPast is the verb for the player/card ("cascaded", "discovered") and
/// @p eventNoun names the effect in the library-changed refusal ("cascade", "discover"). A step that records "lands"
/// also checks them on the battlefield.
inline QString
checkUndo(Server_Game *game, const ResolveUndoStep &step, const QString &actorPast, const QString &eventNoun)
{
    Server_Player *p = effecthandlers::findLivePlayer(game, step.playerId);
    Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
    if (!deck) {
        return QStringLiteral("the player who %1 is no longer in the game").arg(actorPast);
    }
    const int found = step.data.value(QStringLiteral("found")).toInt();
    if (found >= 0) {
        Server_CardZone *zone = p->getZones().value(step.data.value(QStringLiteral("foundZone")).toString());
        if (!zone || !zone->getCard(found)) {
            return QStringLiteral("the %1 card has left %2").arg(actorPast, p->getPlayerName());
        }
    }
    if (step.data.contains(QStringLiteral("lands"))) {
        // Undo checks the physical card even if it phased out.
        const QList<Server_Card *> tableCards = serverrules::tableCardsOf(p);
        for (int land : librarymoves::fromVariants(step.data.value(QStringLiteral("lands")))) {
            const bool present = std::any_of(tableCards.cbegin(), tableCards.cend(),
                                             [land](const Server_Card *card) { return card->getId() == land; });
            if (!present) {
                return QStringLiteral("the land put onto the battlefield by the %1 has left it").arg(eventNoun);
            }
        }
    }
    const QList<int> library = librarymoves::libraryIds(deck);
    const QList<int> restIds = librarymoves::fromVariants(step.data.value(QStringLiteral("rest")));
    for (int id : restIds) {
        if (!library.contains(id)) {
            return QStringLiteral("an exiled card has left where it was put");
        }
    }
    if (!restIds.isEmpty()) {
        // The rest must still be the bottom of the library, which a shuffle or a later draw would have changed.
        QList<int> bottom = library.mid(qMax<qsizetype>(0, library.size() - restIds.size()));
        QList<int> sortedRest = restIds;
        std::sort(bottom.begin(), bottom.end());
        std::sort(sortedRest.begin(), sortedRest.end());
        if (bottom != sortedRest) {
            return QStringLiteral("%1's library has been changed since the %2").arg(p->getPlayerName(), eventNoun);
        }
    }
    return {};
}

/// Undoes @p step: withdraws the cast offers, puts the found card (and any recorded lands) back on top of the library
/// in the revealed order.
inline void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
{
    // The cast's triggers go with the cast, like the offers a record made.
    QList<QPair<int, int>> offers;
    for (const QString &offer : step.data.value(QStringLiteral("offers")).toStringList()) {
        const int sep = offer.indexOf(QLatin1Char(':'));
        if (sep > 0) {
            offers.append({offer.left(sep).toInt(), offer.mid(sep + 1).toInt()});
        }
    }
    effectsupport::withdrawOffers(game, offers, ges);
    Server_Player *p = effecthandlers::findLivePlayer(game, step.playerId);
    const int found = step.data.value(QStringLiteral("found")).toInt();
    if (found >= 0) {
        Server_CardZone *zone = p->getZones().value(step.data.value(QStringLiteral("foundZone")).toString());
        librarymoves::moveToLibrary(p, ges, zone, found, 0);
    }
    if (step.data.contains(QStringLiteral("lands"))) {
        for (int land : librarymoves::fromVariants(step.data.value(QStringLiteral("lands")))) {
            librarymoves::moveToLibrary(p, ges, p->getZones().value(ZoneNames::TABLE), land, 0);
        }
    }
    librarymoves::arrangeTop(p, ges, librarymoves::fromVariants(step.data.value(QStringLiteral("revealed"))));
}

} // namespace exileuntil

#endif
