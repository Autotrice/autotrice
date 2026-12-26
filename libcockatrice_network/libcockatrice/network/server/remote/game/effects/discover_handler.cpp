// Discover N: the resolve side. The support side is libcockatrice/rules/effects/discover.cpp.
// The player Defined$ names (the caster by default) exiles cards from the top of their own library until they
// exile a nonland card with mana value N or
// less. They then choose (a PICK_MODE prompt) to cast it without paying its mana cost, which puts it on their stack, or
// to put it into their hand. Every other exiled card goes to the bottom of the library in a random order. The exile is
// public (a DIG_UNTIL notice names the cards). A library with no such card is exiled whole and goes back to the bottom.
//
// Planning reads the library once and changes nothing; execute rechecks that the top of the library is still what was
// planned and skips (with a notice) if it moved. One undo record puts every card back on top in its first order, so
// the library and each card's zone are restored. A card the server can't read (no mana value or types known), a
// replacement that changes where the cards go and a reveal over kMaxRevealed cards stay manual.

#include "../../server.h"
#include "../../server_room.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "../server_trigger_offers.h"

#include <QVariant>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::forgeZone;
using effectsupport::moveCards;

namespace
{

const QString kFamily = QStringLiteral("Discover");
constexpr int kMaxRevealed = 150;
const QString kCastKey = QStringLiteral("cast");
const QString kHandKey = QStringLiteral("hand");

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

bool moveFromLibrary(Server_Player *player, GameEventStorage &ges, int cardId, Server_CardZone *target, int x)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    const int pos = positionOf(deck, cardId);
    if (pos < 0) {
        return false;
    }
    CardToMove move;
    move.set_card_id(pos); // the library addresses cards by position
    return mutators::moveCard(player, ges, deck, {&move}, target, x,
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

struct DiscoverResult
{
    Server_Player *player = nullptr;
    QList<int> revealed;       ///< the exiled cards, top first (the found card is the last when there is one)
    QStringList revealedNames; ///< their names, for the public notice
    int foundId = -1;
    QString foundName;
    bool cast = false; ///< the found card is cast (onto the stack) rather than put into the hand
    int amount = 0;    ///< the N discovered for (TriggerCount$Amount of the Discover event)
};

class DiscoverEffect : public PlannedEffect
{
public:
    DiscoverEffect(Server_Player *_discoverer, DiscoverResult _result, QString _spellName)
        : discoverer(_discoverer), result(std::move(_result)), spellName(std::move(_spellName))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_Player *player = result.player;
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE);
        const QString foundZone =
            result.cast ? QString::fromLatin1(ZoneNames::STACK) : QString::fromLatin1(ZoneNames::HAND);
        Server_CardZone *foundTo = player->getZones().value(foundZone);
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::DIG_UNTIL);
        notice.set_card_name(spellName.toStdString());
        notice.set_zone_name(ZoneNames::DECK);
        if (!deck || !exile || !foundTo || libraryIds(deck).mid(0, result.revealed.size()) != result.revealed) {
            rules::reportGap(QStringLiteral("manual:library-changed"), spellName); // GAP-LOG-2
            notice.set_value(0);
            notice.set_card_id(-1);
            notice.set_reason(
                QStringLiteral("the discover was skipped because the top of %1's library changed; do it by hand")
                    .arg(player->getPlayerName())
                    .toStdString());
            ges.enqueueGameEvent(notice, discoverer->getPlayerId());
            return;
        }
        effectsupport::addRevealedCards(notice, deck, result.revealed); // before anything moves
        // Mode$ Discover: the discover happens (a skipped one above did not). The player who discovered is the
        // subject of ValidPlayer$.
        if (Server_Game *game = player->getGame(); game && game->getAutomateCardEffects()) {
            TriggerEvent discovered;
            discovered.kind = rules::TriggerSpec::Event::Discover;
            discovered.controllerId = player->getPlayerId();
            discovered.turnPlayerId = game->getActivePlayer();
            discovered.eventAmount = result.amount; // TriggerCount$Amount: the N discovered for
            game->noteTriggerEvent(discovered);
        }
        QList<int> rest = result.revealed;
        if (result.foundId >= 0) {
            rest.removeAll(result.foundId);
        }
        for (int id : result.revealed) {
            moveFromLibrary(player, ges, id, exile, 0);
        }
        bool found = false;
        QList<QPair<int, int>> castOffers; // the cast's SpellCast triggers, raised here and withdrawn by the undo
        if (result.foundId >= 0) {
            if (Server_Card *card = exile->getCard(result.foundId)) {
                const int x = result.cast ? int(foundTo->getCards().size()) : 0;
                moveCards(ges, player, exile, {card}, foundTo, x);
                found = true;
                if (result.cast && card->getZone() == foundTo) {
                    // CS3: the free cast pays nothing, so the paid event fires now with zero mana spent.
                    card->setManaSpent(QList<int>(6, 0));
                    card->setConvoked(0); // nothing to pay, so nothing convoked
                    if (Server_Game *game = player->getGame()) {
                        game->noteSpellCostPaid(card, &ges);
                        // SPELLCAST-ORIGINS: the free cast is a cast like any other, but the prompt answer that
                        // finishes this resolve offers only the automated-command events, so its "whenever a spell
                        // is cast" triggers are raised here and kept with the undo below.
                        castOffers = game->offerCastTriggers(ges, card->getId());
                    }
                }
            }
        }
        for (int i = 0; i < rest.size() - 1; ++i) {
            rest.swapItemsAt(i, int(rng->rand(i, rest.size() - 1)));
        }
        QList<int> placed;
        for (int id : rest) {
            if (exile->getCard(id) && moveToLibrary(player, ges, exile, id, int(deck->getCards().size()))) {
                placed.append(id);
            }
        }

        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = player->getPlayerId();
        step.data.insert(QStringLiteral("revealed"), toVariants(result.revealed));
        step.data.insert(QStringLiteral("found"), found ? result.foundId : -1);
        step.data.insert(QStringLiteral("foundZone"), foundZone);
        step.data.insert(QStringLiteral("rest"), toVariants(placed));
        QStringList offers;
        for (const auto &offer : castOffers) {
            offers.append(QStringLiteral("%1:%2").arg(offer.first).arg(offer.second));
        }
        if (!offers.isEmpty()) {
            step.data.insert(QStringLiteral("offers"), offers);
        }
        undoSteps.append(step);

        notice.set_value(result.revealed.size());
        notice.set_card_id(found ? result.foundId : -1);
        notice.set_zone_name(foundZone.toStdString());
        if (found) {
            notice.set_card_name(result.foundName.toStdString());
        }
        QString reason = QStringLiteral("%1 exiled %2 (%3)")
                             .arg(player->getPlayerName(), QString::number(result.revealed.size()),
                                  result.revealedNames.join(QStringLiteral(", ")));
        reason += found ? (result.cast ? QStringLiteral(" and cast %1 for free").arg(result.foundName)
                                       : QStringLiteral(" and put %1 into their hand").arg(result.foundName))
                        : QStringLiteral(" and found no card to discover");
        notice.set_reason(reason.toStdString());
        ges.enqueueGameEvent(notice, player->getPlayerId());
    }

private:
    Server_Player *discoverer;
    DiscoverResult result;
    QString spellName;
};

class DiscoverHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Discover")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QString manual = QStringLiteral("this discover is not resolved by the server yet");
        // Defined$ names who discovers (You by default). The player who exiles, may cast and is asked is that
        // player, not the caster: one the resolver reads (definedresolver) must come back alone.
        Server_Player *player = ctx.caster;
        const QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
        if (defined != QLatin1String("You")) {
            const QList<Server_Player *> named =
                ctx.definedPlayers ? ctx.definedPlayers(defined) : QList<Server_Player *>();
            if (named.size() != 1 || named.first()->getConceded()) {
                return QStringLiteral("the player who discovers is not known here; resolve it by hand");
            }
            player = named.first();
        }
        Server_CardZone *deck = player ? player->getZones().value(ZoneNames::DECK) : nullptr;
        if (!deck || !player->getZones().value(ZoneNames::EXILE) || !player->getZones().value(ZoneNames::STACK)) {
            return QStringLiteral("the library is unavailable");
        }
        int limit = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("Num"), ctx, &limit) || limit < 0) {
            return manual;
        }

        Server_Card *found = nullptr;
        QList<Server_Card *> revealed;
        for (Server_Card *card : deck->getCards()) {
            if (revealed.size() >= kMaxRevealed) {
                return QStringLiteral("this would exile more than %1 cards; resolve it by hand").arg(kMaxRevealed);
            }
            const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true, false);
            if (!facts.typesKnown || !facts.cmcKnown) {
                return QStringLiteral(
                           "the server can't read %1 to see whether it can be discovered; resolve it by hand")
                    .arg(nameOf(card));
            }
            revealed.append(card);
            if (!facts.types.contains(QStringLiteral("Land")) && facts.cmc <= limit) {
                found = card;
                break;
            }
        }
        if (revealed.isEmpty()) {
            return {}; // an empty library exiles nothing
        }
        for (const Server_Card *card : revealed) {
            if (const Server_Card *replacer =
                    effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, card,
                                                    QStringLiteral("Library"), QStringLiteral("Exile"))) {
                return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
            }
        }
        DiscoverResult result;
        result.player = player;
        result.amount = limit;
        if (found) {
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.responderId = player->getPlayerId();
            spec.min = 1;
            spec.max = 1;
            spec.text = QStringLiteral("Discover %1: cast %2 without paying its mana cost, or put it into your hand?")
                            .arg(limit)
                            .arg(found->getName());
            PromptOption cast;
            cast.key = kCastKey;
            cast.label = QStringLiteral("Cast it without paying its mana cost");
            PromptOption hand;
            hand.key = kHandKey;
            hand.label = QStringLiteral("Put it into your hand");
            spec.options = {cast, hand};
            QStringList keys;
            if (!ctx.ask(spec, keys)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            result.cast = keys.value(0) == kCastKey;
            result.foundId = found->getId();
            result.foundName = found->getName();
        }
        for (const Server_Card *card : revealed) {
            result.revealed.append(card->getId());
            result.revealedNames.append(card->getName());
        }
        if (ctx.remembered && link.param(QStringLiteral("RememberDiscovered")).trimmed() == QLatin1String("True")) {
            // The found card keeps its object across the move, so the later links read it wherever it ends up.
            ctx.remembered->produced = true;
            if (found) {
                ctx.remembered->cards.append(found);
            }
        }
        out.effects.append(std::make_shared<DiscoverEffect>(player, result, nameOf(ctx.spell)));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
        if (!deck) {
            return QStringLiteral("the player who discovered is no longer in the game");
        }
        const int found = step.data.value(QStringLiteral("found")).toInt();
        if (found >= 0) {
            Server_CardZone *zone = p->getZones().value(step.data.value(QStringLiteral("foundZone")).toString());
            if (!zone || !zone->getCard(found)) {
                return QStringLiteral("the discovered card has left %1").arg(p->getPlayerName());
            }
        }
        const QList<int> library = libraryIds(deck);
        const QList<int> restIds = fromVariants(step.data.value(QStringLiteral("rest")));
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
                return QStringLiteral("%1's library has been changed since the discover").arg(p->getPlayerName());
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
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
        Server_Player *p = findLivePlayer(game, step.playerId);
        const int found = step.data.value(QStringLiteral("found")).toInt();
        if (found >= 0) {
            Server_CardZone *zone = p->getZones().value(step.data.value(QStringLiteral("foundZone")).toString());
            moveToLibrary(p, ges, zone, found, 0);
        }
        arrangeTop(p, ges, fromVariants(step.data.value(QStringLiteral("revealed"))));
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeDiscoverHandler()
{
    return std::make_shared<DiscoverHandler>();
}
