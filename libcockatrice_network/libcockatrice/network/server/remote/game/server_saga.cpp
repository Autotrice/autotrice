#include "server_saga.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_etb_counters.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_keyword_statics.h"
#include "server_player.h"
#include "server_rules_support.h"
#include "server_trigger_offers.h"

#include <QHash>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/saga_spec.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

namespace
{

int loreCounterId()
{
    static const int id = Server_Card::canonicalCounterId(Server_Card::normalizeCounterType(QStringLiteral("lore")));
    return id;
}

const rules::CardScriptLibrary *libraryOf(Server_Game *game)
{
    Server_Room *room = game ? game->getRoom() : nullptr;
    return game && game->getAutomateCardEffects() && room ? room->getServer()->getCardScriptLibrary() : nullptr;
}

/// The offers one batch has made, for the flood caps shared with the trigger offers.
struct Batch
{
    Server_Game *game = nullptr;
    GameEventStorage *ges = nullptr;
    int created = 0;
    int omitted = 0;
    Server_Player *firstCapped = nullptr;
    QList<QPair<int, int>> *made = nullptr; ///< collects (player id, token id) of every offer made, when set

    /// True when @p stack already holds an offer of @p index from @p source.
    static bool pending(const Server_CardZone *stack, const Server_Card *source, int index)
    {
        for (const Server_Card *card : stack->getCards()) {
            if (card->isOfferedTrigger() && card->getOfferedTrigger() == index &&
                card->getOfferedTriggerSource() == source) {
                return true;
            }
        }
        return false;
    }

    /// Puts the offer on @p controller's stack. True when a token was made (not capped, not already waiting).
    bool offer(Server_Player *controller, Server_Card *saga, int index, const QString &annotation)
    {
        Server_CardZone *stack = controller->getZones().value(ZoneNames::STACK);
        if (!stack ||
            ((index == rules::kLoreOffer || index == rules::kReadAheadOffer) && pending(stack, saga, index))) {
            return false;
        }
        Server_Room *room = game->getRoom();
        int pendingOffers = 0;
        for (const Server_Card *card : stack->getCards()) {
            pendingOffers += card->isOfferedTrigger() ? 1 : 0;
        }
        if (created >= room->getServer()->getTriggerOfferCapPerCommand() ||
            pendingOffers >= room->getServer()->getTriggerOfferCapPerPlayer()) {
            ++omitted;
            firstCapped = firstCapped ? firstCapped : controller;
            return false;
        }
        Server_Card *token = effectsupport::createAbilityOffer(
            controller, stack, {saga->getName(), saga->getProviderId()}, annotation.left(MAX_TEXT_LENGTH),
            AbilityTokenMark{saga, -1, index}, *ges);
        ++created;
        if (made) {
            made->append({controller->getPlayerId(), token->getId()});
        }
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::TRIGGER_OFFERED);
        notice.set_card_id(token->getId());
        notice.set_card_name(saga->getName().toStdString());
        ges->enqueueGameEvent(notice, controller->getPlayerId());
        return true;
    }

    void finish()
    {
        if (omitted > 0) {
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::TRIGGER_FLOOD_CAPPED);
            notice.set_value(omitted);
            notice.set_reason(
                QStringLiteral("%1 additional triggers omitted; resolve manually").arg(omitted).toStdString());
            ges->enqueueGameEvent(notice, firstCapped->getPlayerId());
        }
    }
};

/// A face-up permanent of @p controller whose face is a Saga with a supported chapter list.
bool isSaga(const rules::CardScriptLibrary &library,
            const Server_Card *card,
            rules::SagaSpec *spec,
            Server_Game *grantsGame = nullptr)
{
    if (card->getFaceDown() || card->isOfferedTrigger()) {
        return false;
    }
    const rules::CardFace *printed = serverrules::printedFaceOf(library, card);
    if (!printed || !printed->types.contains(QLatin1String("Saga"))) {
        return false;
    }
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return false;
    }
    // Read ahead can be granted (`AddKeyword$ Read ahead`); only an entering Saga needs that, so only it asks.
    *spec = rules::SagaSpec::parse(*face,
                                   grantsGame ? grantedKeywordsOf(grantsGame, library, card).keywords : QStringList());
    return spec->isSupported();
}

QString readAheadAnnotation(const QString &name)
{
    return QStringLiteral("Read ahead: Resolve to choose the chapter %1 starts on, or move it away to decline.")
        .arg(name);
}

/// Puts the lore counter on @p saga that its controller's precombat main phase brings (714.3c), or what the board's
/// counter lines make of it. Lore counters are added, never offered: neither this one nor the one a Saga enters with
/// (714.3a) uses the stack. The chapter abilities the new count reaches are what trigger.
void addTurnLore(const rules::CardScriptLibrary &library,
                 Server_Player *controller,
                 Server_Card *saga,
                 GameEventStorage &ges)
{
    const QString lore = QStringLiteral("lore");
    effectsupport::CounterPlacement placement =
        effectsupport::CounterPlacement::onCard(saga, controller, lore, controller);
    placement.byGameRule = true;
    const int amount =
        effectsupport::replacedCounterCount(library, serverrules::livePlayers(controller->getGame()), placement, 1);
    effecthandlers::addCounters(ges, controller, saga->getZone(), saga, lore, amount, nullptr, controller, false,
                                placement.byGameRule);
}

/// What a Saga's controller does as it enters: pick a chapter (Read ahead, an offer) or put a lore counter on it.
void enterSaga(Batch &batch,
               Server_Player *controller,
               Server_Card *saga,
               const rules::SagaSpec &spec,
               const QString &name)
{
    if (spec.readAhead) {
        batch.offer(controller, saga, rules::kReadAheadOffer, readAheadAnnotation(name));
    } else {
        // 714.3a with 122.6: entering with a lore counter is putting it on, so a replacement changes how many (not one
        // of a permanent entering with the Saga). Every chapter passed on the way is reached.
        Server_Game *game = batch.game;
        const int amount =
            effectsupport::replacedCounterCount(*libraryOf(game), serverrules::livePlayers(game), saga, controller,
                                                QStringLiteral("lore"), 1, controller, enteringWith(game, saga));
        if (amount > 0) {
            effecthandlers::addCounters(*batch.ges, controller, saga->getZone(), saga, QStringLiteral("lore"), amount);
        }
    }
}

/// Offers the chapters each of @p raised reached to the player who controlled it then.
void offerRaised(Server_Game *game,
                 const QList<HeldSagas::Raised> &raised,
                 GameEventStorage &ges,
                 QList<QPair<int, int>> *made)
{
    const rules::CardScriptLibrary *library = libraryOf(game);
    if (!library || raised.isEmpty()) {
        return;
    }
    Batch batch{game, &ges};
    batch.made = made;
    QList<QPair<Server_Card *, int>> finalChapters; // Sagas whose last chapter was just offered, and their controllers
    for (const HeldSagas::Raised &saga : raised) {
        auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(saga.controllerId, nullptr));
        if (!player || player->getConceded()) {
            continue; // they left while the chapters were held (CR 800.4a)
        }
        Server_Card *card = saga.card.data();
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        if (!zone || !zone->getCards().contains(card)) {
            // A token that ceased to exist while its chapters were held: an offer from it could never be resolved. The
            // object itself may linger until the command is over.
            gaplog::noteResolveGap(game, QStringLiteral("trigger:chapter-source-gone"), saga.name, {}, {}, {},
                                   QStringLiteral("trigger"));
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
            notice.set_card_name(saga.name.toStdString());
            notice.set_reason("it left before its chapter could be put on the stack; do the chapter by hand");
            ges.enqueueGameEvent(notice, saga.controllerId);
            continue;
        }
        rules::SagaSpec spec;
        if (!isSaga(*library, card, &spec)) {
            continue;
        }
        const rules::CardFace *face = serverrules::faceOf(*library, card);
        for (const int chapter : rules::chaptersReached(saga.was, saga.now, spec.chapterCount)) {
            if (chapter < saga.skipBelow) {
                continue;
            }
            const bool offered = batch.offer(player, card, rules::kChapterOfferBase + chapter,
                                             QStringLiteral("%1 Resolve to run it, or move it away to decline.")
                                                 .arg(rules::chapterText(*face, spec, chapter, card->getName())));
            if (offered && chapter == spec.chapterCount - 1) {
                finalChapters.append({card, saga.controllerId});
            }
        }
    }
    batch.finish();
    // "Whenever the final chapter of a Saga you control triggers": the Saga is the subject of the event.
    QList<TriggerEvent> events;
    for (const auto &entry : finalChapters) {
        TriggerEvent event;
        event.kind = rules::TriggerSpec::Event::ChapterTriggered;
        event.subject = entry.first;
        event.name = entry.first->getName();
        event.activeFace = entry.first->getActiveFace();
        event.providerId = entry.first->getProviderId();
        event.controllerId = entry.second;
        event.facts = serverrules::factsOf(*library, entry.first, true); // TriggeredSpellAbility$CardManaCost
        events.append(event);
    }
    if (!events.isEmpty()) {
        ::offerTriggers(game, events, ges);
    }
}

} // namespace

SagaLoreWatch::SagaLoreWatch(Server_Game *_game) : game(_game)
{
    const rules::CardScriptLibrary *library = libraryOf(game);
    if (!library || !game->getGameStarted()) {
        return;
    }
    active = true;
    game->setSagaLoreWatchOpen(true);
    for (Server_Player *player : serverrules::livePlayers(game)) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            if (!serverrules::exists(card)) {
                continue; // PHASING
            }
            const int lore = card->getCounter(loreCounterId());
            if (lore > 0) {
                before.append({card, lore});
            }
        }
    }
}

SagaLoreWatch::~SagaLoreWatch()
{
    if (active) {
        game->setSagaLoreWatchOpen(false);
    }
}

QList<HeldSagas::Raised> SagaLoreWatch::takeRaised()
{
    QList<HeldSagas::Raised> raised;
    const rules::CardScriptLibrary *library = libraryOf(game);
    if (!active || !library) {
        return raised;
    }
    game->setSagaLoreWatchOpen(false); // from here on, lore added (an auto-advance into main 1) offers its own chapters
    QHash<const Server_Card *, int> oldLore;
    for (const auto &entry : before) {
        if (entry.first) {
            oldLore.insert(entry.first.data(), entry.second);
        }
    }
    for (Server_Player *player : serverrules::livePlayers(game)) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            if (!serverrules::exists(card)) {
                continue; // PHASING
            }
            const int lore = card->getCounter(loreCounterId());
            const int was = oldLore.value(card, 0);
            rules::SagaSpec spec;
            if (lore > was && isSaga(*library, card, &spec)) {
                // Read ahead: the chapters before the one chosen are skipped, not offered.
                raised.append({card, card->getName(), player->getPlayerId(), was, lore, game->sagaReadAheadOf(card)});
            }
        }
    }
    return raised;
}

void SagaLoreWatch::offerChapters(GameEventStorage &ges, QList<QPair<int, int>> *made)
{
    offerRaised(game, takeRaised(), ges, made);
}

void SagaLoreWatch::holdChapters(HeldSagas &held)
{
    held.raised.append(takeRaised());
}

void offerHeldSagas(Server_Game *game, const HeldSagas &held, GameEventStorage &ges, QList<QPair<int, int>> *made)
{
    offerSagaEntry(game, held.readAhead, ges, made);
    offerRaised(game, held.raised, ges, made);
}

void offerSagaEntry(Server_Game *game,
                    const QList<QPointer<QObject>> &entered,
                    GameEventStorage &ges,
                    QList<QPair<int, int>> *madeOffers,
                    HeldSagas *held)
{
    const rules::CardScriptLibrary *library = libraryOf(game);
    if (!library || entered.isEmpty()) {
        return;
    }
    Batch batch{game, &ges};
    batch.made = madeOffers;
    for (const QPointer<QObject> &object : entered) {
        auto *card = qobject_cast<Server_Card *>(object.data());
        Server_CardZone *table = card ? card->getZone() : nullptr;
        auto *controller = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
        rules::SagaSpec spec;
        if (!controller || controller->getConceded() || table->getName() != QLatin1String(ZoneNames::TABLE) ||
            !isSaga(*library, card, &spec, game) || card->getCounter(loreCounterId()) >= spec.chapterCount) {
            continue;
        }
        if (held && spec.readAhead) {
            held->readAhead.append(object);
            continue;
        }
        enterSaga(batch, controller, card, spec, card->getName());
    }
    batch.finish();
}

void offerSagaDrawLore(Server_Game *game, int turnPlayerId, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = libraryOf(game);
    auto *controller =
        library ? qobject_cast<Server_Player *>(game->getPlayers().value(turnPlayerId, nullptr)) : nullptr;
    Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!table || controller->getConceded()) {
        return;
    }
    // Inside a command the command's watch offers the chapters this reaches; otherwise (a step auto-advance after
    // that watch ran, or a phase change outside a command) a watch of our own does.
    std::optional<SagaLoreWatch> own;
    if (!game->getSagaLoreWatchOpen()) {
        own.emplace(game);
    }
    for (Server_Card *card : table->getCards()) {
        if (!serverrules::exists(card)) {
            continue; // PHASING
        }
        rules::SagaSpec spec;
        if (isSaga(*library, card, &spec) && card->getCounter(loreCounterId()) < spec.chapterCount) {
            addTurnLore(*library, controller, card, ges);
        }
    }
    if (own) {
        own->offerChapters(ges);
    }
}

int sagaChaptersAwaitingSacrifice(const Server_Card *card, const rules::CardFace &face, Server_Player *controller)
{
    if (card->getFaceDown() || card->isOfferedTrigger() || card->getCounter(loreCounterId()) <= 0) {
        return 0;
    }
    const rules::SagaSpec spec = rules::SagaSpec::parse(face);
    if (!spec.isSupported() || card->getCounter(loreCounterId()) < spec.chapterCount) {
        return 0;
    }
    // A chapter ability of this Saga still on the stack keeps it on the battlefield. The offer can wait on
    // another player's stack: a Saga that changed controller after its chapter was offered still has it pending.
    Server_Game *game = controller ? controller->getGame() : nullptr;
    for (const Server_Player *player : game ? serverrules::livePlayers(game) : QList<Server_Player *>()) {
        const Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK) : nullptr;
        for (const Server_Card *token : stack ? stack->getCards() : QList<Server_Card *>()) {
            if (token->isOfferedTrigger() && token->getOfferedTrigger() >= rules::kChapterOfferBase &&
                token->getOfferedTriggerSource() == card) {
                return 0;
            }
        }
    }
    return spec.chapterCount;
}
