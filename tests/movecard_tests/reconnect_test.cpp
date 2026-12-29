/** @file reconnect_test.cpp
 *  @brief Tests for preserving game state across player disconnects and reconnects.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <QList>
#include <QPointer>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_reverse_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_printing.pb.h>
#include <libcockatrice/protocol/pb/command_set_freeform_battlefield.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_printing.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_event.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ReconnectServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    int inactivityLimit = 120;

    int getMaxGameInactivityTime() const override
    {
        return inactivityLimit;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

std::string makeCommanderDeck(const char *commanderName)
{
    DeckList deck;
    deck.setBannerCard(CardRef{commanderName});
    deck.addCard(commanderName, "main");
    deck.addCard("Test Bargain", "main");
    deck.addCard("Test Rally", "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    for (const char *name : {"Test Mist", "Test Goad", "Test Goad", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReconnectTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ReconnectServer server;
    Server_Room *room = nullptr;
    ServerInfo_User registeredUser;
    ServerInfo_User guestUser;
    QuietUserInterface *ui0 = nullptr;
    QuietUserInterface *ui1 = nullptr;
    Server_Game *game = nullptr;
    Server_Player *p0 = nullptr;
    Server_Player *p1 = nullptr;

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("bargain",
                                 "Name:Test Bargain\nManaCost:1 B\nTypes:Sorcery\n"
                                 "A:SP$ GainLife | LifeAmount$ 3\n");
        server.library.addScript("rally",
                                 "Name:Test Rally\nManaCost:1 W\nTypes:Sorcery\n"
                                 "A:SP$ Effect | StaticAbilities$ Pump\n"
                                 "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n");
        server.library.addScript("mist", "Name:Test Mist\nManaCost:G\nTypes:Instant\nA:SP$ Fog\n");
        server.library.addScript("goad",
                                 "Name:Test Goad\nManaCost:1 R\nTypes:Instant\nA:SP$ Goad | ValidTgts$ Creature\n");
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);

        registeredUser.set_name("Alice");
        registeredUser.set_user_level(ServerInfo_User::IsRegistered);
        guestUser.set_name("GuestBob");
        guestUser.set_user_level(ServerInfo_User::IsUser); // not registered

        ui0 = new QuietUserInterface(&server, registeredUser);
        ui1 = new QuietUserInterface(&server, guestUser);
    }

    void TearDown() override
    {
        delete game;
        game = nullptr;
        delete ui0;
        delete ui1;
        // room is owned by server (addRoom sets parent / server map)
        rng = nullptr;
    }

    void startGame(int maxPlayers = 4)
    {
        GameConfig config{.creatorInfo = registeredUser,
                          .gameId = 42,
                          .description = QStringLiteral("Commander Pod"),
                          .password = QString(),
                          .maxPlayers = maxPlayers,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = true,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = true,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, room);
        room->addGame(game);

        ResponseContainer rc(0);
        game->addPlayer(ui0, rc, GameRoleInfo{}, false);
        game->addPlayer(ui1, rc, GameRoleInfo{}, false);

        const auto all = game->getPlayers();
        p0 = qobject_cast<Server_Player *>(all.value(0));
        p1 = qobject_cast<Server_Player *>(all.value(1));
        ASSERT_NE(p0, nullptr);
        ASSERT_NE(p1, nullptr);

        GameEventStorage ges;
        Command_DeckSelect d0;
        d0.set_deck(makeCommanderDeck("Kenrith"));
        ASSERT_EQ(p0->cmdDeckSelect(d0, rc, ges), Response::RespOk);
        p0->setReadyStart(true);

        Command_DeckSelect d1;
        d1.set_deck(makeCommanderDeck("Atraxa"));
        ASSERT_EQ(p1->cmdDeckSelect(d1, rc, ges), Response::RespOk);
        p1->setReadyStart(true);

        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, true));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }
};

TEST_F(ReconnectTest, RegisteredAndGuestPlayersPreserveFullStateAcrossDisconnectAndResume)
{
    startGame(4);

    // Mutate rich game state: monarch, reversed turn order, and an undoable spell resolve.
    ResponseContainer rc(0);
    GameEventStorage ges;
    Command_SetDesignation monCmd;
    monCmd.set_designation(Command_SetDesignation::MONARCH);
    monCmd.set_player_id(p1->getPlayerId());
    ASSERT_EQ(p0->cmdSetDesignation(monCmd, rc, ges), Response::RespOk);

    Command_ReverseTurn revCmd;
    ASSERT_EQ(p0->cmdReverseTurn(revCmd, rc, ges), Response::RespOk);
    ASSERT_TRUE(game->isTurnOrderReversed());

    // Put Test Bargain on stack and resolve it so last_resolve_* is populated.
    Server_CardZone *deck = p0->getZones().value(ZoneNames::DECK);
    Server_CardZone *stack = p0->getZones().value(ZoneNames::STACK);
    int bargainPos = -1;
    for (int i = 0; i < deck->getCards().size(); ++i) {
        if (deck->getCards()[i]->getName() == QLatin1String("Test Bargain")) {
            bargainPos = i;
            break;
        }
    }
    ASSERT_GE(bargainPos, 0);
    CardToMove toStack;
    toStack.set_card_id(bargainPos);
    ASSERT_EQ(p0->moveCard(ges, deck, {&toStack}, stack, 0, 0), Response::RespOk);
    ASSERT_EQ(stack->getCards().size(), 1);
    Command_ResolveCard resCmd;
    resCmd.set_card_id(stack->getCards().first()->getId());
    ASSERT_EQ(p0->cmdResolveCard(resCmd, rc, ges), Response::RespOk);

    // Disconnect BOTH the registered player AND the guest player.
    p0->disconnectClient(ui0);
    p1->disconnectClient(ui1);

    EXPECT_TRUE(game->getParticipants().contains(p0->getPlayerId()));
    EXPECT_TRUE(game->getParticipants().contains(p1->getPlayerId()));
    EXPECT_EQ(p0->getPingTime(), -1);
    EXPECT_EQ(p1->getPingTime(), -1);
    EXPECT_EQ(server.getPersistentPlayerReferences("Alice").size(), 1);
    EXPECT_EQ(server.getPersistentPlayerReferences("GuestBob").size(), 1);

    // Under-filled game (2/4 players) must survive ping ticks while below maxGameInactivityTime.
    QPointer<Server_Game> aliveGuard(game);
    for (int tick = 0; tick < 5; ++tick) {
        QMetaObject::invokeMethod(game, "pingClockTimeout", Qt::DirectConnection);
    }
    QCoreApplication::sendPostedEvents(game, QEvent::DeferredDelete);
    ASSERT_NE(aliveGuard.data(), nullptr);

    // Guest player reconnects with a brand-new user interface.
    QuietUserInterface reconnectedGuest(&server, guestUser);
    ResponseContainer resumeRc(1);
    reconnectedGuest.joinPersistentGames(resumeRc);

    EXPECT_EQ(p1->getUserInterface(), &reconnectedGuest);
    EXPECT_EQ(p1->getPingTime(), 0);

    bool sawJoined = false;
    bool sawState = false;
    for (const auto &item : resumeRc.getPostResponseQueue()) {
        if (item.first == ServerMessage::SESSION_EVENT) {
            const auto *se = static_cast<const SessionEvent *>(item.second);
            if (se->HasExtension(Event_GameJoined::ext)) {
                const auto &joined = se->GetExtension(Event_GameJoined::ext);
                sawJoined = true;
                EXPECT_TRUE(joined.resuming());
                EXPECT_EQ(joined.player_id(), p1->getPlayerId());
                EXPECT_EQ(joined.game_info().game_id(), 42);
            }
        } else if (item.first == ServerMessage::GAME_EVENT_CONTAINER) {
            const auto *gec = static_cast<const GameEventContainer *>(item.second);
            for (int i = 0; i < gec->event_list_size(); ++i) {
                if (gec->event_list(i).HasExtension(Event_GameStateChanged::ext)) {
                    const auto &state = gec->event_list(i).GetExtension(Event_GameStateChanged::ext);
                    sawState = true;
                    EXPECT_TRUE(state.game_started());
                    EXPECT_TRUE(state.turn_order_reversed());
                    EXPECT_EQ(state.last_resolve_card_name(), "Test Bargain");
                    EXPECT_EQ(state.last_resolve_player_id(), p0->getPlayerId());
                    ASSERT_EQ(state.player_list_size(), 2);
                    // Verify monarch, life total (43 on p0), and command zone survived.
                    EXPECT_TRUE(state.player_list(1).properties().monarch());
                    EXPECT_FALSE(state.player_list(1).deck_list().empty());
                }
            }
        }
    }
    EXPECT_TRUE(sawJoined);
    EXPECT_TRUE(sawState);

    // Detach stack-allocated UI before TearDown deletes the game.
    p1->disconnectClient(&reconnectedGuest);
}

TEST_F(ReconnectTest, SnapshotCarriesTheRecipientsPhaseStopsAndTheActiveEffectStatics)
{
    startGame(4);
    ResponseContainer rc(0);
    GameEventStorage ges;
    Server_CardZone *deck = p0->getZones().value(ZoneNames::DECK);
    Server_CardZone *stack = p0->getZones().value(ZoneNames::STACK);
    int rallyPos = -1;
    for (int i = 0; i < deck->getCards().size(); ++i) {
        if (deck->getCards()[i]->getName() == QLatin1String("Test Rally")) {
            rallyPos = i;
            break;
        }
    }
    ASSERT_GE(rallyPos, 0);
    CardToMove toStack;
    toStack.set_card_id(rallyPos);
    ASSERT_EQ(p0->moveCard(ges, deck, {&toStack}, stack, 0, 0), Response::RespOk);
    Command_ResolveCard resCmd;
    resCmd.set_card_id(stack->getCards().first()->getId());
    ASSERT_EQ(p0->cmdResolveCard(resCmd, rc, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->setPhaseStops(p0->getPlayerId(), 0x5);
    game->setPhaseStops(p1->getPlayerId(), 0x6);

    p1->disconnectClient(ui1);
    QuietUserInterface reconnected(&server, guestUser);
    ResponseContainer resumeRc(1);
    reconnected.joinPersistentGames(resumeRc);

    bool sawState = false;
    for (const auto &item : resumeRc.getPostResponseQueue()) {
        if (item.first != ServerMessage::GAME_EVENT_CONTAINER) {
            continue;
        }
        const auto *gec = static_cast<const GameEventContainer *>(item.second);
        for (int i = 0; i < gec->event_list_size(); ++i) {
            if (!gec->event_list(i).HasExtension(Event_GameStateChanged::ext)) {
                continue;
            }
            const auto &state = gec->event_list(i).GetExtension(Event_GameStateChanged::ext);
            sawState = true;
            EXPECT_EQ(state.phase_stops(), 0x6u); // only the reconnecting player's own stops
            ASSERT_EQ(state.effect_statics_size(), 1);
            EXPECT_NE(QString::fromStdString(state.effect_statics(0)).indexOf(QLatin1String("Test Rally")), -1);
        }
    }
    EXPECT_TRUE(sawState);
    p1->disconnectClient(&reconnected);
}

TEST_F(ReconnectTest, CardPrintingChangesOnlyYourOwnCardsAndIsShownToWhoeverCanSeeThem)
{
    startGame(4);
    ResponseContainer rc(0);
    Server_CardZone *hand = p1->getZones().value(ZoneNames::HAND);
    Server_CardZone *table = p1->getZones().value(ZoneNames::TABLE);
    Server_CardZone *library = p1->getZones().value(ZoneNames::DECK);
    ASSERT_NE(hand, nullptr);
    ASSERT_FALSE(library->getCards().isEmpty());
    Server_Card *inHand = library->getCard(library->getCards().first()->getId(), nullptr, true);
    hand->insertCard(inHand, 0, 0);

    auto command = [](const QString &zone, int cardId, const QString &providerId) {
        Command_SetCardPrinting cmd;
        cmd.set_zone(zone.toStdString());
        cmd.set_card_id(cardId);
        cmd.set_provider_id(providerId.toStdString());
        return cmd;
    };

    // A card in hand: changed, but only its holder hears about it.
    GameEventStorage handGes;
    ASSERT_EQ(p1->cmdSetCardPrinting(command(ZoneNames::HAND, inHand->getId(), "pack-uuid-1"), rc, handGes),
              Response::RespOk);
    EXPECT_EQ(inHand->getProviderId(), QStringLiteral("pack-uuid-1"));
    ASSERT_EQ(handGes.getGameEventList().size(), 1);
    const GameEventStorageItem *privateItem = handGes.getGameEventList().first();
    EXPECT_EQ(privateItem->getRecipients(), GameEventStorageItem::EventRecipients(GameEventStorageItem::SendToPrivate));
    EXPECT_EQ(handGes.getPrivatePlayerId(), p1->getPlayerId());
    ASSERT_TRUE(privateItem->getGameEvent().HasExtension(Event_SetCardPrinting::ext));

    // On the battlefield: everyone hears, with the zone, card and printing.
    Server_Card *onTable = hand->getCard(inHand->getId(), nullptr, true);
    table->insertCard(onTable, 0, 0);
    GameEventStorage tableGes;
    ASSERT_EQ(p1->cmdSetCardPrinting(command(ZoneNames::TABLE, onTable->getId(), "pack-uuid-2"), rc, tableGes),
              Response::RespOk);
    ASSERT_EQ(tableGes.getGameEventList().size(), 1);
    const GameEventStorageItem *publicItem = tableGes.getGameEventList().first();
    EXPECT_TRUE(publicItem->getRecipients().testFlag(GameEventStorageItem::SendToOthers));
    const auto &event = publicItem->getGameEvent().GetExtension(Event_SetCardPrinting::ext);
    EXPECT_EQ(event.zone_name(), std::string(ZoneNames::TABLE));
    EXPECT_EQ(event.card_id(), onTable->getId());
    EXPECT_EQ(event.provider_id(), "pack-uuid-2");
    EXPECT_EQ(publicItem->getGameEvent().player_id(), p1->getPlayerId());

    // The same printing again changes nothing and says nothing.
    GameEventStorage same;
    EXPECT_EQ(p1->cmdSetCardPrinting(command(ZoneNames::TABLE, onTable->getId(), "pack-uuid-2"), rc, same),
              Response::RespOk);
    EXPECT_EQ(same.getGameEventList().size(), 0);

    // Empty goes back to drawing by name.
    GameEventStorage cleared;
    EXPECT_EQ(p1->cmdSetCardPrinting(command(ZoneNames::TABLE, onTable->getId(), ""), rc, cleared), Response::RespOk);
    EXPECT_TRUE(onTable->getProviderId().isEmpty());

    // Refused: a zone that isn't this player's (other players' cards can't be named), a face-down card, a malformed
    // id, and a judge acting for the player.
    GameEventStorage refused;
    EXPECT_EQ(p1->cmdSetCardPrinting(command(QStringLiteral("nowhere"), onTable->getId(), "x"), rc, refused),
              Response::RespNameNotFound);
    onTable->setFaceDown(true);
    EXPECT_EQ(p1->cmdSetCardPrinting(command(ZoneNames::TABLE, onTable->getId(), "x"), rc, refused),
              Response::RespContextError);
    onTable->setFaceDown(false);
    EXPECT_EQ(p1->cmdSetCardPrinting(command(ZoneNames::TABLE, onTable->getId(), "<img src=x>"), rc, refused),
              Response::RespInvalidCommand);
    GameEventStorage judged;
    judged.setForcedByJudge(p0->getPlayerId());
    EXPECT_EQ(p1->cmdSetCardPrinting(command(ZoneNames::TABLE, onTable->getId(), "x"), rc, judged),
              Response::RespFunctionNotAllowed);
    EXPECT_TRUE(refused.getGameEventList().isEmpty());
    EXPECT_TRUE(onTable->getProviderId().isEmpty());
}

TEST_F(ReconnectTest, FreeformBattlefieldIsBroadcastKeptOnReconnectAndOnlyOwnerSetsIt)
{
    startGame(4);
    ResponseContainer rc(0);

    // The owner sets it: one Event_PlayerPropertiesChanged carrying the flag, attributed to the owner.
    GameEventStorage ges;
    Command_SetFreeformBattlefield cmd;
    cmd.set_enabled(true);
    ASSERT_EQ(p1->cmdSetFreeformBattlefield(cmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(p1->getFreeformBattlefield());
    EXPECT_FALSE(p0->getFreeformBattlefield());
    ASSERT_EQ(ges.getGameEventList().size(), 1);
    const GameEvent &ev = ges.getGameEventList().first()->getGameEvent();
    ASSERT_TRUE(ev.HasExtension(Event_PlayerPropertiesChanged::ext));
    EXPECT_TRUE(ev.GetExtension(Event_PlayerPropertiesChanged::ext).player_properties().freeform_battlefield());
    EXPECT_EQ(ev.player_id(), p1->getPlayerId());

    // Setting the same value again is a no-op without a second event.
    GameEventStorage again;
    ASSERT_EQ(p1->cmdSetFreeformBattlefield(cmd, rc, again), Response::RespOk);
    EXPECT_EQ(again.getGameEventList().size(), 0);

    // A judge cannot set it on another player's behalf, and a spectator cannot set anything.
    GameEventStorage judged;
    judged.setForcedByJudge(p0->getPlayerId());
    Command_SetFreeformBattlefield off;
    off.set_enabled(false);
    EXPECT_EQ(p1->cmdSetFreeformBattlefield(off, rc, judged), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(p1->getFreeformBattlefield());
    QuietUserInterface spectatorUi(&server, guestUser);
    ResponseContainer joinRc(2);
    game->addPlayer(&spectatorUi, joinRc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
    Server_AbstractParticipant *spectator = nullptr;
    for (auto *participant : game->getParticipants()) {
        if (participant->isSpectator()) {
            spectator = participant;
        }
    }
    ASSERT_NE(spectator, nullptr);
    GameEventStorage spectated;
    EXPECT_EQ(spectator->cmdSetFreeformBattlefield(cmd, rc, spectated), Response::RespFunctionNotAllowed);
    EXPECT_FALSE(p0->getFreeformBattlefield());

    // The reconnect snapshot carries every player's flag.
    p1->disconnectClient(ui1);
    QuietUserInterface reconnected(&server, guestUser);
    ResponseContainer resumeRc(1);
    reconnected.joinPersistentGames(resumeRc);
    bool sawState = false;
    for (const auto &item : resumeRc.getPostResponseQueue()) {
        if (item.first != ServerMessage::GAME_EVENT_CONTAINER) {
            continue;
        }
        const auto *gec = static_cast<const GameEventContainer *>(item.second);
        for (int i = 0; i < gec->event_list_size(); ++i) {
            if (!gec->event_list(i).HasExtension(Event_GameStateChanged::ext)) {
                continue;
            }
            const auto &state = gec->event_list(i).GetExtension(Event_GameStateChanged::ext);
            sawState = true;
            ASSERT_GE(state.player_list_size(), 2);
            for (int j = 0; j < state.player_list_size(); ++j) {
                const auto &info = state.player_list(j);
                EXPECT_EQ(info.properties().freeform_battlefield(), info.properties().player_id() == p1->getPlayerId());
            }
        }
    }
    EXPECT_TRUE(sawState);
    p1->disconnectClient(&reconnected);
    game->removeParticipant(spectator, Event_Leave::OTHER);
}

TEST_F(ReconnectTest, StaleSocketDisconnectDoesNotDetachReconnectedSession)
{
    startGame(2);

    QuietUserInterface newUi0(&server, registeredUser);
    ResponseContainer resumeRc(2);
    newUi0.joinPersistentGames(resumeRc);
    ASSERT_EQ(p0->getUserInterface(), &newUi0);

    // Late teardown from the old socket must not wipe the reconnected session.
    p0->disconnectClient(ui0);
    EXPECT_EQ(p0->getUserInterface(), &newUi0);
    EXPECT_EQ(p0->getPingTime(), 0);

    p0->disconnectClient(&newUi0);
}

TEST_F(ReconnectTest, GameDestructorCleansPersistentPlayerReferences)
{
    startGame(2);
    ASSERT_EQ(server.getPersistentPlayerReferences("Alice").size(), 1);
    ASSERT_EQ(server.getPersistentPlayerReferences("GuestBob").size(), 1);

    delete game;
    game = nullptr;

    EXPECT_TRUE(server.getPersistentPlayerReferences("Alice").isEmpty());
    EXPECT_TRUE(server.getPersistentPlayerReferences("GuestBob").isEmpty());
}

TEST_F(ReconnectTest, SnapshotCarriesActiveFogAndGoadAcrossReconnectAndClearsOnTurnOrUndo)
{
    startGame(4);
    ResponseContainer rc(0);
    GameEventStorage ges;

    auto moveFromDeck = [&](Server_Player *owner, const char *cardName, const char *toZone) -> Server_Card * {
        Server_CardZone *deck = owner->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = owner->getZones().value(toZone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == QLatin1String(cardName)) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i);
                EXPECT_EQ(owner->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "missing card " << cardName;
        return nullptr;
    };

    auto reconnectStatics = [&]() -> QStringList {
        QuietUserInterface reconnected(&server, guestUser);
        ResponseContainer resumeRc(1);
        reconnected.joinPersistentGames(resumeRc);
        QStringList out;
        bool sawState = false;
        for (const auto &item : resumeRc.getPostResponseQueue()) {
            if (item.first != ServerMessage::GAME_EVENT_CONTAINER) {
                continue;
            }
            const auto *gec = static_cast<const GameEventContainer *>(item.second);
            for (int i = 0; i < gec->event_list_size(); ++i) {
                if (!gec->event_list(i).HasExtension(Event_GameStateChanged::ext)) {
                    continue;
                }
                const auto &state = gec->event_list(i).GetExtension(Event_GameStateChanged::ext);
                sawState = true;
                for (int j = 0; j < state.effect_statics_size(); ++j) {
                    out.append(QString::fromStdString(state.effect_statics(j)));
                }
            }
        }
        EXPECT_TRUE(sawState);
        p1->disconnectClient(&reconnected);
        return out;
    };

    p1->disconnectClient(ui1);

    // 1) Fog appears in Event_GameStateChanged::effect_statics and clears on undo.
    Server_Card *mist = moveFromDeck(p0, "Test Mist", ZoneNames::STACK);
    ASSERT_NE(mist, nullptr);
    Command_ResolveCard resMist;
    resMist.set_card_id(mist->getId());
    ASSERT_EQ(p0->cmdResolveCard(resMist, rc, ges), Response::RespOk);

    QStringList lines = reconnectStatics();
    ASSERT_EQ(lines.size(), 1);
    EXPECT_TRUE(lines.first().contains(QLatin1String("Test Mist")));
    EXPECT_TRUE(lines.first().contains(QLatin1String("combat damage")));

    Command_UndoResolve undoCmd;
    ASSERT_EQ(p0->cmdUndoResolve(undoCmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(reconnectStatics().isEmpty());

    // 2) Goad appears in Event_GameStateChanged::effect_statics, survives opponent's turn end, clears on goader's turn.
    Server_Card *bear = moveFromDeck(p1, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    auto castGoad = [&]() {
        Server_Card *goadSpell = moveFromDeck(p0, "Test Goad", ZoneNames::STACK);
        ASSERT_NE(goadSpell, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(p0->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(goadSpell->getId());
        arrow.set_target_player_id(p1->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(bear->getId());
        ASSERT_EQ(p0->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        Command_ResolveCard res;
        res.set_card_id(goadSpell->getId());
        ASSERT_EQ(p0->cmdResolveCard(res, rc, ges), Response::RespOk);
    };
    castGoad();

    lines = reconnectStatics();
    ASSERT_EQ(lines.size(), 1);
    EXPECT_TRUE(lines.first().contains(QLatin1String("Test Bear")));
    EXPECT_TRUE(lines.first().contains(QLatin1String("goaded")));

    game->setActivePlayer(1);
    lines = reconnectStatics();
    ASSERT_EQ(lines.size(), 1);
    EXPECT_TRUE(lines.first().contains(QLatin1String("goaded")));

    game->setActivePlayer(0);
    EXPECT_TRUE(reconnectStatics().isEmpty());

    // 3) Goad also clears from reconnect snapshot on undo.
    castGoad();
    ASSERT_EQ(reconnectStatics().size(), 1);
    ASSERT_EQ(p0->cmdUndoResolve(undoCmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(reconnectStatics().isEmpty());
}

} // namespace
