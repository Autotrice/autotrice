// A library search (SEARCH-S3): the resolve side. The support side is libcockatrice/rules/effects/library_search.cpp.
// An untargeted ChangeZone out of the caster's own library. The caster picks up to ChangeNum$ cards (one by default; an
// integer, or an X / Count$ amount worked out here) among those matching ChangeType$ through a PICK_CARDS prompt that
// only they receive (everyone else gets the prompt without options), or picks none, since failing to find is always
// allowed. The cards go to the battlefield, the hand, the graveyard or exile and the library is shuffled. Everyone sees
// a LIBRARY_SEARCHED notice; it names the card only where the card is public (the battlefield, or a hand card the
// script reveals).
//
// Planning reads the library and changes nothing; the pick is stored as a card id and checked against the library when
// the resolve is planned again. Undo keeps the library order from before every shuffle, restores it, and then puts the
// picked cards back where they were.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_cant_target.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_enter_event.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "../server_trigger_offers.h"
#include "defined_choosers.h"
#include "library_moves.h"
#include "replacement_body.h"
#include "server_response_containers.h"

#include <QSet>
#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/event_attach_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/set_constraint.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;
using effectsupport::forgeZone;
using librarymoves::positionOf;

namespace
{

const QString kFamily = QStringLiteral("ChangeZone");
const QString kShuffleFamily = QStringLiteral("Shuffle");

/// The Shuffle handler's undo data: the library order the shuffle replaced (the card ids, top first).
const QString kOrderKey = QStringLiteral("order");

/// The library's order now, kept by a shuffle's undo step so its handler can put it back.
QVariantList libraryOrderOf(const Server_CardZone *deck)
{
    QVariantList order;
    if (!deck) {
        return order;
    }
    for (const Server_Card *card : deck->getCards()) {
        order.append(card->getId());
    }
    return order;
}

/// The undo step of a shuffle of @p player's library: it keeps the order the shuffle is about to replace.
ResolveUndoStep shuffleUndoStep(Server_Player *player, const Server_CardZone *deck)
{
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = kShuffleFamily;
    step.playerId = player->getPlayerId();
    step.data.insert(kOrderKey, libraryOrderOf(deck));
    return step;
}

/// The most cards one search lists in its prompt (design approach, principle 8). A library is bounded, so this is
/// above any real deck; a larger list is left to the players.
constexpr int kMaxSearchOptions = 150;

/// ORIGIN-ALT: the caster's zone an `OriginAlternative$` entry names.
QString alternativeZoneName(const QString &forge)
{
    return forge == QLatin1String("Graveyard") ? QString(ZoneNames::GRAVE)
           : forge == QLatin1String("Hand")    ? QString(ZoneNames::HAND)
                                               : QString(ZoneNames::SIDEBOARD);
}

/// Whether @p card has the keyword "While you're searching your library, you may cast CARDNAME from your library."
bool cardMayBeCastWhileSearching(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return false;
    }
    return face->keywords.contains(
        QStringLiteral("While you're searching your library, you may cast CARDNAME from your library."));
}

/// What the search does with the picked cards.
enum class SearchMode
{
    Move,     ///< to the battlefield, hand, graveyard or exile
    Remember, ///< RAMP-SEARCH: they stay in the library (revealed); the plan remembers them for the next links
    Position  ///< RAMP-SEARCH: shuffle, then put them on top (or at the bottom) of the library
};

/// The search itself: moves the picked card (if any), shuffles, and tells the table.
class LibrarySearchEffect : public PlannedEffect
{
public:
    LibrarySearchEffect(Server_Game *_game,
                        Server_Player *_player,
                        QList<int> _cardIds,
                        QString _destination,
                        bool _tapped,
                        bool _reveal,
                        QString _source,
                        SearchMode _mode = SearchMode::Move,
                        bool _shuffle = true,
                        int _libraryX = 0,
                        bool _announceEmpty = true,
                        QStringList _alsoFrom = {},
                        QHash<int, QString> _manualTableReasons = {},
                        Server_Card *_attachHost = nullptr,
                        Server_Player *_hostController = nullptr,
                        Server_Player *_attachPlayer = nullptr,
                        bool _faceDown = false,
                        Server_Player *_enterer = nullptr,
                        QString _counterType = {},
                        int _counterAmount = 0)
        : game(_game), player(_player), cardIds(std::move(_cardIds)), destination(std::move(_destination)),
          tapped(_tapped), reveal(_reveal), source(std::move(_source)), mode(_mode), shuffle(_shuffle),
          libraryX(_libraryX), announceEmpty(_announceEmpty), alsoFrom(std::move(_alsoFrom)),
          manualTableReasons(std::move(_manualTableReasons)), attachHost(_attachHost), hostController(_hostController),
          attachPlayer(_attachPlayer), faceDown(_faceDown), enterer(_enterer), counterType(std::move(_counterType)),
          counterAmount(_counterAmount)
    {
    }

    /// SEARCH-RESTRICT: this instruction looks through the library (@p forbidden false: a SearchedLibrary event) or
    /// would, but a static forbids it (the shuffle still happens). Never called for a move of already known cards or a
    /// random take, which are no search.
    void setSearch(bool forbidden)
    {
        search = forbidden ? Search::Forbidden : Search::Done;
    }

    /// #4301: the finds a hidden zone keeps (hand or library) are shown to everyone, not only named in the log.
    void setShowFinds(bool show)
    {
        showFinds = show;
    }

    /// Cast-in-search: the library card cast (put on the stack) before the search goes on, or -1.
    void setCastFirst(int cardId)
    {
        castFirstId = cardId;
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        // Q2d `GainControl$ True`: the found card enters the caster's battlefield, not the library owner's.
        Server_Player *receiver = enterer ? enterer : player;
        Server_CardZone *to = receiver->getZones().value(destination);
        if (!deck || !to) {
            return;
        }
        // Mode$ SearchedLibrary: this instruction searched the player's library, once, even when nothing was found
        // (CR 701.23: failing to find is still a search). The player named is the library's owner and searcher.
        if (game && game->getAutomateCardEffects() && search == Search::Done) {
            TriggerEvent event;
            event.kind = rules::TriggerSpec::Event::SearchedLibrary;
            event.controllerId = player->getPlayerId();
            event.turnPlayerId = game->getActivePlayer();
            game->noteTriggerEvent(event);
        }
        auto shuffleLibrary = [&]() {
            undoSteps.append(shuffleUndoStep(player, deck)); // keeps the order this shuffle replaces
            Command_Shuffle command;
            command.set_zone_name(ZoneNames::DECK);
            ResponseContainer shuffleRc(0);
            player->cmdShuffle(command, shuffleRc, ges); // the shuffle event, and a revealed top card, as by hand
        };
        if (mode == SearchMode::Position && shuffle) {
            shuffleLibrary(); // "shuffle and put the card on top": the shuffle comes first
        }
        QList<ResolveUndoStep> moveSteps; // one per moved card: undo puts it back at its slot
        if (castFirstId >= 0) {
            // The spell is cast while the search is open: it goes to the stack before the picks and the shuffle.
            Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
            const int castPos = positionOf(deck, castFirstId);
            if (stack && castPos >= 0) {
                Server_Card *spell = deck->getCards().at(castPos);
                const QString spellName = spell->getName();
                CardToMove castMove;
                castMove.set_card_id(castPos);
                if (mutators::moveCard(player, ges, deck, {&castMove}, stack, int(stack->getCards().size()), 0) ==
                    Response::RespOk) {
                    ResolveUndoStep castStep;
                    castStep.kind = ResolveUndoStep::Handler;
                    castStep.handler = kFamily;
                    castStep.playerId = player->getPlayerId();
                    castStep.cardId = spell->getId();
                    castStep.data.insert(QStringLiteral("search"), true);
                    castStep.data.insert(QStringLiteral("origin"), QString(ZoneNames::DECK));
                    castStep.data.insert(QStringLiteral("zone"), QString(ZoneNames::STACK));
                    castStep.data.insert(QStringLiteral("holder"), player->getPlayerId());
                    castStep.data.insert(QStringLiteral("slot"), castPos);
                    castStep.data.insert(QStringLiteral("name"), spellName);
                    moveSteps.append(castStep);
                }
            }
        }
        int foundCount = 0;
        int foundId = -1;
        QStringList foundNames;
        QList<Server_Card *> foundCards;
        for (const int cardId : cardIds) {
            Server_CardZone *from = deck;
            int pos = positionOf(from, cardId);
            for (int i = 0; pos < 0 && i < alsoFrom.size(); ++i) {
                from = player->getZones().value(alsoFrom[i]);
                pos = from ? positionOf(from, cardId) : -1;
            }
            if (pos < 0) {
                continue;
            }
            Server_Card *card = from->getCards().at(pos);
            const QString name = card->getName();
            const QString origin = from->getName();
            int pickedId = cardId; // the card's id where it ends up: a move may give it a new one
            if (mode != SearchMode::Remember) {
                // An "enters under the control of an opponent of your choice" card can't be put onto a battlefield by
                // a search: refuse before it moves rather than leave it under the searcher.
                if (to->getName() == QLatin1String(ZoneNames::TABLE) &&
                    EnterBatch::refuseUnhonourableHandEntry(game, receiver, card, ges)) {
                    continue;
                }
                CardToMove move;
                // hidden zones (library, sideboard) address cards by position, the others by id
                move.set_card_id(from->getType() == ServerInfo_Zone::HiddenZone ? pos : cardId);
                if (faceDown) {
                    move.set_face_down(true); // Q2c: exiled face down, known to its owner alone
                }
                const int x = mode == SearchMode::Position ? libraryX : 0;
                if (mutators::moveCard(receiver, ges, from, {&move}, to, x,
                                       to->getName() == QLatin1String(ZoneNames::TABLE) ? kAutoTableRow : 0) !=
                    Response::RespOk) {
                    continue;
                }
                // A face-down or cross-player move gives the card a new id, read here after the move.
                ResolveUndoStep moveStep;
                moveStep.kind = ResolveUndoStep::Handler;
                moveStep.handler = kFamily;
                moveStep.playerId = player->getPlayerId();
                moveStep.cardId = card->getId();
                moveStep.data.insert(QStringLiteral("search"), true);
                moveStep.data.insert(QStringLiteral("origin"), origin);
                moveStep.data.insert(QStringLiteral("zone"), destination);
                moveStep.data.insert(QStringLiteral("holder"), receiver->getPlayerId());
                moveStep.data.insert(QStringLiteral("slot"), pos);
                moveStep.data.insert(QStringLiteral("name"), name);
                if (mode == SearchMode::Position && libraryX == -1) {
                    moveStep.data.insert(QStringLiteral("bottom"), true); // it went to the bottom, not the top
                }
                moveSteps.append(moveStep);
                pickedId = card->getId(); // read after the move: cross-player and face-down moves give a new id
            }
            ++foundCount;
            foundId = pickedId;
            foundNames.append(name);
            foundCards.append(card);
            if (mode == SearchMode::Move && destination == QLatin1String(ZoneNames::TABLE)) {
                const Server_Card *entered = to->getCard(pickedId);
                if (tapped && entered && !entered->getTapped()) {
                    mutators::setCardTapped(receiver, ges, pickedId, true, false);
                }
                if (entered && !counterType.isEmpty() && counterAmount > 0) {
                    // `WithCountersType$`: like Tapped$, state of this battlefield visit: undo moves the card back
                    // and that clears the counters, so the step needs no counter undo of its own.
                    for (const QString &eachType : counterType.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                        const int landing = effecthandlers::enterCounterCount(receiver->getGame(), entered, receiver,
                                                                              eachType.trimmed(), counterAmount);
                        if (landing > 0) {
                            (void)mutators::setCardCounterByType(ges, receiver->getPlayerId(), to,
                                                                 const_cast<Server_Card *>(entered), eachType.trimmed(),
                                                                 landing);
                        }
                    }
                }
                if (entered && attachHost) {
                    // B3 `AttachedTo$`: the pick enters the battlefield, then is attached to the host. Undo needs no
                    // step of its own: the card leaving the battlefield detaches it.
                    effecthandlers::attachEnteredCard(ges, receiver, player, const_cast<Server_Card *>(entered),
                                                      attachHost, hostController);
                }
                if (entered && attachPlayer) {
                    // B5 `AttachedToPlayer$`: a Curse enters, then is attached to the player. Leaving the battlefield
                    // clears the attachment, so undo needs no step of its own.
                    const_cast<Server_Card *>(entered)->setEnchantedPlayerId(attachPlayer->getPlayerId());
                    Event_AttachCard attach;
                    attach.set_start_zone(ZoneNames::TABLE);
                    attach.set_card_id(pickedId);
                    attach.set_target_player_id(attachPlayer->getPlayerId());
                    ges.enqueueGameEvent(attach, receiver->getPlayerId());
                    Event_GameLogNotice attached;
                    attached.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
                    attached.set_card_id(pickedId);
                    attached.set_card_name(nameOf(entered).toStdString());
                    attached.set_reason(attachPlayer->getPlayerName().toStdString());
                    ges.enqueueGameEvent(attached, receiver->getPlayerId());
                }
                if (entered) {
                    if (const QString reason = manualTableReasons.value(cardId); !reason.isEmpty()) {
                        effecthandlers::emitManualEnterNotice(ges, receiver->getPlayerId(), entered, reason);
                    }
                }
            }
        }
        const bool found = foundCount > 0;

        // CR 701.20: "reveal it". Sent once the cards are where they go, so clients show them there; before a final
        // shuffle, so a card left in the library doesn't give away where it ends up.
        if (showFinds && found && !faceDown) {
            Server_Player *holder = mode == SearchMode::Remember ? player : receiver;
            Server_CardZone *zone = mode == SearchMode::Remember ? deck : to;
            QList<int> shownIds; // a library addresses its cards by position
            for (const Server_Card *card : std::as_const(foundCards)) {
                shownIds.append(zone->getType() == ServerInfo_Zone::HiddenZone ? positionOf(zone, card->getId())
                                                                               : card->getId());
            }
            holder->revealCards(zone, foundCards, shownIds, false, -1, false, ges);
        }

        // Undo runs the steps backwards: a card moved before a shuffle is recorded before it (the order comes back
        // first, then the card), while a shuffle before a move is already recorded first (the card comes back first).
        int topDepth = 0; // cards put on top of a library are undone top first, so the last moved is checked first
        for (int i = moveSteps.size() - 1; i >= 0; --i) {
            if (moveSteps[i].data.value(QStringLiteral("zone")).toString() == QLatin1String(ZoneNames::DECK)) {
                moveSteps[i].data.insert(QStringLiteral("depth"), topDepth++);
            }
        }
        for (const ResolveUndoStep &moveStep : moveSteps) {
            undoSteps.append(moveStep);
        }
        // The shuffle comes last, so the library's order says nothing about where the card was. A search that
        // leaves its finds in the library (Remember) shuffles too; Position shuffled before the move.
        if (mode != SearchMode::Position && shuffle) {
            shuffleLibrary();
        }

        if (!found && !announceEmpty) {
            return; // a later link of a split search: the first link already announced the search
        }
        const bool movesOut = mode == SearchMode::Move;
        const bool isPublic =
            found && !faceDown && (movesOut ? (destination != QLatin1String(ZoneNames::HAND) || reveal) : reveal);
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::LIBRARY_SEARCHED);
        notice.set_card_name(source.toStdString());
        notice.set_zone_name(destination.toStdString());
        notice.set_value(foundCount);
        notice.set_card_id(movesOut && isPublic && foundCount == 1 ? foundId : -1);
        QString reason;
        if (!found && search == Search::Forbidden) {
            reason = QStringLiteral("%1 can't search their library").arg(player->getPlayerName());
        } else if (!found) {
            reason = QStringLiteral("%1 searched their library and found nothing").arg(player->getPlayerName());
        } else if (isPublic) {
            reason = QStringLiteral("%1 searched their library and found %2")
                         .arg(player->getPlayerName(), foundNames.join(QStringLiteral(", ")));
        } else {
            reason = QStringLiteral("%1 searched their library and found %2 card(s)")
                         .arg(player->getPlayerName())
                         .arg(foundCount);
        }
        notice.set_reason(reason.toStdString());
        ges.enqueueGameEvent(notice, player->getPlayerId());
    }

private:
    Server_Game *game;
    Server_Player *player;
    QList<int> cardIds; ///< the picked cards' ids; empty when nothing is taken
    QString destination;
    bool tapped;
    bool reveal;
    bool showFinds = false;
    QString source;
    SearchMode mode;
    bool shuffle;
    int libraryX;
    bool announceEmpty;
    int castFirstId = -1;                   ///< cast-in-search: the library card put on the stack first
    QStringList alsoFrom;                   ///< ORIGIN-ALT: zones searched besides the library
    QHash<int, QString> manualTableReasons; ///< card id -> manual follow-up notice after entering the battlefield
    Server_Card *attachHost;                ///< B3 `AttachedTo$`: the permanent the pick is attached to, or null
    Server_Player *hostController;          ///< whose battlefield attachHost is on
    Server_Player *attachPlayer;            ///< B5 `AttachedToPlayer$`: the player the Curse is attached to, or null
    bool faceDown;                          ///< Q2c `ExileFaceDown$ True`: the picked cards are exiled face down
    Server_Player *enterer; ///< Q2d `GainControl$ True`: who receives the found cards on the battlefield
    QString counterType;    ///< ZONE-MOVE-OPTIONS `WithCountersType$`: counters each found card enters with.
    int counterAmount;      ///< `WithCountersAmount$` (1 when only the type is given).
    enum class Search
    {
        None,
        Done,
        Forbidden,
    };
    Search search = Search::None; ///< SEARCH-RESTRICT: see setSearch
};

/// ZO1: one named library card (`Defined$ TopOfLibrary`) goes to the hand, graveyard or exile (face down on request),
/// or to the bottom of the library. No shuffle, so the undo records where the card lay and puts it back there.
class NamedLibraryMoveEffect : public PlannedEffect
{
public:
    /// @p _remembered (Q6b `RememberChanged$ True`): the card moved is remembered as it runs, for the later links of
    /// the resolve (the top card is picked when the effect runs, not when it is planned). @p _planned is the card the
    /// planning pass remembered: if another link changed the top since, it is swapped for the one really moved.
    NamedLibraryMoveEffect(Server_Player *_player,
                           QString _destination,
                           bool _faceDown,
                           RememberedCards *_remembered = nullptr,
                           Server_Card *_planned = nullptr,
                           bool _fromBottom = false)
        : player(_player), destination(std::move(_destination)), faceDown(_faceDown), remembered(_remembered),
          planned(_planned), fromBottom(_fromBottom)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(destination);
        if (!to || !deck || deck->getCards().isEmpty()) {
            return; // "the top card of your library" as the line resolves: an earlier link may have taken it
        }
        // T8-811: `Defined$ BottomOfLibrary` takes the last card; the undo puts it back at that index.
        const int pos = fromBottom ? int(deck->getCards().size()) - 1 : 0;
        Server_Card *card = deck->getCards().at(pos);
        const int oldId = card->getId();
        const bool bottom = destination == QLatin1String(ZoneNames::DECK);
        CardToMove move;
        move.set_card_id(pos); // a library is addressed by position
        if (faceDown) {
            move.set_face_down(true);
        }
        const QString name = card->getName();
        if (mutators::moveCard(player, ges, deck, {&move}, to, bottom ? -1 : 0, 0) != Response::RespOk) {
            return;
        }
        if (remembered) {
            if (planned && planned != card) {
                remembered->cards.removeAll(planned); // an earlier link changed the top since it was planned
            }
            if (!remembered->cards.contains(card)) {
                remembered->cards.append(card);
            }
            remembered->produced = true;
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = player->getPlayerId();
        step.data.insert(QStringLiteral("libMove"), true);
        step.data.insert(QStringLiteral("zone"), destination);
        step.data.insert(QStringLiteral("pos"), pos);
        step.data.insert(QStringLiteral("oldId"), oldId);
        step.data.insert(QStringLiteral("newId"), card->getId()); // a face-down move gives the card a new id
        step.data.insert(QStringLiteral("name"), name);
        undoSteps.append(step);
    }

private:
    Server_Player *player;
    QString destination;
    bool faceDown;
    RememberedCards *remembered; ///< Q6b: where a moved top card is remembered, or null
    Server_Card *planned;        ///< Q6b: the top card the planning pass remembered, or null
    bool fromBottom;             ///< T8-811: the card is the bottom of the library, not the top
};

/// `DB$ Shuffle`: the caster shuffles their library.
class ShuffleEffect : public PlannedEffect
{
public:
    explicit ShuffleEffect(Server_Player *_player) : player(_player)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (Server_CardZone *deck = player->getZones().value(ZoneNames::DECK)) {
            undoSteps.append(shuffleUndoStep(player, deck)); // keeps the order this shuffle replaces
        }
        Command_Shuffle shuffle;
        shuffle.set_zone_name(ZoneNames::DECK);
        ResponseContainer rc(0);
        player->cmdShuffle(shuffle, rc, ges);
    }

private:
    Server_Player *player;
};

/// Whether a Forge boolean parameter is True; absent is false.
bool paramTrue(const rules::ScriptAbility &link, const QString &key)
{
    return link.param(key).trimmed() == QLatin1String("True");
}

} // namespace

namespace
{

/// The names `SameNameAsEach$ ChosenCard | Valid <selector>` refers to, one per permanent. A face-down permanent has
/// no name, so nothing shares it. A copy's name isn't read, so a copy among them leaves the names unknown.
QString referencedNames(const QString &value, const EffectPlanContext &ctx, QStringList &names)
{
    const QString unknown =
        QStringLiteral("can't tell which permanents the found cards are named after; search by hand");
    if (value == QLatin1String("ChosenCard")) {
        if (!ctx.remembered || !ctx.remembered->chosenProduced) {
            return unknown;
        }
        for (const Server_Card *card : ctx.remembered->chosen) {
            if (!card->getCopyOf().isEmpty()) {
                return unknown; // CR 707.2: a copy's name is the copied one, which isn't read here
            }
            if (!card->getFaceDown()) {
                names.append(ctx.library->realName(card->getName()));
            }
        }
        return {};
    }
    const rules::ValidSelector selector = rules::ValidSelector::parse(value.mid(6).trimmed(), true, true, true, true);
    if (!value.startsWith(QLatin1String("Valid ")) || !selector.isSupported()) {
        return unknown;
    }
    for (Server_Player *player : ctx.players) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            if (!serverrules::exists(card)) {
                continue;
            }
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, player == ctx.caster,
                                                          card == ctx.sourcePermanent, false, ctx.sourcePermanent);
            facts.targetPlayerKnown = ctx.targetPlayer != nullptr;
            facts.controlledByTarget = ctx.targetPlayer == player;
            effectsupport::applyEffectTargetFacts(facts, ctx, card);
            const rules::Match match = selector.matches(facts);
            if (match == rules::Match::Unknown) {
                return unknown;
            }
            if (match == rules::Match::Yes && !card->getCopyOf().isEmpty()) {
                return unknown; // CR 707.2: a copy's name is the copied one, which isn't read here
            }
            if (match == rules::Match::Yes && !card->getFaceDown()) {
                names.append(ctx.library->realName(card->getName()));
            }
        }
    }
    return {};
}

/// One search of @p searcher's library (the whole of a `ChangeZone` out of a library for that player). B2: @p chooser
/// picks the cards (the library's owner unless `Chooser$` names another player); then only a plain move into the
/// owner's hand, graveyard or exile is read, and only the chooser sees the library's cards.
QString planSearchBy(const rules::ScriptAbility &link,
                     const rules::ZoneMoveSpec &spec,
                     const EffectPlanContext &ctx,
                     Server_Player *searcher,
                     Server_Player *chooser,
                     EffectPlan &out)
{
    // `FoundSearchingLibrary$` lines concern a player searching their own library (not one whose library another
    // player searches): judged before the control static below swaps the chooser.
    const bool searchesOwnLibrary = !chooser || chooser == searcher;
    // SEARCH-CONTROL (CR 722.2): while a player searches their own library, a battlefield static (Opposition Agent)
    // makes its controller answer the choices; the searcher still shuffles. The controller also sees the searcher's
    // view while the search question is open.
    Server_Player *searchController = nullptr;
    if (ctx.game && searcher && (!chooser || chooser == searcher)) {
        if (Server_Player *controller = ctx.game->searchControllerOf(searcher)) {
            chooser = controller;
            searchController = controller;
        }
    }
    const auto markSearchPrompt = [&](PromptSpec &prompt) {
        if (!searchController) {
            return;
        }
        prompt.responderId = searchController->getPlayerId();
        prompt.searchSearcherId = searcher->getPlayerId();
    };
    const QString manual = QStringLiteral("this library search is not resolved by the server yet");
    using Zone = rules::ZoneMoveSpec::Zone;
    const bool otherChooser = chooser && chooser != searcher;
    // Q2a: another chooser may pick a card that stays in the library and is remembered for a later link
    // (Knowledge Exploitation: `Reveal$ True`, no position).
    const bool remembersInLibrary =
        spec.destination == Zone::Library && spec.rememberChanged && !spec.hasLibraryPosition && !spec.tapped;
    // Another chooser: the owner's hand, graveyard, exile or library top/bottom. The battlefield (who controls the
    // card, ETB for the owner) and other origin zones stay manual; so does a library move that isn't a position.
    // Q2d: the chooser taking the found card onto their own battlefield (`GainControl$ True`) is read below.
    if (otherChooser && (!spec.originAlternatives.isEmpty() ||
                         (spec.destination == Zone::Library && !remembersInLibrary &&
                          (!spec.hasLibraryPosition || spec.rememberChanged)) ||
                         (spec.reorder && spec.destination != Zone::Library))) {
        return manual;
    }
    // RAMP-SEARCH: a search may end with the cards left in the library (remembered for the next links: "reveal them,
    // put one onto the battlefield and the other into your hand") or with the pick put on top or at the bottom after
    // the shuffle.
    SearchMode mode = SearchMode::Move;
    if (spec.destination == Zone::Library) {
        // No LibraryPosition$ is the top: the pick goes back on top of the shuffled library (Sterling Grove).
        const bool topOrBottom = !spec.hasLibraryPosition || spec.libraryPosition == 0 || spec.libraryPosition == -1;
        if (spec.rememberChanged && !spec.hasLibraryPosition && !spec.tapped) {
            mode = SearchMode::Remember;
        } else if (topOrBottom && !spec.tapped) {
            // `RememberChanged$ True` with a position: the pick is remembered where it was put, for a later link.
            mode = SearchMode::Position;
        } else {
            return manual;
        }
    } else if (spec.destination != Zone::Battlefield && spec.destination != Zone::Hand &&
               spec.destination != Zone::Graveyard && spec.destination != Zone::Exile) {
        return manual;
    }
    int wanted = 1; // ChangeNum$: an integer, or an X / Count$ amount worked out from the board now (0 takes nothing)
    if (!effectsupport::amountOf(link, QStringLiteral("ChangeNum"), ctx, &wanted, QStringLiteral("1")) || wanted < 0 ||
        !spec.defined.isEmpty()) {
        return manual;
    }
    // Q2d `GainControl$ True`: the caster takes the found card onto their own battlefield (Acquire, Bribery).
    Server_Player *receiver = nullptr;
    if (spec.gainControl && spec.destination == Zone::Battlefield) {
        receiver = ctx.caster;
        // `GainControl$ Targeted | ParentTarget | <one player>`: the named player takes the found card (Yavimaya
        // Dryad).
        const QString who = spec.gainControlWho.trimmed();
        if (who != QLatin1String("True") && who != QLatin1String("You")) {
            QList<Server_Player *> named;
            if (who == QLatin1String("ParentTarget")) {
                effecthandlers::parentTargetPlayers(ctx, named);
            } else if (const QString reason =
                           definedresolver::resolvePlayers(rules::PlayerSpec::parse(who), ctx, named);
                       !reason.isEmpty()) {
                return reason;
            }
            if (named.size() != 1) {
                return QStringLiteral("can't tell who gets the found card; resolve it by hand");
            }
            receiver = named.first();
        }
        if (!receiver || receiver->getConceded()) {
            return QStringLiteral("can't tell who gets the found card; resolve it by hand");
        }
    }
    // `Shuffle$ False` is automated only when a later link shuffles (the support check); the move itself doesn't.
    // `NoShuffle$ True` is the same: a later link shuffles.
    // `ShuffleNonMandatory$` is Forge's mark that the shuffle is conditional (an optional search's "if you do,
    // shuffle"), never a question: Forge's ChangeZoneEffect sets shuffleMandatory = false for it when the search
    // didn't happen, and ordinary tutors carry it too. A declined search never gets here (the resolver's
    // `Optional$` confirm answers first), so the library is shuffled unless the script says `Shuffle$ False` or a
    // later link does it.
    bool shuffle = link.param(QStringLiteral("Shuffle")).trimmed() != QLatin1String("False") && !spec.noShuffle;
    Zone destinationZone = spec.destination;
    if (!spec.destAltSVar.isEmpty() && spec.alternativeDestination) {
        // T8-131: `DestAltSVar$ [MANDATORY] <expr>` picks between the two destinations when the search is planned.
        // Without MANDATORY the searcher chooses; the answer is kept, so a re-plan asks nothing again.
        int value = 0;
        if (!effectsupport::evalAmount(spec.destAltSVar, ctx, &value)) {
            return manual;
        }
        bool useAlternative = spec.destAltSVarCompare.test(value, spec.destAltSVarCompare.value);
        if (useAlternative && !spec.destAltSVarMandatory) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.responderId = searcher ? searcher->getPlayerId() : 0;
            markSearchPrompt(prompt);
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = QStringLiteral("Put the found card(s) into the alternative zone?");
            prompt.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                              {QStringLiteral("no"), QStringLiteral("No")}};
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the question is pending
            }
            useAlternative = keys.value(0) == QLatin1String("yes");
        }
        if (useAlternative) {
            destinationZone = *spec.alternativeDestination;
        }
    } else if (spec.hasAlternative && spec.alternativeGraveyard && spec.destination == Zone::Hand) {
        // Q6c `DestinationAlternative$ Graveyard` ("put it into your hand or graveyard"): the searcher picks now.
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickMode;
        prompt.responderId = searcher ? searcher->getPlayerId() : 0;
        markSearchPrompt(prompt);
        prompt.min = 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Put the found card into your hand or graveyard?");
        PromptOption hand;
        hand.key = QStringLiteral("hand");
        hand.label = QStringLiteral("Into your hand");
        PromptOption grave;
        grave.key = QStringLiteral("graveyard");
        grave.label = QStringLiteral("Into your graveyard");
        prompt.options = {hand, grave};
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            return {}; // the question is pending
        }
        if (keys.size() != 1 || (keys.first() != hand.key && keys.first() != grave.key)) {
            return QStringLiteral("pick the hand or the graveyard");
        }
        if (keys.first() == grave.key) {
            destinationZone = Zone::Graveyard;
        }
    }
    QString destination = destinationZone == Zone::Battlefield ? QString(ZoneNames::TABLE)
                          : destinationZone == Zone::Hand      ? QString(ZoneNames::HAND)
                          : destinationZone == Zone::Graveyard ? QString(ZoneNames::GRAVE)
                          : destinationZone == Zone::Library   ? QString(ZoneNames::DECK)
                                                               : QString(ZoneNames::EXILE);
    Server_CardZone *deck = searcher ? searcher->getZones().value(ZoneNames::DECK) : nullptr;
    if (!deck) {
        return QStringLiteral("the library is unavailable");
    }
    // B3 `AttachedTo$ Self | ParentTarget`: the permanent the found card enters attached to, worked out now. T6: an
    // alternative origin (graveyard/hand beside the library) changes nothing: the host is fixed before the search.
    Server_Card *attachHost = nullptr;
    Server_Player *attachController = nullptr;
    if (!spec.attachedTo.isEmpty()) {
        if (spec.destination != Zone::Battlefield || otherChooser || wanted != 1) {
            return manual;
        }
        if (spec.attachedTo == QLatin1String("Self")) {
            attachHost = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
        } else if (spec.attachedTo == QLatin1String("ParentTarget") && ctx.parentTargets.size() == 1) {
            attachHost = ctx.parentTargets.first().card;
        }
        Server_CardZone *hostZone = attachHost ? attachHost->getZone() : nullptr;
        if (hostZone && hostZone->getName() == QLatin1String(ZoneNames::TABLE)) {
            attachController = qobject_cast<Server_Player *>(hostZone->getPlayer());
        }
        if (!attachHost || !attachController) {
            return QStringLiteral("the permanent to attach to is gone or can't be told; resolve it by hand");
        }
    }
    // B5 `AttachedToPlayer$ Targeted`: the player the parent link targeted; `EnchantedPlayer`: the player the source
    // Aura (a Curse) is attached to. Every card the search can find must be a Curse that can enchant them (checked
    // against the candidates below).
    Server_Player *attachPlayer = nullptr;
    if (!spec.attachedToPlayer.isEmpty()) {
        if (spec.destination != Zone::Battlefield || otherChooser || !spec.originAlternatives.isEmpty() ||
            wanted != 1 || !spec.attachedTo.isEmpty() ||
            (spec.attachedToPlayer != QLatin1String("Targeted") &&
             spec.attachedToPlayer != QLatin1String("EnchantedPlayer"))) {
            return manual;
        }
        if (spec.attachedToPlayer == QLatin1String("Targeted")) {
            if (ctx.parentTargets.size() == 1) {
                attachPlayer = ctx.parentTargets.first().player;
            }
            if (!attachPlayer || ctx.parentTargets.first().card) {
                return QStringLiteral("the player to attach to is gone or can't be told; resolve it by hand");
            }
        } else {
            const int enchantedId = ctx.sourcePermanent ? ctx.sourcePermanent->getEnchantedPlayerId() : -1;
            for (Server_Player *p : ctx.players) {
                if (p->getPlayerId() == enchantedId) {
                    attachPlayer = p;
                }
            }
            if (!attachPlayer || attachPlayer->getConceded()) {
                return QStringLiteral("the player to attach to is gone or can't be told; resolve it by hand");
            }
        }
    }
    const QString valid = spec.changeType.isEmpty() ? QStringLiteral("Card") : spec.changeType;
    // ORIGIN-ALT: the library first, then the other zones the search may take from.
    QList<Server_CardZone *> sources{deck};
    QStringList alsoFrom;
    QString searched = QStringLiteral("library");
    for (const QString &name : spec.originAlternatives) {
        Server_CardZone *zone = searcher->getZones().value(alternativeZoneName(name));
        if (!zone) {
            return QStringLiteral("a zone to search is unavailable");
        }
        sources.append(zone);
        alsoFrom.append(zone->getName());
        searched += name == QLatin1String("Sideboard") ? QStringLiteral(", outside the game")
                                                       : QStringLiteral(", ") + name.toLower();
    }
    auto sourceOf = [&](const Server_Card *card) {
        for (Server_CardZone *zone : sources) {
            if (zone->getCards().contains(const_cast<Server_Card *>(card))) {
                return zone;
            }
        }
        return deck;
    };
    // SEARCH-RESTRICT (Mindlock Orb, Aven Mindcensor, Ashiok): read for the player doing the searching, on every link
    // that looks through the library. `NoLooking$ True` (the later links of a split search pick among what the first
    // one found) and a random take are no search.
    const bool looks = !spec.atRandom && !paramTrue(link, QStringLiteral("NoLooking"));
    serverrules::SearchRestriction restriction;
    if (looks) {
        restriction = serverrules::librarySearchRestriction(ctx.game, *ctx.library, otherChooser ? chooser : searcher,
                                                            searcher, ctx.caster ? ctx.caster->getPlayerId() : -1);
    }
    QList<Server_Card *> pool;
    // `ChooseFromDefined$ TopThirdOfLibrary`: only the top third (rounded up) of the library is searched.
    const int topDivisor = rules::topFractionOfLibraryDivisor(spec.chooseFromDefined);
    // `ChooseFromDefined$ Remembered`: the pick is among the cards an earlier link remembered (a TwoPiles' chosen
    // pile).
    const bool defaultRemembered = spec.chooseFromDefined.trimmed() == QLatin1String("Remembered");
    if (!spec.chooseFromDefined.isEmpty() && topDivisor == 0 && !defaultRemembered) {
        return manual;
    }
    for (Server_CardZone *zone : sources) {
        if (zone != deck) {
            pool.append(zone->getCards());
            continue;
        }
        if (restriction.cantSearch) {
            continue; // the library is not searched; it is still shuffled below
        }
        int depth = int(zone->getCards().size());
        if (topDivisor > 0) {
            depth = rules::topFractionOfLibraryCount(topDivisor, depth);
        }
        if (restriction.topOnly) {
            depth = qMin(depth, restriction.topOnlyCount);
        }
        pool.append(zone->getCards().mid(0, depth));
    }
    // SEARCH-EACH: `EACH A & B` asks once per type (failing to find any of them is allowed); a card is taken only once.
    const QStringList each = rules::eachChangeTypes(valid);
    const bool fromRemembered = each.isEmpty() && (valid.contains(QLatin1String("IsRemembered")) || defaultRemembered);
    // `SameNameAsEach$`: the names of the referenced permanents, one found card for each.
    std::optional<QStringList> references;
    if (!spec.sameNameAsEach.isEmpty()) {
        references = QStringList();
        if (const QString reason = referencedNames(spec.sameNameAsEach, ctx, *references); !reason.isEmpty()) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        wanted = int(references->size());
    }
    // What the cards taken must be like as a set.
    rules::SetConstraint constraint;
    constraint.namesFrom = references;
    constraint.shareLandType = spec.shareLandType;
    constraint.differentPowers = spec.differentPowers;
    const bool constrained = references || spec.shareLandType || spec.differentPowers;
    // KW cast-in-search (Panglacial Wurm): "While you're searching your library, you may cast CARDNAME from your
    // library." The searcher is asked first, before choosing; a yes puts the spell on the stack (execute) and the
    // search goes on without it. Payment stays by hand.
    int castInSearchId = -1;
    if (looks && !otherChooser && ctx.game && ctx.game->getAutomateCardEffects()) {
        QList<Server_Card *> castable;
        // Only the cards this search can look at: nothing when searching is forbidden, the top N when it is limited.
        for (Server_Card *card : pool) {
            if (card->getZone() == deck && !card->getFaceDown() && cardMayBeCastWhileSearching(*ctx.library, card)) {
                castable.append(card);
            }
        }
        if (!castable.isEmpty()) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.responderId = searcher->getPlayerId();
            markSearchPrompt(prompt);
            prompt.hidesAmounts = true; // the offer and its size say what the library holds
            prompt.text = QStringLiteral("While searching your library you may cast a card from it: cast it now?");
            PromptOption decline;
            decline.key = QStringLiteral("no");
            decline.label = QStringLiteral("Don't cast anything");
            prompt.options.append(decline);
            for (const Server_Card *card : castable) {
                PromptOption option;
                option.key = QStringLiteral("cast%1").arg(card->getId());
                option.label = QStringLiteral("Cast %1 from your library").arg(card->getName());
                prompt.options.append(option);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the question is pending
            }
            if (keys.size() != 1) {
                return QStringLiteral("answer whether to cast a card while searching");
            }
            if (keys.first() != decline.key) {
                bool okId = false;
                const int id = keys.first().mid(4).toInt(&okId);
                const int at = okId && keys.first().startsWith(QLatin1String("cast")) ? positionOf(deck, id) : -1;
                const Server_Card *picked = at >= 0 ? deck->getCards().at(at) : nullptr;
                if (!picked || !castable.contains(const_cast<Server_Card *>(picked))) {
                    return QStringLiteral("the card to cast is no longer in the library");
                }
                castInSearchId = id;
            }
        }
    }
    QList<Server_Card *> chosenCards;
    for (const QString &want : each.isEmpty() ? QStringList{valid} : each) {
        const rules::ValidSelector selector = rules::ValidSelector::parse(want, true, true, false, true);
        if (!selector.isSupported()) {
            return manual;
        }
        // cmcLEX style tests read X from the ability's SVar (xPaid, a sacrificed card's value, a land count, ...).
        std::optional<int> selectorX;
        if (selector.usesX()) {
            int xv = 0;
            if (!effectsupport::evalAmount(selector.xVar, ctx, &xv)) {
                return manual;
            }
            selectorX = xv;
        }
        // `X.IsRemembered`: the second half of a split search picks among the cards the first half remembered.
        if (fromRemembered && (!ctx.remembered || !ctx.remembered->produced)) {
            return QStringLiteral("this picks among cards remembered by another effect, which the server doesn't keep; "
                                  "resolve it by hand");
        }
        // Nothing names a library card in a message the table sees: a refusal reaches everyone.
        QList<Server_Card *> candidates;
        QSet<const Server_Card *> unchecked; // candidates the server couldn't check: offered by hand, marked
        int considered = 0;
        // SHARES-VALID-REF: a filter that shares with a nested `Valid <selector>` reads that reference once.
        rules::CardFacts selectorRefs;
        serverrules::fillSelectorRefFacts(selectorRefs, selector, ctx.game, *ctx.library,
                                          searcher ? searcher->getPlayerId() : -1, ctx.sourcePermanent);
        for (Server_Card *card : pool) {
            if (ctx.remembered && ctx.remembered->movedFromLibrary.contains(card)) {
                continue; // an earlier link of this plan already takes it
            }
            if (card->getId() == castInSearchId) {
                continue; // it is on its way to the stack, not part of the search
            }
            if (chosenCards.contains(card)) {
                continue; // already taken for an earlier EACH type
            }
            if (fromRemembered && !ctx.remembered->cards.contains(card)) {
                continue;
            }
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true, false);
            facts.xValue = selectorX;
            facts.selectorRefs = selectorRefs.selectorRefs;
            facts.ownerKnown = true; // a library is its owner's
            facts.youOwn = true;
            facts.rememberedKnown = ctx.remembered != nullptr;
            facts.isRemembered = ctx.remembered && ctx.remembered->cards.contains(card);
            effectsupport::applyEffectTargetFacts(facts, ctx, card);
            effectsupport::applySpellChosenType(facts, ctx.remembered); // N2: `Card.NamedCard` from a spell's name
            if (ctx.sourcePermanent && !ctx.sourcePermanent->getChosenNames().isEmpty()) {
                // Double agenda (Summoner's Bond): `NamedCard` reads every name the source permanent chose.
                facts.sourceChosenKnown = true;
                facts.sourceChosenNames = ctx.sourcePermanent->getChosenNames();
                if (facts.sourceChosenName.isEmpty()) {
                    facts.sourceChosenName = ctx.sourcePermanent->getChosenName();
                }
            }
            effectsupport::applyRememberedRef(facts, *ctx.library, ctx.remembered); // `Remembered.sameName`
            if (references && !references->contains(ctx.library->realName(card->getName()))) {
                continue;
            }
            const rules::Match m = selector.matches(facts);
            ++considered;
            if (m == rules::Match::Unknown) {
                unchecked.insert(card);
                candidates.append(card);
            } else if (m == rules::Match::Yes) {
                candidates.append(card);
            }
        }
        if (attachHost) {
            // The pick is private, so a card that can't go onto the host refuses the whole search without naming it.
            for (Server_Card *candidate : candidates) {
                if (unchecked.contains(candidate) ||
                    !effecthandlers::attachedToRefusal(ctx, candidate, receiver ? receiver : searcher, attachHost,
                                                       attachController)
                         .isEmpty()) {
                    return QStringLiteral("a card this search can find can't be attached to the permanent, or the "
                                          "server can't tell; search by hand");
                }
            }
        }
        if (attachPlayer) {
            for (Server_Card *candidate : candidates) {
                const rules::CardFace *face =
                    unchecked.contains(candidate) ? nullptr : serverrules::faceOf(*ctx.library, candidate);
                bool curse = false;
                if (face && face->types.contains(QLatin1String("Aura"))) {
                    const rules::AttachSpec attach = rules::AttachSpec::parse(*face);
                    curse = attach.enchants.size() == 1 && attach.enchants.first().playerTarget &&
                            !(attach.enchants.first().opponentOnly && attachPlayer == searcher);
                }
                if (!curse) {
                    return QStringLiteral("a card this search can find can't be attached to the player, or the "
                                          "server can't tell; search by hand");
                }
            }
        }
        if (effectsupport::tooManyUnchecked(int(unchecked.size()), considered)) {
            return QStringLiteral("%1 of %2 cards in the library can't be checked against %3; search by hand")
                .arg(unchecked.size())
                .arg(considered)
                .arg(want);
        }
        // `AtRandom$ True`: the server takes the cards itself instead of asking (the support check refused every
        // pick a player would shape). Each card gets a rank kept on the spell, so planning again after a prompt
        // answer takes the same cards instead of drawing anew.
        if (spec.atRandom) {
            if (!ctx.spell || !rng) {
                return manual;
            }
            if (!unchecked.isEmpty()) {
                return QStringLiteral("a card in the library can't be checked; search by hand");
            }
            QList<QPair<int, Server_Card *>> ranked;
            for (Server_Card *card : candidates) {
                // The keys are negative (dice rolls count from 0) and tell this pick apart from the zone pick's.
                const int rollKey = -(7000000 + searcher->getPlayerId() * 100000 + card->getId() + 1);
                std::optional<int> rank = ctx.spell->getRolledResult(rollKey);
                if (!rank) {
                    rank = int(rng->rand(0, 1000000));
                    ctx.spell->setRolledResult(rollKey, *rank);
                }
                ranked.append({*rank, card});
            }
            std::stable_sort(ranked.begin(), ranked.end(),
                             [](const auto &a, const auto &b) { return a.first < b.first; });
            for (const auto &entry : ranked.mid(0, qMin(wanted, int(candidates.size())))) {
                chosenCards.append(entry.second);
            }
            continue; // no prompt: the option limit below does not apply
        }
        if (candidates.size() > kMaxSearchOptions) {
            return QStringLiteral("more than %1 cards match; search by hand").arg(kMaxSearchOptions);
        }
        // Picking among known, remembered cards with `Mandatory$ True`: the player must take as many as the link
        // allows. Unchecked cards are never taken on the player's behalf. #1916: an unqualified search ("search your
        // library for a card", `ChangeType$ Card`) can't fail to find either (701.19b allows that only for a search
        // naming a quality), and Forge marks exactly those Mandatory.
        const bool mandatory = link.param(QStringLiteral("Mandatory")).trimmed() == QLatin1String("True");
        // Not with DifferentNames (fewer names than wanted would leave no legal answer) or ChooseFromDefined (a
        // narrower pool this search doesn't read).
        const bool mustTake =
            mandatory && (fromRemembered ||
                          (each.isEmpty() && valid == QLatin1String("Card") && !spec.differentNames && !constrained &&
                           (spec.chooseFromDefined.isEmpty() || topDivisor > 0 || defaultRemembered)));
        // WITH-TOTAL-CMC: the found cards' mana values may add up to this at most.
        bool hasCmcLimit = false;
        int cmcLimit = 0;
        if (!effectsupport::totalCmcLimit(link, ctx, &hasCmcLimit, &cmcLimit) || (hasCmcLimit && !each.isEmpty())) {
            return manual; // an EACH search asks once per type: the limit is on all of them together
        }
        const int required = (mustTake && !hasCmcLimit) ? qMin(wanted, int(candidates.size() - unchecked.size())) : 0;
        if (!hasCmcLimit && !candidates.isEmpty() && unchecked.isEmpty() && required == candidates.size()) {
            chosenCards = candidates; // nothing to choose: they all go
        } else if (!candidates.isEmpty() &&
                   wanted > 0) { // a count that works out to 0 takes nothing, but still shuffles
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = (otherChooser ? chooser : searcher)->getPlayerId(); // only the chooser sees the cards
            markSearchPrompt(prompt);
            prompt.min = required; // failing to find is always allowed, unless the cards are known
            prompt.max = qMin(wanted, int(candidates.size()));
            QString where =
                mode == SearchMode::Remember ? QStringLiteral("to reveal")
                : mode == SearchMode::Position
                    ? (spec.libraryPosition == -1 ? QStringLiteral("to put on the bottom of your library")
                                                  : QStringLiteral("to put on top of your library"))
                : destination == QLatin1String(ZoneNames::TABLE) ? QStringLiteral("to put onto the battlefield")
                : destination == QLatin1String(ZoneNames::HAND)  ? QStringLiteral("to put into your hand")
                : destination == QLatin1String(ZoneNames::GRAVE) ? QStringLiteral("to put into your graveyard")
                                                                 : QStringLiteral("to put into exile");
            if (otherChooser) {
                where.replace(QLatin1String("your "), QLatin1String("its owner's "));
            }
            const QString whose =
                otherChooser ? QStringLiteral("%1's").arg(QString::fromStdString(searcher->getUserInfo()->name()))
                             : QStringLiteral("your");
            prompt.text =
                QStringLiteral("Search %5 %1: choose %2 %3%4")
                    .arg(searched,
                         wanted == 1 ? QStringLiteral("a card") : QStringLiteral("up to %1 cards").arg(wanted), where,
                         required > 0 ? QString() : QStringLiteral(", or none"), whose) +
                (spec.differentNames && wanted > 1 ? QStringLiteral(" (different names)") : QString()) +
                (references ? QStringLiteral(" (one for each of: %1)").arg(references->join(QStringLiteral(", ")))
                            : QString()) +
                (spec.shareLandType ? QStringLiteral(" (sharing a land type)") : QString()) +
                (spec.differentPowers ? QStringLiteral(" (different powers)") : QString()) +
                (each.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(want)) +
                effectsupport::uncheckedNote(int(unchecked.size()));
            for (const Server_Card *card : candidates) {
                PromptOption o;
                o.key = QStringLiteral("c%1").arg(card->getId());
                o.label = unchecked.contains(card) ? effectsupport::uncheckedLabel(card->getName()) : card->getName();
                o.playerId = searcher->getPlayerId();
                Server_CardZone *from = sourceOf(card);
                o.zoneName = from->getName();
                o.cardId =
                    from->getType() == ServerInfo_Zone::HiddenZone ? positionOf(from, card->getId()) : card->getId();
                prompt.options.append(o);
            }
            if (hasCmcLimit) {
                prompt.text += QStringLiteral(" (total mana value %1 or less)").arg(cmcLimit);
                if (!effectsupport::budgetPromptByManaValue(prompt, cmcLimit, ctx, candidates)) {
                    return manual; // a card's mana value is unknown: the limit can't be checked
                }
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            const int before = chosenCards.size();
            for (const QString &key : keys) {
                Server_Card *picked = nullptr;
                for (Server_CardZone *zone : sources) {
                    if (const int pos = positionOf(zone, key.mid(1).toInt()); pos >= 0) {
                        picked = zone->getCards().at(pos);
                        break;
                    }
                }
                if (!picked) {
                    return QStringLiteral("the chosen card is no longer where it was");
                }
                if (!chosenCards.contains(picked)) {
                    chosenCards.append(picked);
                }
            }
            if (chosenCards.size() - before > wanted) {
                return QStringLiteral("more cards were chosen than the search allows");
            }
            // `DifferentNames$ True`: no two of the picks share a name (no card is named in the refusal).
            if (spec.differentNames) {
                QSet<QString> names;
                for (const Server_Card *picked : chosenCards) {
                    const QString name = ctx.library->realName(picked->getName());
                    if (names.contains(name)) {
                        return QStringLiteral("the chosen cards must all have different names");
                    }
                    names.insert(name);
                }
            }
            if (constrained) {
                QList<rules::CardFacts> facts;
                for (const Server_Card *picked : chosenCards) {
                    facts.append(serverrules::factsOf(*ctx.library, picked, true, false));
                }
                if (const QString bad = constraint.violation(facts); !bad.isEmpty()) {
                    return bad;
                }
            }
            // `Reorder$ True`: "shuffle and put those cards on top in any order": the first of the order is the
            // highest.
            if (spec.reorder && mode == SearchMode::Position && chosenCards.size() > 1) {
                PromptSpec order;
                order.kind = PromptSpec::OrderCards;
                order.responderId = (otherChooser ? chooser : searcher)->getPlayerId(); // the chooser orders
                markSearchPrompt(order);
                order.min = order.max = int(chosenCards.size());
                order.text =
                    spec.libraryPosition == -1
                        ? QStringLiteral("Put the cards on the bottom of your library in any order (first is highest)")
                        : QStringLiteral("Put the cards on top of your library in any order (first is on top)");
                if (otherChooser) {
                    order.text.replace(QLatin1String("your library"), QLatin1String("its owner's library"));
                }
                for (const PromptOption &option : prompt.options) {
                    if (keys.contains(option.key)) {
                        order.options.append(option);
                    }
                }
                QStringList orderKeys;
                if (!ctx.ask(order, orderKeys)) {
                    return {};
                }
                QList<Server_Card *> ordered;
                for (const QString &key : orderKeys) {
                    for (Server_Card *card : chosenCards) {
                        if (card->getId() == key.mid(1).toInt() && !ordered.contains(card)) {
                            ordered.append(card);
                        }
                    }
                }
                if (ordered.size() != chosenCards.size()) {
                    return QStringLiteral("the chosen order doesn't list every card");
                }
                chosenCards = ordered;
            }
        }
    }
    // CONNECT: `AttachAfter$ <selector>`: the found card enters, then the searcher picks a host among the permanents
    // the selector names (Quest for the Holy Relic, Stonehewer Giant). With no legal host it enters unattached; one
    // host is taken without a question. The question comes after the card pick, so it is the next stored answer.
    if (!spec.attachAfter.isEmpty() && destination == QLatin1String(ZoneNames::TABLE) && !chosenCards.isEmpty()) {
        if (receiver) {
            return manual; // the card enters another player's battlefield; "you" is not the searcher then
        }
        const rules::ValidSelector hostSelector = rules::ValidSelector::parse(spec.attachAfter);
        if (!hostSelector.isSupported()) {
            return manual;
        }
        struct HostChoice
        {
            Server_Card *card;
            Server_Player *controller;
        };
        QMap<QString, HostChoice> byKey;
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.responderId = searcher->getPlayerId();
        markSearchPrompt(prompt);
        prompt.min = 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Choose a permanent to attach the found card to");
        for (Server_Player *p : ctx.players) {
            for (Server_Card *permanent : serverrules::permanentsOf(p)) {
                if (permanent->isOfferedTrigger() || permanent->getFaceDown()) {
                    continue;
                }
                const rules::Match m =
                    hostSelector.matches(serverrules::factsOf(*ctx.library, permanent, p == searcher));
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 can host the found card; attach it by hand")
                        .arg(nameOf(permanent));
                }
                if (m != rules::Match::Yes) {
                    continue;
                }
                bool unsure = false;
                if (!effecthandlers::attachedToRefusal(ctx, chosenCards.first(), searcher, permanent, p, nullptr,
                                                       &unsure)
                         .isEmpty()) {
                    if (unsure) {
                        // The found card is private until it enters, so the reason doesn't name it.
                        return QStringLiteral("can't tell whether %1 can host the found card; resolve it by hand")
                            .arg(nameOf(permanent));
                    }
                    continue; // an illegal host (an Aura's Enchant, protection, "can't be equipped"): never offered
                }
                PromptOption option;
                option.key = QStringLiteral("c%1:%2").arg(p->getPlayerId()).arg(permanent->getId());
                option.label = nameOf(permanent);
                option.playerId = p->getPlayerId();
                option.zoneName = ZoneNames::TABLE;
                option.cardId = permanent->getId();
                prompt.options.append(option);
                byKey.insert(option.key, {permanent, p});
                if (prompt.options.size() > 40) {
                    return QStringLiteral("too many permanents can host the found card; attach it by hand");
                }
            }
        }
        if (!prompt.options.isEmpty()) {
            QString chosenKey;
            if (prompt.options.size() == 1) {
                chosenKey = prompt.options.first().key;
            } else {
                QStringList keys;
                if (!ctx.ask(prompt, keys)) {
                    return {}; // the question is pending
                }
                chosenKey = keys.first();
            }
            const HostChoice host = byKey.value(chosenKey);
            if (!host.card) {
                return QStringLiteral("the chosen permanent is no longer there; attach it by hand");
            }
            attachHost = host.card;
            attachController = host.controller;
        }
    }
    // FoundSearchingLibrary$ (Opposition Agent): a card found by the library's owner searching it is exiled instead
    // when a Moved line about found cards applies (design OPEN QUESTION 3: not for a library another player searches).
    // A line that is not about found cards but would move the card stays with blockingReplacer below. The line's
    // follow-up (the Agent's play permission) is planned for the line's controller and runs after the move.
    QList<std::shared_ptr<PlannedEffect>> foundFollowUps;
    bool foundRedirected = false;
    if ((mode == SearchMode::Move || mode == SearchMode::Position) && searchesOwnLibrary && searcher &&
        !chosenCards.isEmpty()) {
        int redirected = 0;
        bool plainLine = false;
        for (Server_Card *chosen : chosenCards) {
            if (sourceOf(chosen)->getName() != QLatin1String(ZoneNames::DECK)) {
                continue;
            }
            const QString to = forgeZone(destination);
            const effectsupport::MoveVerdict plain =
                effectsupport::automatedMove(*ctx.library, ctx.players, chosen, searcher, searcher,
                                             QStringLiteral("Library"), to)
                    .verdict;
            if (plain.blocker || plain.redirector) {
                plainLine = true;
                break; // an ordinary Moved line decides here: the blocking check below judges it as before
            }
            QList<std::shared_ptr<PlannedEffect>> followUp;
            const effectsupport::MoveFollowUpPlanner planFollowUp = [&](const effectsupport::MoveFollowUp &body) {
                // The body's "You" is the line's controller (the Agent's), not the searcher whose card moved.
                auto *lineController = body.source && body.source->getZone()
                                           ? qobject_cast<Server_Player *>(body.source->getZone()->getPlayer())
                                           : nullptr;
                if (!lineController) {
                    return QStringLiteral("the replacement's controller is not known; resolve it by hand");
                }
                return effecthandlers::planMoveBodyFollowUp(ctx.game, *ctx.library, ctx.players, {}, body,
                                                            lineController, searcher, followUp);
            };
            effectsupport::AutomatedMoveOptions moveOptions;
            moveOptions.planFollowUp = planFollowUp;
            moveOptions.foundSearching = true;
            // CR 616.1 with CR 722.2: two such lines whose controllers differ (two Agents); the player making the
            // searcher's choices picks which applies. The card is in the library, so only they (and the searcher on
            // a controlled search) see the question.
            moveOptions.ask = ctx.ask;
            moveOptions.chooserId = (chooser ? chooser : searcher)->getPlayerId();
            moveOptions.hidden = true;
            moveOptions.searchSearcherId = searchController ? searcher->getPlayerId() : -1;
            const effectsupport::AutomatedMoveResult foundMove = effectsupport::automatedMove(
                *ctx.library, ctx.players, chosen, searcher, searcher, QStringLiteral("Library"), to, moveOptions);
            if (foundMove.pending) {
                return {}; // the question is pending
            }
            const effectsupport::MoveVerdict &found = foundMove.verdict;
            if (!foundMove.refusal.isEmpty() || found.blocker) {
                return QStringLiteral("%1 changes where found cards go; resolve it by hand").arg(nameOf(found.blocker));
            }
            if (found.redirector) {
                if (found.zone != QLatin1String(ZoneNames::EXILE)) {
                    return QStringLiteral("%1 changes where found cards go; resolve it by hand")
                        .arg(nameOf(found.redirector));
                }
                ++redirected;
                foundFollowUps.append(followUp);
            }
        }
        if (!plainLine && redirected > 0) {
            if (redirected != chosenCards.size()) {
                // One destination per search: some found cards would be exiled and others not.
                return QStringLiteral("only some found cards are exiled instead; resolve it by hand");
            }
            destination = QString(ZoneNames::EXILE);
            if (mode == SearchMode::Position) {
                mode = SearchMode::Move; // the card leaves the library instead of going on top or at the bottom
            }
            receiver = nullptr; // exiled in its owner's zone: no other player receives it
            foundRedirected = true;
        } else {
            foundFollowUps.clear();
        }
    }
    QList<int> chosenIds;
    QHash<int, QString> manualTableReasons;
    for (Server_Card *chosen : chosenCards) {
        // Each card put on top covers the one before it, so the first of the order moves last.
        if (spec.reorder && mode == SearchMode::Position && spec.libraryPosition == 0) {
            chosenIds.prepend(chosen->getId());
        } else {
            chosenIds.append(chosen->getId());
        }
        if (mode != SearchMode::Move) {
            continue; // the card stays in the library: nothing leaves it
        }
        if (const Server_Card *replacer =
                effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, chosen,
                                                forgeZone(sourceOf(chosen)->getName()), forgeZone(destination))) {
            return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
        }
        if (destination == QLatin1String(ZoneNames::TABLE)) {
            if (const QString reason = effecthandlers::entersBattlefieldReason(ctx, chosen, attachHost != nullptr);
                !reason.isEmpty()) {
                manualTableReasons.insert(chosen->getId(), reason);
            }
        }
    }
    // ORIGIN-ALT: "reveal it": a restricted search of several zones to the hand names what it took.
    // "Reveal them, then shuffle and put those cards on top": a restricted search that orders its finds names them.
    // B1: `NoReveal$ True` (the support check refuses it beside Reveal$ True) keeps the finds private.
    // G8 (#1249): the card text says "reveal it" for a restricted search to the hand or the top of the library, though
    // most scripts carry no Reveal$; an unrestricted tutor ("Card") stays private. `Reveal$ False` opts out.
    const bool restricted = valid != QLatin1String("Card");
    const bool revealOptOut = paramTrue(link, QStringLiteral("NoReveal")) ||
                              link.param(QStringLiteral("Reveal")).trimmed() == QLatin1String("False");
    // Opposition Agent's static ability makes the searching opponent exile each card they find instead of the spell
    // or ability putting it where it says. Its effect does not say face down, so CR 406.3 keeps the found card face up
    // (the source's `ExileFaceDown$ True` is the replaced instruction). The official ruling also says the search's
    // other effects cannot see the found card in exile.
    const bool exileFaceDown = spec.exileFaceDown && !foundRedirected;
    const bool reveal = !exileFaceDown && !revealOptOut &&
                        (paramTrue(link, QStringLiteral("Reveal")) ||
                         // "reveal those cards": the scripts leave Reveal$ off a restricted EACH search to the hand
                         (!each.isEmpty() && destination == QLatin1String(ZoneNames::HAND)) ||
                         (restricted && mode == SearchMode::Position && spec.libraryPosition == 0) ||
                         (restricted && mode == SearchMode::Move && destination == QLatin1String(ZoneNames::HAND)));
    if (ctx.remembered) {
        if (spec.forgetOtherRemembered) { // after the pick, which may read the old ones
            ctx.remembered->cards.clear();
            ctx.remembered->amount.reset();
            ctx.remembered->pendingTokenGroups.clear();
        }
        if (spec.rememberChanged) {
            if (!foundRedirected) {
                for (Server_Card *chosen : chosenCards) {
                    if (!ctx.remembered->cards.contains(chosen)) {
                        ctx.remembered->cards.append(chosen);
                    }
                }
            }
            ctx.remembered->produced = true;
            ctx.remembered->revealed = reveal;
        }
        if (foundRedirected) {
            // The Agent took the found cards: the searcher's later links can no longer see them in exile, even if an
            // earlier link of this resolve remembered them.
            for (const Server_Card *chosen : std::as_const(chosenCards)) {
                ctx.remembered->cards.removeAll(const_cast<Server_Card *>(chosen));
                ctx.remembered->imprinted.removeAll(const_cast<Server_Card *>(chosen));
            }
        }
        if (mode == SearchMode::Move) {
            for (const Server_Card *chosen : chosenCards) {
                if (sourceOf(chosen) == deck) {
                    ctx.remembered->movedFromLibrary.insert(chosen);
                }
            }
        }
    } else if (spec.rememberChanged) {
        return manual;
    }
    // Q6b: `Imprint$ True` keeps the found cards on the source for `Defined$ Imprinted` later, and `ForgetChanged$
    // True` drops them from the remembered set.
    if (spec.imprint) {
        if (!ctx.remembered || mode != SearchMode::Move) {
            return manual;
        }
        if (!foundRedirected) {
            ctx.remembered->imprinted.append(chosenCards);
            if (ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
                ctx.sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                out.effects.append(effecthandlers::makeImprintEffect(ctx.sourcePermanent, chosenCards));
            }
        }
    }
    if (spec.forgetChanged && ctx.remembered) {
        for (const Server_Card *chosen : std::as_const(chosenCards)) {
            ctx.remembered->cards.removeAll(const_cast<Server_Card *>(chosen));
            ctx.remembered->imprinted.removeAll(const_cast<Server_Card *>(chosen));
        }
    }
    // ZONE-MOVE-OPTIONS: `WithCountersType$` / `WithCountersAmount$`: the found cards enter with these counters (the
    // support check judges the names and the amount).
    QString counterType;
    int counterAmount = 0;
    if (!spec.withCountersType.isEmpty() && !foundRedirected) {
        // The Agent's replacement exiles the found cards instead of entering the battlefield, so the counters drop.
        if (destination != ZoneNames::TABLE) {
            return manual;
        }
        counterType = spec.withCountersType;
        counterAmount = spec.withCountersAmount;
        if (!spec.withCountersAmountExpr.isEmpty() &&
            !effectsupport::evalAmount(spec.withCountersAmountExpr, ctx, &counterAmount)) {
            return manual;
        }
        if (counterAmount < 0) {
            return manual;
        }
        if (const Server_Card *replacer =
                counterAmount > 0 ? effectsupport::counterBlocker(*ctx.library, ctx.players,
                                                                  effectsupport::CounterPlacement::onNewPermanent(
                                                                      nullptr, counterType, nullptr, ctx.spell))
                                  : nullptr) {
            return QStringLiteral("%1 changes how counters are put; resolve it by hand").arg(nameOf(replacer));
        }
    }
    if (link.param(QStringLiteral("ShuffleChangedPile")).trimmed() == QLatin1String("True")) {
        // T8-778: the exiled pile's order says nothing about the order the cards were picked in.
        for (int i = 0; i < chosenIds.size() - 1; ++i) {
            chosenIds.swapItemsAt(i, int(rng->rand(i, chosenIds.size() - 1)));
        }
    }
    auto effect = std::make_shared<LibrarySearchEffect>(
        ctx.game, searcher, chosenIds, destination, spec.tapped, reveal, nameOf(ctx.spell), mode, shuffle,
        spec.libraryPosition == -1 ? -1 : 0, !fromRemembered, alsoFrom, std::move(manualTableReasons), attachHost,
        attachController, attachPlayer, exileFaceDown, receiver, counterType, counterAmount);
    if (looks) {
        effect->setSearch(restriction.cantSearch != nullptr);
    }
    effect->setCastFirst(castInSearchId);
    // Only the search itself reveals; a later link moving cards already found (Cultivate) doesn't repeat it. A card
    // found to be cast from the library (Sunforger) isn't revealed unless the script says so.
    effect->setShowFinds(
        reveal && !fromRemembered && (mode != SearchMode::Move || destination == QLatin1String(ZoneNames::HAND)) &&
        (mode != SearchMode::Position || !spec.rememberChanged || paramTrue(link, QStringLiteral("Reveal"))));
    out.effects.append(std::move(effect));
    out.effects.append(foundFollowUps); // FoundSearchingLibrary$: each exiled card's follow-up, after the move
    return {};
}

} // namespace

QString effecthandlers::planLibraryRemembered(const rules::ScriptAbility &link,
                                              const rules::ZoneMoveSpec &spec,
                                              const EffectPlanContext &ctx,
                                              EffectPlan &out)
{
    const QString manual = QStringLiteral("this move of remembered library cards is not resolved by the server yet");
    using Zone = rules::ZoneMoveSpec::Zone;
    // ZO1: `Defined$ TopOfLibrary` names the caster's top card as the line resolves, so nothing earlier has to
    // remember it (only a `ConditionDefined$ Remembered` gate reads the earlier link's cards).
    const bool fromBottom = spec.defined == QLatin1String("BottomOfLibrary");
    const bool top = spec.defined == QLatin1String("TopOfLibrary") || fromBottom;
    // T8-778: `Defined$ Imprinted` (a pick's unchosen rest), and cards going to the library's bottom in random order.
    const bool imprinted = spec.defined == QLatin1String("Imprinted");
    const bool randomBottom = rules::isRandomLibraryBottom(link);
    if (!top && !imprinted && (!ctx.remembered || !ctx.remembered->produced)) {
        return QStringLiteral("this moves cards remembered by another effect, which the server doesn't keep; "
                              "resolve it by hand");
    }
    if (top) {
        const bool bottom = spec.destination == Zone::Library && spec.hasLibraryPosition && spec.libraryPosition == -1;
        const bool plain =
            spec.destination == Zone::Hand || spec.destination == Zone::Graveyard || spec.destination == Zone::Exile;
        if ((!bottom && !plain) || !spec.changeType.isEmpty() || (spec.hasLibraryPosition && !bottom) ||
            (spec.exileFaceDown && spec.destination != Zone::Exile) ||
            (fromBottom && (!plain || spec.hasLibraryPosition || spec.exileFaceDown))) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                   QStringLiteral("zone:ChangeZone.TopOfLibrary"), QStringLiteral("resolve"));
            return manual;
        }
    } else if ((!randomBottom && spec.destination != Zone::Battlefield && spec.destination != Zone::Hand &&
                spec.destination != Zone::Graveyard && spec.destination != Zone::Exile) ||
               !spec.changeType.isEmpty() || (!randomBottom && spec.hasLibraryPosition)) {
        gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                               QStringLiteral("zone:ChangeZone.Library.Defined"), QStringLiteral("resolve"));
        return manual;
    }
    const rules::LinkCondition condition = rules::LinkCondition::parse(link);
    if (!condition.isSupported() || (condition.present && !condition.onRemembered)) {
        return manual;
    }
    Server_Player *searcher = ctx.caster;
    Server_CardZone *deck = searcher ? searcher->getZones().value(ZoneNames::DECK) : nullptr;
    if (!deck) {
        return QStringLiteral("the library is unavailable");
    }
    if (condition.present && !ctx.remembered) {
        return manual;
    }
    if (condition.present) {
        int count = 0;
        for (const Server_Card *card : ctx.remembered->cards) {
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true, false);
            facts.ownerKnown = true;
            facts.youOwn = true;
            facts.rememberedKnown = true;
            facts.isRemembered = true;
            const rules::Match m = condition.selector.matches(facts);
            if (m == rules::Match::Unknown) {
                return QStringLiteral("a remembered card can't be checked against the condition; resolve it by hand");
            }
            if (m == rules::Match::Yes) {
                ++count;
            }
        }
        if (!condition.compare.test(count, condition.compare.value)) {
            return {}; // the condition fails: the link does nothing
        }
    }
    // T8-778: `DestAltSVar$` picks the second destination when its test passes; the mover is asked unless the
    // script says MANDATORY.
    Zone target = spec.destination;
    if (!spec.destAltSVar.isEmpty() && spec.alternativeDestination) {
        int value = 0;
        if (!effectsupport::evalAmount(spec.destAltSVar, ctx, &value)) {
            const QString reason = QStringLiteral("can't work out where the card goes; resolve it by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        bool useAlternative = spec.destAltSVarCompare.test(value, spec.destAltSVarCompare.value);
        if (useAlternative && !spec.destAltSVarMandatory) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.responderId = ctx.caster ? ctx.caster->getPlayerId() : 0;
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = QStringLiteral("Put the cards into the alternative zone?");
            prompt.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                              {QStringLiteral("no"), QStringLiteral("No")}};
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the question is pending
            }
            useAlternative = keys.value(0) == QLatin1String("yes");
        }
        if (useAlternative) {
            target = *spec.alternativeDestination;
        }
    }
    const QString destination = target == Zone::Battlefield ? QString(ZoneNames::TABLE)
                                : target == Zone::Graveyard ? QString(ZoneNames::GRAVE)
                                : target == Zone::Exile     ? QString(ZoneNames::EXILE)
                                : target == Zone::Library   ? QString(ZoneNames::DECK)
                                                            : QString(ZoneNames::HAND);
    QList<int> ids;
    QList<Server_Card *> moving;
    QHash<int, QString> manualTableReasons;
    QList<Server_Card *> named;
    if (top || imprinted) {
        QList<EffectTarget> resolved;
        if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(spec.defined), ctx,
                                                                 QString(ZoneNames::DECK), resolved);
            !reason.isEmpty()) {
            return reason;
        }
        for (const EffectTarget &each : resolved) {
            named.append(each.card);
        }
    } else {
        named = ctx.remembered->cards;
    }
    for (Server_Card *card : named) {
        // A library is addressed by position, so the card is found by its id (Server_CardZone::getCard takes an index
        // here). Card ids are only unique per player, so the card found there must also be this very card.
        const int pos = positionOf(deck, card->getId());
        if ((ctx.remembered && ctx.remembered->movedFromLibrary.contains(card)) || pos < 0 ||
            deck->getCards().at(pos) != card) {
            continue;
        }
        if (const Server_Card *replacer =
                effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, card,
                                                QStringLiteral("Library"), forgeZone(destination))) {
            return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
        }
        if (destination == QLatin1String(ZoneNames::TABLE)) {
            if (const QString reason = effecthandlers::entersBattlefieldReason(ctx, card); !reason.isEmpty()) {
                manualTableReasons.insert(card->getId(), reason);
            }
        }
        ids.append(card->getId());
        moving.append(card);
    }
    // FORGET-PLAYED: a conditional "you may" move is asked here, once there is a card to move. "No" moves and forgets
    // nothing.
    if (rules::movesRememberedFromLibraryIf(link) && paramTrue(link, QStringLiteral("Optional")) && !moving.isEmpty()) {
        PromptSpec spec;
        spec.kind = PromptSpec::Confirm;
        QStringList names;
        for (const Server_Card *card : moving) {
            names.append(card->getName());
            // #3761: a library card that isn't shown to everyone is named only to the player who is asked.
            spec.hidesAmounts = spec.hidesAmounts || !effectsupport::isPublicCard(card);
        }
        spec.text = QStringLiteral("Move %1 from your library to %2?")
                        .arg(names.join(QStringLiteral(", ")), destination == QLatin1String(ZoneNames::TABLE)
                                                                   ? QStringLiteral("the battlefield")
                                                               : destination == QLatin1String(ZoneNames::DECK)
                                                                   ? QStringLiteral("the bottom of your library")
                                                                   : forgeZone(destination).toLower());
        spec.options = {{QStringLiteral("yes"), QStringLiteral("Yes")}, {QStringLiteral("no"), QStringLiteral("No")}};
        QStringList keys;
        if (!ctx.ask || !ctx.ask(spec, keys) || keys.value(0) != QLatin1String("yes")) {
            return {};
        }
    }
    if (ctx.remembered) {
        for (const Server_Card *card : moving) {
            ctx.remembered->movedFromLibrary.insert(card);
        }
    }
    if (top) {
        if (!moving.isEmpty()) {
            // The card is picked when the effect runs: an earlier link of the chain (a mill) may have changed the top.
            // Q6b: `RememberChanged$ True` remembers it for the later links of the resolve; the planning pass
            // remembers the top it sees now so those links can be planned, and the effect swaps it if it changed.
            Server_Card *planned = nullptr;
            if (spec.rememberChanged && ctx.remembered) {
                for (Server_Card *card : moving) {
                    if (!ctx.remembered->cards.contains(card)) {
                        ctx.remembered->cards.append(card);
                    }
                }
                ctx.remembered->produced = true;
                planned = moving.first();
            }
            out.effects.append(std::make_shared<NamedLibraryMoveEffect>(searcher, destination, spec.exileFaceDown,
                                                                        spec.rememberChanged ? ctx.remembered : nullptr,
                                                                        planned, fromBottom));
        }
        return {};
    }
    if (paramTrue(link, QStringLiteral("ForgetChanged"))) {
        for (const Server_Card *card : moving) {
            ctx.remembered->cards.removeAll(const_cast<Server_Card *>(card));
        }
    }
    // Q6b: `Imprint$ True` keeps the moved cards on the source for `Defined$ Imprinted` later.
    if (spec.imprint && !moving.isEmpty()) {
        if (!ctx.remembered) {
            return manual;
        }
        ctx.remembered->imprinted.append(moving);
        if (ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
            ctx.sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            out.effects.append(effecthandlers::makeImprintEffect(ctx.sourcePermanent, moving));
        }
    }
    // "Then shuffle" happens even when no card is left to move: the search looked through the library all the same.
    if (!ids.isEmpty() || paramTrue(link, QStringLiteral("Shuffle"))) {
        if (randomBottom) {
            for (int i = 0; i < ids.size() - 1; ++i) {
                ids.swapItemsAt(i, int(rng->rand(i, ids.size() - 1)));
            }
        }
        out.effects.append(std::make_shared<LibrarySearchEffect>(
            ctx.game, searcher, ids, destination, spec.tapped, ctx.remembered && ctx.remembered->revealed,
            nameOf(ctx.spell), randomBottom ? SearchMode::Position : SearchMode::Move,
            paramTrue(link, QStringLiteral("Shuffle")), randomBottom ? -1 : 0, false, QStringList{},
            std::move(manualTableReasons), nullptr, nullptr, nullptr, spec.exileFaceDown));
    }
    return {};
}

QString effecthandlers::libraryUndoRefusal(const ResolveUndoStep &step)
{
    // A search records where each picked card came from and went, so its move steps undo it; a marker-only step
    // (no move data) came from a search whose shuffle was not kept.
    return step.data.contains(QStringLiteral("search")) && !step.data.contains(QStringLiteral("zone"))
               ? QStringLiteral("a library search can't be undone: the library was shuffled")
               : QString();
}

namespace
{

/// `DB$ Shuffle | Defined$ <player>`: the named player shuffles their library (the caster by default). The support
/// side is effects/library_search.cpp in the rules library.
class ShuffleHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kShuffleFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Shuffle")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.caster) {
            return QStringLiteral("this Shuffle has no caster to shuffle for; resolve it by hand");
        }
        Server_Player *shuffler = nullptr;
        if (ctx.targeted) {
            // T6-VALIDTGTS: `ValidTgts$ Player` names the player who shuffles their library.
            if (!ctx.targetPlayer) {
                return QStringLiteral("this Shuffle needs a player target; resolve it by hand");
            }
            shuffler = ctx.targetPlayer;
        } else {
            const QString who = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
            QList<Server_Player *> named;
            QString reason = definedresolver::resolvePlayers(rules::PlayerSpec::parse(who), ctx, named);
            if (!reason.isEmpty() &&
                (who == QLatin1String("RememberedController") || who == QLatin1String("RememberedOwner")) &&
                ctx.remembered && ctx.remembered->produced && ctx.remembered->cards.isEmpty() &&
                ctx.chainTargets.size() == 1 && ctx.chainTargets.first().player && !ctx.chainTargets.first().card) {
                // The earlier search remembered nothing (found no card, or the chooser took none), so there is no
                // remembered card whose controller to read. The searched player is the first link's target.
                named = {ctx.chainTargets.first().player};
                reason.clear();
            }
            if (!reason.isEmpty()) {
                return reason;
            }
            if (named.isEmpty()) {
                return QStringLiteral("this Shuffle names nobody (Defined$ %1); resolve it by hand").arg(who);
            }
            if (named.size() != 1) {
                return QStringLiteral("this Shuffle names no single player (Defined$ %1); resolve it by hand").arg(who);
            }
            shuffler = named.first();
        }
        out.effects.append(std::make_shared<ShuffleEffect>(shuffler));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (!step.data.contains(kOrderKey)) {
            return QStringLiteral("a shuffle can't be undone: the old order is not kept");
        }
        Server_Player *p = effecthandlers::findLivePlayer(game, step.playerId);
        if (!p || !p->getZones().value(ZoneNames::DECK)) {
            return QStringLiteral("the player whose library was shuffled is no longer in the game");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        Server_Player *p = effecthandlers::findLivePlayer(game, step.playerId);
        Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
        if (!deck) {
            return;
        }
        QList<int> order;
        for (const QVariant &id : step.data.value(kOrderKey).toList()) {
            order.append(id.toInt());
        }
        deck->restoreCardOrder(order);
    }
};

} // namespace

std::shared_ptr<PlannedEffect> effecthandlers::makeShuffleEffect(Server_Player *player)
{
    return std::make_shared<ShuffleEffect>(player);
}

std::shared_ptr<const EffectHandler> effecthandlers::makeShuffleHandler()
{
    return std::make_shared<ShuffleHandler>();
}

QString effecthandlers::planLibrarySearch(const rules::ScriptAbility &link,
                                          const rules::ZoneMoveSpec &spec,
                                          const EffectPlanContext &ctx,
                                          EffectPlan &out)
{
    const QString definedPlayer = link.param(QStringLiteral("DefinedPlayer")).trimmed();
    if (definedPlayer == QLatin1String("TargetedController")) {
        if (ctx.targets.size() > 1 || !ctx.targetController) {
            return QStringLiteral("this library search needs a targeted permanent or spell's controller");
        }
        if (ctx.targetController->getConceded()) {
            return {};
        }
        Server_Player *chooser = nullptr;
        bool pending = false;
        if (const QString reason = effecthandlers::chooserOrAsk(link, ctx, ctx.targetController, chooser, pending);
            !reason.isEmpty() || pending) {
            return reason;
        }
        return planSearchBy(link, spec, ctx, ctx.targetController, chooser, out);
    }
    // CHANGEZONE-V5: `DefinedPlayer$ Player` (each player), `Player.Opponent` / `Player.Other` and the like: each named
    // player searches their own library and answers their own prompt.
    // J4a: "search target player's library": the caster searches the targeted player's library, unless Chooser$ names
    // someone else (the library's owner then shuffles it).
    const bool targetedLibrary = ctx.targeted && link.has(QStringLiteral("ValidTgts")) && definedPlayer.isEmpty() &&
                                 !effecthandlers::targetedPlayers(ctx).isEmpty();
    return effecthandlers::planForChoosers(link, ctx, [&](Server_Player *who, const EffectPlanContext &inner) {
        Server_Player *chooser = nullptr;
        bool pending = false;
        if (targetedLibrary && !link.has(QStringLiteral("Chooser"))) {
            return planSearchBy(link, spec, inner, who, ctx.caster, out);
        }
        if (const QString reason = effecthandlers::chooserOrAsk(link, inner, who, chooser, pending);
            !reason.isEmpty() || pending) {
            return reason;
        }
        return planSearchBy(link, spec, inner, who, chooser, out);
    });
}
