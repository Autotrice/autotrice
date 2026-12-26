// DigUntil: the resolve side. The support side is libcockatrice/rules/effects/dig_until.cpp.
// Each player `Defined$` names (the caster by default; each player, each opponent) reveals cards from the top of their
// own library until one matches `Valid$`, in seat order from the active player. That card goes to the hand,
// the battlefield (tapped with `Tapped$ True`, the caster's with `GainControl$ True`) or exile; the other revealed
// cards go to the bottom of the library (or the top with `RevealedLibraryPosition$ 0`), the graveyard or exile. The
// script says "reveal", so the cards and where they went are public (a DIG_UNTIL notice names them). The order of the
// rest is random when the script says so, otherwise the revealing player is asked for it through an ORDER_CARDS
// prompt; the first card is the topmost when the rest goes on top, and the highest of the bottom group at the bottom.
//
// Planning reads the library once and changes nothing; execute rechecks that the top of the library is still what was
// planned and skips (with a notice) if it moved. RememberFound$ / RememberRevealed$ add the cards to the resolve's
// remembered cards. One undo record per player puts their cards back on top in the first order. At most kMaxRevealed
// cards are revealed per player; a bigger reveal is left to the players (design approach, principle 8).

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "defined_choosers.h"
#include "server_response_containers.h"

#include <QSet>
#include <QVariant>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::forgeZone;

namespace
{

const QString kFamily = QStringLiteral("DigUntil");

/// The most cards one player reveals for a DigUntil; a longer reveal stays manual.
constexpr int kMaxRevealed = 60;
/// The most revealed cards the server can't check that one dig asks its player about, one prompt each; past that the
/// dig is mostly by hand anyway.
constexpr int kMaxUncheckedAsks = 5;

QVariantList toVariants(const QList<int> &ids)
{
    QVariantList list;
    for (int id : ids) {
        list.append(id);
    }
    return list;
}

QList<int> fromVariants(const QVariant &value)
{
    QList<int> ids;
    for (const QVariant &v : value.toList()) {
        ids.append(v.toInt());
    }
    return ids;
}

QList<int> libraryIds(const Server_CardZone *deck)
{
    QList<int> ids;
    for (const Server_Card *card : deck->getCards()) {
        ids.append(card->getId());
    }
    return ids;
}

int positionOf(const Server_CardZone *deck, int cardId)
{
    const QList<Server_Card *> &cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getId() == cardId) {
            return i;
        }
    }
    return -1;
}

/// Moves the card with @p cardId from @p player's library to @p target at @p x (the library's own bottom is size - 1).
/// The target's player makes the move: only a card a player moves onto their own battlefield is noted as entered, which
/// its enter triggers and replacements need.
bool moveFromLibrary(Server_Player *player, GameEventStorage &ges, int cardId, Server_CardZone *target, int x)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    const int pos = positionOf(deck, cardId);
    if (pos < 0) {
        return false;
    }
    CardToMove move;
    move.set_card_id(pos); // the library addresses cards by position
    return mutators::moveCard(target->getPlayer(), ges, deck, {&move}, target, x,
                              target->getName() == QLatin1String(ZoneNames::TABLE) ? kAutoTableRow : 0) ==
           Response::RespOk;
}

bool moveToLibrary(Server_Player *player, GameEventStorage &ges, Server_CardZone *from, int cardId, int x)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(cardId);
    return mutators::moveCard(player, ges, from, {&move}, deck, x, 0, false) == Response::RespOk;
}

void arrangeTop(Server_Player *player, GameEventStorage &ges, const QList<int> &ids)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    if (libraryIds(deck).mid(0, ids.size()) == ids) {
        return;
    }
    for (int i = ids.size() - 1; i >= 0; --i) {
        moveFromLibrary(player, ges, ids[i], deck, 0);
    }
}

/// Who holds the found cards of @p step: the caster after a `GainControl$ True`, else the library's player.
Server_Player *foundHolder(Server_Game *game, const ResolveUndoStep &step)
{
    return findLivePlayer(game, step.data.value(QStringLiteral("foundPlayerId"), step.playerId).toInt());
}

/// What one DigUntil decided.
struct DigResult
{
    Server_Player *player = nullptr;
    Server_Player *taker = nullptr; ///< whose zone the found cards go to: the caster with GainControl$, else player
    QList<int> revealed;            ///< the cards revealed, top first (the last found card is the last of them)
    QStringList revealedNames;      ///< their names, for the public notice
    QList<int> foundIds;            ///< the matching cards (Amount$ of them at most), in the order found
    QStringList foundNames;
    QString foundZone;         ///< ZoneNames of the found card's destination
    QString restZone;          ///< ZoneNames of the rest's destination (the library: the bottom or the top)
    QList<int> restOrder;      ///< move order: at the bottom the first is highest, at the top it is topmost
    bool restTop = false;      ///< the rest goes to the top of the library (RevealedLibraryPosition$ 0), not the bottom
    bool random = false;       ///< shuffle the rest's order when they go to the library
    bool tapped = false;       ///< the found card enters the battlefield tapped
    int defenderPlayerId = -1; ///< defending player joined in combat when Attacking$ True (-1: none)
    bool shuffle = false;      ///< DIG-SHUFFLE: the library is shuffled once the cards have moved
    bool keepRest = false;     ///< NoMoveRevealed$ True: the revealed cards that weren't found stay where they are
    bool foundStays = false;   ///< the found cards stay in the library too (NoMoveRevealed$ without FoundDestination$)
    QHash<int, QString>
        manualEnter; ///< library id -> why the card's entry still needs a hand (planeswalker, Aura, ...)
};

class DigUntilEffect : public PlannedEffect
{
public:
    DigUntilEffect(Server_Game *_game, Server_Player *_caster, DigResult _result, QString _spellName)
        : game(_game), caster(_caster), result(std::move(_result)), spellName(std::move(_spellName))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_Player *player = result.player;
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_Player *taker = result.taker ? result.taker : player;
        Server_CardZone *foundTo = taker->getZones().value(result.foundZone);
        Server_CardZone *restTo = player->getZones().value(result.restZone);
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::DIG_UNTIL);
        notice.set_card_name(spellName.toStdString());
        notice.set_zone_name(ZoneNames::DECK);
        if (!deck || !foundTo || !restTo || libraryIds(deck).mid(0, result.revealed.size()) != result.revealed) {
            rules::reportGap(QStringLiteral("manual:library-changed"), spellName); // GAP-LOG-2
            notice.set_value(0);
            notice.set_card_id(-1);
            // clang-format off
            notice.set_reason(QStringLiteral("the reveal was skipped because the top of %1's library changed; do it by hand")
                                  .arg(player->getPlayerName())
                                  .toStdString());
            // clang-format on
            ges.enqueueGameEvent(notice, caster->getPlayerId());
            return;
        }
        effectsupport::addRevealedCards(notice, deck, result.revealed); // before anything moves
        QList<int> rest = result.revealed;
        QList<int> movedFound;      // their ids where they went
        QList<int> foundLibraryIds; // the ids they had in the library, in the same order
        for (int foundId : result.foundIds) {
            rest.removeAll(foundId);
            if (result.foundStays) {
                continue;
            }
            const int pos = positionOf(deck, foundId);
            const Server_Card *card = pos >= 0 ? deck->getCards().at(pos) : nullptr;
            if (!moveFromLibrary(player, ges, foundId, foundTo, 0)) {
                continue;
            }
            // Card ids are per player: a card that changed hands has a new one on the taker's battlefield.
            const int newId = card->getId();
            movedFound.append(newId);
            foundLibraryIds.append(foundId);
            if (result.foundZone == QLatin1String(ZoneNames::TABLE)) {
                Server_Card *entered = foundTo->getCard(newId);
                if (result.tapped && entered && !entered->getTapped()) {
                    mutators::setCardTapped(taker, ges, newId, true, false);
                }
                if (result.defenderPlayerId >= 0 && game && entered) {
                    combat::enterAttacking(game, ges, taker, entered, result.defenderPlayerId, -1);
                }
                if (entered) {
                    effecthandlers::emitManualEnterNotice(ges, caster->getPlayerId(), entered,
                                                          result.manualEnter.value(foundId));
                }
            }
        }
        const bool found = !movedFound.isEmpty() || (result.foundStays && !result.foundIds.isEmpty());
        QList<int> order = result.restOrder.isEmpty() ? rest : result.restOrder;
        if (result.keepRest) {
            order.clear(); // NoMoveRevealed$: nothing but the found cards moves
        }
        if (result.random) {
            for (int i = 0; i < order.size() - 1; ++i) {
                order.swapItemsAt(i, int(rng->rand(i, order.size() - 1)));
            }
        }
        QList<int> placed;
        int topIndex = 0; // the rest cards already on top: the next one goes right below them
        for (int id : order) {
            const bool toLibrary = result.restZone == QLatin1String(ZoneNames::DECK);
            const int x = !toLibrary ? 0 : (result.restTop ? topIndex : int(deck->getCards().size()) - 1);
            if (moveFromLibrary(player, ges, id, restTo, x)) {
                placed.append(id);
                if (result.restTop) {
                    ++topIndex;
                }
            }
        }

        if (result.shuffle) {
            Command_Shuffle shuffle;
            shuffle.set_zone_name(ZoneNames::DECK);
            ResponseContainer shuffleRc(0);
            player->cmdShuffle(shuffle, shuffleRc, ges); // the shuffle event, as by hand
        }

        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = player->getPlayerId();
        step.data.insert(QStringLiteral("shuffled"), result.shuffle);
        step.data.insert(QStringLiteral("revealed"), toVariants(result.revealed));
        step.data.insert(QStringLiteral("foundIds"), toVariants(movedFound));
        step.data.insert(QStringLiteral("foundZone"), result.foundZone);
        if (taker != player) {
            step.data.insert(QStringLiteral("foundPlayerId"), taker->getPlayerId());
            step.data.insert(QStringLiteral("foundLibraryIds"), toVariants(foundLibraryIds));
        }
        step.data.insert(QStringLiteral("rest"), toVariants(placed));
        step.data.insert(QStringLiteral("restZone"), result.restZone);
        step.data.insert(QStringLiteral("restTop"), result.restTop);
        undoSteps.append(step);

        notice.set_value(result.revealed.size());
        notice.set_card_id(!movedFound.isEmpty() ? movedFound.first() : -1);
        notice.set_zone_name(result.foundZone.toStdString());
        if (found) {
            notice.set_card_name(result.foundNames.join(QStringLiteral(", ")).toStdString());
        }
        QString reason = QStringLiteral("%1 revealed %2 (%3)")
                             .arg(player->getPlayerName(), QString::number(result.revealed.size()),
                                  result.revealedNames.join(QStringLiteral(", ")));
        reason += found ? QStringLiteral(" and found %1").arg(result.foundNames.join(QStringLiteral(", ")))
                        : QStringLiteral(" and found nothing");
        notice.set_reason(reason.toStdString());
        ges.enqueueGameEvent(notice, player->getPlayerId());
    }

private:
    Server_Game *game;
    Server_Player *caster;
    DigResult result;
    QString spellName;
};

QString zoneOf(const QString &forge)
{
    if (forge == QLatin1String("Hand")) {
        return ZoneNames::HAND;
    }
    if (forge == QLatin1String("Battlefield")) {
        return ZoneNames::TABLE;
    }
    if (forge == QLatin1String("Exile")) {
        return ZoneNames::EXILE;
    }
    if (forge == QLatin1String("Graveyard")) {
        return ZoneNames::GRAVE;
    }
    return ZoneNames::DECK;
}

/// Mirrors zone_handler.cpp chooseAttackDefender: picks who a creature entering via Attacking$ attacks (CR 508.4).
/// Stays -1 with no reason when owner is not the active player (CR 506.3b). Sets pending when unanswered.
QString chooseAttackDefender(const EffectPlanContext &ctx, Server_Player *owner, int &defenderPlayerId, bool &pending)
{
    defenderPlayerId = -1;
    pending = false;
    if (!ctx.game || !ctx.game->getCombat().isActive()) {
        return QStringLiteral("this creature doesn't enter the battlefield during combat; resolve its attack by hand");
    }
    if (!owner || owner->getPlayerId() != ctx.game->getActivePlayer()) {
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

class DigUntilHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("DigUntil")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        // DIG-VALIDTGTS: a targeting link digs the targeted player's library; with no target left it must not fall
        // back to the caster's.
        if (link.has(QStringLiteral("ValidTgts")) && effecthandlers::targetedPlayers(ctx).isEmpty()) {
            const QString reason = QStringLiteral("there is no targeted player; resolve it by hand");
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                              QStringLiteral("resolve"));
            return reason;
        }
        if (link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("TargetedController") &&
            !ctx.targetedController) {
            const QString reason =
                QStringLiteral("there is no single targeted permanent's controller; resolve it by hand");
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                              QStringLiteral("resolve"));
            return reason;
        }
        // The revealing players are read like a DefinedPlayer$ (defined_choosers.h): live players, in seat order.
        rules::ScriptAbility who = link;
        if (link.has(QStringLiteral("Defined"))) {
            who.params.prepend({QStringLiteral("DefinedPlayer"), link.param(QStringLiteral("Defined"))});
        }
        QList<Server_Player *> choosers;
        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
        if ((defined == QLatin1String("RememberedOwner") || defined == QLatin1String("RememberedController")) &&
            ctx.remembered) {
            // T8-512: RememberedOwner / RememberedController names EVERY owner (controller) of the remembered cards,
            // not just one: Collision of Realms digs for each player who shuffled a creature in. A single-player
            // reader would refuse once two players' cards are remembered.
            QSet<Server_Player *> named;
            for (Server_Card *card : ctx.remembered->cards) {
                Server_CardZone *zone = card ? card->getZone() : nullptr;
                auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                if (!holder) {
                    continue;
                }
                named.insert(defined == QLatin1String("RememberedOwner")
                                 ? effectsupport::cardOwner(ctx.game, card, holder)
                                 : holder);
            }
            for (Server_Player *p : ctx.players) {
                if (named.contains(p)) {
                    choosers.append(p);
                }
            }
            if (choosers.isEmpty()) {
                const QString reason =
                    QStringLiteral("Defined$ %1 needs the cards an earlier link remembered; resolve it by hand")
                        .arg(defined);
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
        } else if (const QString playerReason = effecthandlers::definedChoosers(who, ctx, choosers);
                   !playerReason.isEmpty() || choosers.isEmpty()) {
            const QString reason =
                !playerReason.isEmpty()
                    ? playerReason
                    : QStringLiteral("%1 names no player the server can find; resolve it by hand").arg(link.api);
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                              QStringLiteral("resolve"));
            return reason;
        }
        // ForgetOtherRemembered$: what earlier links remembered is forgotten once, before any player's dig adds to it.
        if (ctx.remembered && link.param(QStringLiteral("ForgetOtherRemembered")).trimmed() == QLatin1String("True")) {
            ctx.remembered->cards.clear();
        }
        bool stopped = false;
        EffectPlanContext inner = ctx;
        inner.ask = [&](const PromptSpec &spec, QStringList &keys) {
            if (ctx.ask(spec, keys)) {
                return true;
            }
            stopped = true;
            return false;
        };
        inner.askRevealingDraw = [&](const PromptSpec &spec, QStringList &keys) {
            if (ctx.askRevealingDraw(spec, keys)) {
                return true;
            }
            stopped = true;
            return false;
        };
        for (Server_Player *player : choosers) {
            if (const QString reason = planOne(link, player, inner, out); !reason.isEmpty()) {
                return reason;
            }
            if (stopped) {
                break;
            }
        }
        if (ctx.remembered &&
            (link.has(QStringLiteral("RememberFound")) || link.has(QStringLiteral("RememberRevealed")))) {
            ctx.remembered->produced = true;
        }
        return {};
    }

    /// One player's reveal from their own library.
    static QString
    planOne(const rules::ScriptAbility &link, Server_Player *player, const EffectPlanContext &ctx, EffectPlan &out)
    {
        const QString manual = QStringLiteral("this reveal is not resolved by the server yet");
        Server_CardZone *deck = player ? player->getZones().value(ZoneNames::DECK) : nullptr;
        if (!deck) {
            return QStringLiteral("the library is unavailable");
        }
        const QString valid = link.param(QStringLiteral("Valid"), QStringLiteral("Card")).trimmed();
        rules::ValidSelector selector = rules::ValidSelector::parse(valid, true, true, false, true);
        if (!selector.isSupported()) {
            return manual;
        }
        // Q1a: `cmcEQX` style tests read X from the ability's SVar when the dig resolves.
        if (!effectsupport::bindSelectorX(selector, valid, ctx).isEmpty()) {
            return manual;
        }
        const QString foundForge = link.param(QStringLiteral("FoundDestination"), QStringLiteral("Hand")).trimmed();
        const QString restForge =
            link.param(QStringLiteral("RevealedDestination"), QStringLiteral("Library")).trimmed();
        DigResult result;
        result.player = player;
        result.foundZone = zoneOf(foundForge);
        result.restZone = zoneOf(restForge);
        // DIG-POSITION: the rest goes to the bottom (-1, the default) or the top (0) of the library.
        const QString restPosition =
            link.param(QStringLiteral("RevealedLibraryPosition"), QStringLiteral("-1")).trimmed();
        result.restTop = result.restZone == QLatin1String(ZoneNames::DECK) && restPosition == QLatin1String("0");
        if (result.restZone == QLatin1String(ZoneNames::DECK) && !result.restTop &&
            restPosition != QLatin1String("-1")) {
            const QString reason = QStringLiteral("the revealed cards go to library position %1, which the server "
                                                  "doesn't place; resolve it by hand")
                                       .arg(restPosition);
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                              QStringLiteral("resolve"));
            return reason;
        }
        result.random = link.param(QStringLiteral("RevealRandomOrder")).trimmed() == QLatin1String("True");
        result.tapped = link.param(QStringLiteral("Tapped")).trimmed() == QLatin1String("True");
        result.taker = player;
        if (link.has(QStringLiteral("GainControl"))) {
            if (link.param(QStringLiteral("GainControl")).trimmed() != QLatin1String("True") || !ctx.caster ||
                result.foundZone != QLatin1String(ZoneNames::TABLE)) {
                return manual;
            }
            result.taker = ctx.caster;
        }
        result.shuffle = link.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True");
        const bool shuffleOnlyWhenNoneFound =
            link.param(QStringLiteral("ShuffleCondition")).trimmed() == QLatin1String("NoneFound");
        const auto isTrue = [&link](const char *key) {
            return link.param(QString::fromLatin1(key)).trimmed() == QLatin1String("True");
        };
        result.keepRest = isTrue("NoMoveRevealed");
        // Without a FoundDestination$ a NoMoveRevealed$ dig moves nothing at all: the found card stays in the library.
        // NoMoveFound$ keeps the found card in the library while the rest still moves.
        result.foundStays = (result.keepRest && !link.has(QStringLiteral("FoundDestination"))) || isTrue("NoMoveFound");
        if (result.foundStays) {
            result.foundZone = ZoneNames::DECK;
        }
        const bool optionalMove = isTrue("OptionalFoundMove") && !result.foundStays;
        const bool imprintFound = isTrue("ImprintFound");
        const bool imprintRevealed = isTrue("ImprintRevealed");
        if ((imprintFound || imprintRevealed) && !ctx.remembered) {
            const QString reason =
                QStringLiteral("this imprints cards and has nowhere to keep them; resolve it by hand");
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                              QStringLiteral("resolve"));
            return reason;
        }
        const bool hasAttacking = link.has(QStringLiteral("Attacking"));
        const bool attacking = link.param(QStringLiteral("Attacking")).trimmed() == QLatin1String("True");
        if (hasAttacking && (!attacking || result.foundZone != QLatin1String(ZoneNames::TABLE))) {
            const QString reason =
                QStringLiteral("DigUntil Attacking$ is only supported for Battlefield; resolve it by hand");
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                              QStringLiteral("resolve"));
            return reason;
        }
        if (attacking && (!ctx.game || !ctx.game->getCombat().isActive())) {
            const QString reason =
                QStringLiteral("this creature doesn't enter the battlefield during combat; resolve its attack by hand");
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                              QStringLiteral("resolve"));
            return reason;
        }
        const bool mine = player == ctx.caster; // "you" in Valid$ is the caster, whoever's library this is

        int amount = 1;
        if (link.has(QStringLiteral("Amount")) &&
            !effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount)) {
            return QStringLiteral("DigUntil needs a number of cards the server can read; resolve it by hand");
        }
        if (amount < 1) {
            return {}; // a computed amount of nothing digs nothing, and the chain goes on
        }
        // MinTotalCMC$: reveal until the revealed cards' total mana value reaches N (the card that crosses it is the
        // found one). MaxRevealed$: stop after that many cards, found or not (Thought Dissector).
        int minTotalCmc = 0;
        if (link.has(QStringLiteral("MinTotalCMC")) &&
            !effectsupport::amountOf(link, QStringLiteral("MinTotalCMC"), ctx, &minTotalCmc)) {
            return QStringLiteral("DigUntil needs a total mana value the server can read; resolve it by hand");
        }
        int maxRevealed = kMaxRevealed;
        if (link.has(QStringLiteral("MaxRevealed")) &&
            !effectsupport::amountOf(link, QStringLiteral("MaxRevealed"), ctx, &maxRevealed)) {
            return QStringLiteral("DigUntil needs a reveal cap the server can read; resolve it by hand");
        }
        if (maxRevealed < 1) {
            return {}; // a cap of nothing reveals nothing, and the chain goes on
        }
        QList<Server_Card *> foundCards;
        QList<Server_Card *> revealed;
        int totalCmc = 0;
        int unchecked = 0;
        for (Server_Card *card : deck->getCards()) {
            if (revealed.size() >= kMaxRevealed) {
                return QStringLiteral("this would reveal more than %1 cards; resolve it by hand").arg(kMaxRevealed);
            }
            if (revealed.size() >= maxRevealed) {
                break; // the script's own cap: reveal nothing more, found or not
            }
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, mine, false);
            facts.ownerKnown = true; // a library is its owner's
            facts.youOwn = mine;
            effectsupport::applySpellChosenType(facts, ctx.remembered); // Q3a: a spell's chosen type/colour/name
            rules::Match m = selector.matches(facts);
            if (m == rules::Match::Unknown) {
                // The server can't read this card: it is revealed anyway, so its player says whether it is the one.
                if (++unchecked > kMaxUncheckedAsks) {
                    return QStringLiteral("more than %1 revealed cards can't be checked against %2; resolve it by hand")
                        .arg(kMaxUncheckedAsks)
                        .arg(valid);
                }
                PromptSpec ask;
                ask.kind = PromptSpec::PickCards;
                ask.responderId = player->getPlayerId();
                ask.min = 0;
                ask.max = 1;
                ask.text =
                    QStringLiteral("Revealing until %1: the server can't check this card; choose it if it is one, "
                                   "or none to keep revealing")
                        .arg(valid);
                PromptOption o;
                o.key = QStringLiteral("c%1").arg(card->getId());
                o.label = effectsupport::uncheckedLabel(card->getName());
                o.playerId = player->getPlayerId();
                o.zoneName = ZoneNames::DECK;
                o.cardId = positionOf(deck, card->getId());
                ask.options.append(o);
                QStringList keys;
                if (!ctx.ask(ask, keys)) {
                    return {}; // the resolver reports the question, or why the stored answer no longer fits
                }
                m = keys.isEmpty() ? rules::Match::No : rules::Match::Yes;
            }
            revealed.append(card);
            if (minTotalCmc > 0) {
                if (!facts.manaCostKnown) {
                    return QStringLiteral("can't tell the mana value of a revealed card; resolve it by hand");
                }
                totalCmc += rules::ManaCost::parse(facts.manaCost).manaValue();
                if (totalCmc >= minTotalCmc) {
                    foundCards.append(card); // the card that crosses the total is the found one
                    break;
                }
                continue;
            }
            if (m == rules::Match::Yes) {
                foundCards.append(card);
                if (foundCards.size() >= amount) {
                    break;
                }
            }
        }
        if (revealed.isEmpty()) {
            return {}; // an empty library reveals nothing
        }
        // NoneFoundDestination$ / NoneFoundLibraryPosition$: where the revealed cards go when no card matched
        // (Tunnel Vision puts them back on top instead of into the graveyard).
        if (foundCards.isEmpty() && link.has(QStringLiteral("NoneFoundDestination"))) {
            result.restZone = zoneOf(link.param(QStringLiteral("NoneFoundDestination")).trimmed());
            const QString nonePosition =
                link.param(QStringLiteral("NoneFoundLibraryPosition"), QStringLiteral("-1")).trimmed();
            result.restTop = result.restZone == QLatin1String(ZoneNames::DECK) && nonePosition == QLatin1String("0");
            if (result.restZone == QLatin1String(ZoneNames::DECK) && !result.restTop &&
                nonePosition != QLatin1String("-1")) {
                return QStringLiteral("the revealed cards go to library position %1, which the server doesn't place; "
                                      "resolve it by hand")
                    .arg(nonePosition);
            }
        }
        if (shuffleOnlyWhenNoneFound && !foundCards.isEmpty()) {
            result.shuffle = false; // ShuffleCondition$ NoneFound: only a dig that found nothing shuffles
        }
        // OptionalFoundMove$: the caster says whether the found cards move; declined ones go with the rest.
        QList<Server_Card *> movedCards = foundCards;
        if (optionalMove && !foundCards.isEmpty()) {
            if (!ctx.caster) {
                return QStringLiteral("this dig asks the caster whether the found card moves; resolve it by hand");
            }
            PromptSpec confirm;
            confirm.kind = PromptSpec::Confirm;
            confirm.responderId = ctx.caster->getPlayerId();
            confirm.text = QStringLiteral("Move the found card (%1)?").arg(foundCards.first()->getName());
            confirm.options.append({QStringLiteral("yes"), QStringLiteral("Move it")});
            confirm.options.append({QStringLiteral("no"), QStringLiteral("Don't")});
            QStringList answer;
            if (!ctx.ask(confirm, answer)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            if (answer.value(0) != QLatin1String("yes")) {
                if (link.has(QStringLiteral("OptionalNoDestination"))) {
                    // OptionalNoDestination$: a declined found card goes there (the hand) rather than with the rest.
                    result.foundZone = zoneOf(link.param(QStringLiteral("OptionalNoDestination")).trimmed());
                    result.tapped = false;
                    result.defenderPlayerId = -1;
                } else {
                    movedCards.clear();
                }
            }
        }
        QList<Server_Card *> rest = revealed;
        for (Server_Card *found : movedCards) {
            rest.removeAll(found);
            if (result.foundStays) {
                continue;
            }
            if (const Server_Card *replacer =
                    effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, found,
                                                    QStringLiteral("Library"), forgeZone(result.foundZone))) {
                return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
            }
            if (result.foundZone == QLatin1String(ZoneNames::TABLE)) {
                // It still enters; what the server can't set up (a host, counters, a choice) is told to the players.
                if (const QString why = effecthandlers::entersBattlefieldReason(ctx, found); !why.isEmpty()) {
                    result.manualEnter.insert(found->getId(), why);
                }
            }
        }
        if (result.restZone != QLatin1String(ZoneNames::DECK) && !result.keepRest) {
            for (const Server_Card *card : rest) {
                if (const Server_Card *replacer =
                        effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent,
                                                        card, QStringLiteral("Library"), forgeZone(result.restZone))) {
                    return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
                }
            }
        }
        if (result.restZone == QLatin1String(ZoneNames::DECK) && !result.random && !result.shuffle &&
            !result.keepRest && rest.size() > 1) {
            PromptSpec spec;
            spec.kind = PromptSpec::OrderCards;
            spec.responderId = player->getPlayerId();
            spec.min = rest.size();
            spec.max = rest.size();
            spec.text =
                result.restTop
                    ? QStringLiteral("Put the revealed cards on top of your library in any order (first is on top)")
                    : QStringLiteral(
                          "Put the revealed cards on the bottom of your library in any order (first is highest)");
            for (const Server_Card *c : rest) {
                PromptOption o;
                o.key = QStringLiteral("c%1").arg(c->getId());
                o.label = c->getName();
                o.playerId = player->getPlayerId();
                o.zoneName = ZoneNames::DECK;
                o.cardId = positionOf(deck, c->getId());
                spec.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(spec, keys)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            for (const QString &key : keys) {
                result.restOrder.append(key.mid(1).toInt());
            }
            if (result.restOrder.size() != rest.size()) {
                return QStringLiteral("the order given doesn't cover the revealed cards; resolve it by hand");
            }
        }
        if (attacking && !movedCards.isEmpty()) {
            bool pending = false;
            if (const QString reason = chooseAttackDefender(ctx, result.taker, result.defenderPlayerId, pending);
                !reason.isEmpty()) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
            if (pending) {
                return {};
            }
        }
        for (const Server_Card *card : revealed) {
            result.revealed.append(card->getId());
            result.revealedNames.append(card->getName());
        }
        for (const Server_Card *found : movedCards) {
            result.foundIds.append(found->getId());
            result.foundNames.append(found->getName());
        }
        if (ctx.remembered) {
            if (isTrue("RememberFound")) {
                for (Server_Card *found : movedCards) {
                    ctx.remembered->cards.append(found);
                }
            }
            if (isTrue("RememberRevealed")) {
                for (Server_Card *card : revealed) {
                    ctx.remembered->cards.append(card);
                }
            }
        }
        out.effects.append(std::make_shared<DigUntilEffect>(ctx.game, ctx.caster, result, nameOf(ctx.spell)));
        // CHOSEN-STATE: ImprintFound$ / ImprintRevealed$ keep the cards on the source permanent (Defined$ Imprinted
        // later). Cards that moved are skipped if the dig was skipped; cards that stay in the library are kept as they
        // are.
        QList<Server_Card *> toImprint;
        if (imprintFound) {
            toImprint.append(movedCards);
        }
        if (imprintRevealed) {
            for (Server_Card *card : revealed) {
                if (!toImprint.contains(card)) {
                    toImprint.append(card);
                }
            }
        }
        if (!toImprint.isEmpty()) {
            ctx.remembered->imprinted.append(toImprint);
            // Found cards the dig puts onto a battlefield are still in the library while the chain is planned: say
            // where they will be so a later link naming them (Goad Defined$ Imprinted) finds them there.
            if (imprintFound && result.foundZone == QLatin1String(ZoneNames::TABLE) && !result.foundStays) {
                Server_Player *enterer = result.taker ? result.taker : result.player;
                for (Server_Card *found : movedCards) {
                    ctx.remembered->enteringBattlefield.insert(found, enterer);
                }
            }
            // A spell has no permanent to keep the cards on: this resolve's memory is enough.
            if (ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
                ctx.sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                out.effects.append(effecthandlers::makeImprintEffect(ctx.sourcePermanent, toImprint,
                                                                     !imprintRevealed && !result.foundStays));
            }
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (step.data.value(QStringLiteral("shuffled")).toBool()) {
            return QStringLiteral("a dig can't be undone: the library was shuffled");
        }
        Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
        if (!deck) {
            return QStringLiteral("the player who revealed the cards is no longer in the game");
        }
        const Server_Player *holder = foundHolder(game, step);
        if (!holder) {
            return QStringLiteral("the player who got the found card is no longer in the game");
        }
        const QString foundZoneName = step.data.value(QStringLiteral("foundZone")).toString();
        for (int found : fromVariants(step.data.value(QStringLiteral("foundIds")))) {
            Server_CardZone *zone = holder->getZones().value(foundZoneName);
            // A library is addressed by position, not by card id, and a later link of the chain (a Branch arm's
            // ChangeZone) may have taken the card out; that link's own undo returns it, after every check has run.
            if (foundZoneName == QLatin1String(ZoneNames::DECK)) {
                continue;
            }
            if (!zone || !zone->getCard(found)) {
                return QStringLiteral("the card that was found has left %1").arg(holder->getPlayerName());
            }
        }
        const QString restZone = step.data.value(QStringLiteral("restZone")).toString();
        Server_CardZone *rest = p->getZones().value(restZone);
        if (!rest) {
            return QStringLiteral("the zone the revealed cards went to is gone");
        }
        const QList<int> library = libraryIds(deck);
        const QList<int> restIds = fromVariants(step.data.value(QStringLiteral("rest")));
        for (int id : restIds) {
            const bool there =
                restZone == QLatin1String(ZoneNames::DECK) ? library.contains(id) : rest->getCard(id) != nullptr;
            if (!there) {
                return QStringLiteral("a revealed card has left where it was put");
            }
        }
        if (restZone == QLatin1String(ZoneNames::DECK) && !restIds.isEmpty()) {
            // The rest must still be the top or the bottom of the library, which a shuffle or a later draw would have
            // changed.
            const bool top = step.data.value(QStringLiteral("restTop")).toBool();
            const QList<int> edge =
                top ? library.mid(0, restIds.size()) : library.mid(qMax<qsizetype>(0, library.size() - restIds.size()));
            QList<int> sortedEdge = edge;
            QList<int> sortedRest = restIds;
            std::sort(sortedEdge.begin(), sortedEdge.end());
            std::sort(sortedRest.begin(), sortedRest.end());
            if (sortedEdge != sortedRest) {
                return QStringLiteral("%1's library has been changed since the reveal").arg(p->getPlayerName());
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_Player *holder = foundHolder(game, step);
        QList<int> revealed = fromVariants(step.data.value(QStringLiteral("revealed")));
        const QList<int> foundIds = fromVariants(step.data.value(QStringLiteral("foundIds")));
        const QList<int> libraryIdsBefore = fromVariants(step.data.value(QStringLiteral("foundLibraryIds")));
        for (int i = 0; i < foundIds.size(); ++i) {
            Server_CardZone *zone = holder->getZones().value(step.data.value(QStringLiteral("foundZone")).toString());
            if (zone && zone->getName() == QLatin1String(ZoneNames::DECK)) {
                continue; // already in the library; arrangeTop puts it back in order
            }
            if (holder == p) {
                moveToLibrary(p, ges, zone, foundIds[i], 0);
                continue;
            }
            // Only the battlefield can change controllers: back to the library player's battlefield first, where the
            // card has a new id, then into the library. arrangeTop must look for it under that id.
            const Server_Card *card = zone->getCard(foundIds[i]);
            Server_CardZone *ownTable = p->getZones().value(ZoneNames::TABLE);
            CardToMove hop;
            hop.set_card_id(foundIds[i]);
            if (!card || mutators::moveCard(holder, ges, zone, {&hop}, ownTable, 0, 0) != Response::RespOk) {
                continue;
            }
            const int newId = card->getId();
            moveToLibrary(p, ges, ownTable, newId, 0);
            const qsizetype at = revealed.indexOf(libraryIdsBefore.value(i, -1));
            if (at >= 0) {
                revealed[at] = newId;
            }
        }
        const QString restZone = step.data.value(QStringLiteral("restZone")).toString();
        if (restZone != QLatin1String(ZoneNames::DECK)) {
            Server_CardZone *rest = p->getZones().value(restZone);
            for (int id : fromVariants(step.data.value(QStringLiteral("rest")))) {
                moveToLibrary(p, ges, rest, id, 0);
            }
        }
        arrangeTop(p, ges, revealed);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeDigUntilHandler()
{
    return std::make_shared<DigUntilHandler>();
}
