/** @file soulbond_pairing_test.cpp
 *  @brief E5: Soulbond pairing: E5: Soulbond pairing
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 W\nTypes:Creature Wolf\nPT:2/2\nK:Soulbond\n"},
    {"cub", "Name:Test Cub\nManaCost:1\nTypes:Creature Cub\nPT:1/1\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Wolf", "main");
        deck.addCard("Test Cub", "main");
        deck.addCard("Test Rock", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SoulbondPairingTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

/// Moves a card from the hand onto the battlefield as a client's Command_MoveCard would, which is what makes enters
/// offers (a direct moveCard does not).
static Server_Card *enter(Server_Player *player, const QString &name)
{
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
    Server_Card *card = nullptr;
    for (Server_Card *c : hand->getCards()) {
        if (c->getName() == name) {
            card = c;
        }
    }
    if (!card) {
        // not in the opening hand: draw it out of the deck by hand
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size() && !card; ++i) {
            if (deck->getCards()[i]->getName() == name) {
                CardToMove toHand;
                toHand.set_card_id(i);
                GameEventStorage drawn;
                EXPECT_EQ(player->moveCard(drawn, deck, {&toHand}, hand, 0, 0), Response::RespOk);
                for (Server_Card *c : hand->getCards()) {
                    if (c->getName() == name) {
                        card = c;
                    }
                }
            }
        }
    }
    if (!card) {
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
    const QList<Server_Card *> before = table->getCards();
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(player->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    cmd->set_target_player_id(player->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    for (Server_Card *moved : table->getCards()) {
        if (!before.contains(moved)) {
            return moved;
        }
    }
    return nullptr;
}

static Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

static QList<Server_Card *> offers(Server_Player *player)
{
    QList<Server_Card *> result;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            result.append(card);
        }
    }
    return result;
}

static Response::ResponseCode
answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(promptId);
    for (unsigned o : options) {
        cmd.add_option(o);
    }
    ResponseContainer rc(0);
    return player->cmdPromptResponse(cmd, rc, ges);
}

TEST_F(SoulbondPairingTest, EnteringSoulbondCreaturePairsWithThePickedOneAndUndoUnpairs)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    Server_Card *rock = enter(players[0], "Test Rock");
    ASSERT_TRUE(bear && rock);
    ASSERT_TRUE(offers(players[0]).isEmpty());
    Server_Card *wolf = enter(players[0], "Test Wolf");
    ASSERT_NE(wolf, nullptr);
    const QList<Server_Card *> pending = offers(players[0]);
    ASSERT_EQ(pending.size(), 1) << "only its own enters trigger: the other-creature one ignores the wolf";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], pending[0], ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    EXPECT_EQ(ask.prompt().options_size(), 1) << "the artifact and the wolf itself are not candidates";
    EXPECT_EQ(wolf->getPairedWith(), nullptr) << "nothing changes before the answer";
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, answered), Response::RespOk);
    EXPECT_EQ(wolf->getPairedWith(), bear);
    EXPECT_EQ(bear->getPairedWith(), wolf);
    EXPECT_EQ(serverrules::livePartnerOf(server.library, wolf), bear);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(wolf->getPairedWith(), nullptr);
    EXPECT_EQ(bear->getPairedWith(), nullptr);
}

// #4367 review: undo still finds a paired creature that phased out after the pair was made, and unpairs both.
TEST_F(SoulbondPairingTest, UndoUnpairsAPartnerThatPhasedOut)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    Server_Card *rock = enter(players[0], "Test Rock");
    ASSERT_TRUE(bear && rock);
    Server_Card *wolf = enter(players[0], "Test Wolf");
    ASSERT_NE(wolf, nullptr);
    const QList<Server_Card *> pending = offers(players[0]);
    ASSERT_EQ(pending.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], pending[0], ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, answered), Response::RespOk);
    ASSERT_EQ(wolf->getPairedWith(), bear);
    ASSERT_EQ(bear->getPairedWith(), wolf);

    bear->setPhasedOut(true);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(wolf->getPairedWith(), nullptr);
    EXPECT_EQ(bear->getPairedWith(), nullptr);
    bear->setPhasedOut(false);
    EXPECT_EQ(serverrules::livePartnerOf(server.library, wolf), nullptr);
}

// CR 702.95a: pairing is a may - an empty answer leaves both creatures unpaired.
TEST_F(SoulbondPairingTest, DecliningThePairLeavesBothUnpaired)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    Server_Card *rock = enter(players[0], "Test Rock");
    ASSERT_TRUE(bear && rock);
    Server_Card *wolf = enter(players[0], "Test Wolf");
    ASSERT_NE(wolf, nullptr);
    const QList<Server_Card *> pending = offers(players[0]);
    ASSERT_EQ(pending.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], pending[0], ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    EXPECT_EQ(ask.prompt().min(), 0u) << "declining is allowed";
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {}, answered), Response::RespOk);
    EXPECT_EQ(wolf->getPairedWith(), nullptr);
    EXPECT_EQ(bear->getPairedWith(), nullptr);
}

TEST_F(SoulbondPairingTest, AnotherCreatureEnteringPairsWithTheSoulbondCreature)
{
    startGame();
    Server_Card *wolf = enter(players[0], "Test Wolf");
    ASSERT_NE(wolf, nullptr);
    for (Server_Card *offer : offers(players[0])) {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk); // nothing to pair with yet
    }
    EXPECT_EQ(wolf->getPairedWith(), nullptr);
    Server_Card *cub = enter(players[0], "Test Cub");
    ASSERT_NE(cub, nullptr);
    const QList<Server_Card *> pending = offers(players[0]);
    ASSERT_EQ(pending.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], pending[0], ges), Response::RespOk);
    EXPECT_FALSE(requestOf(ges).has_prompt()) << "the entering creature is the partner: nothing to ask";
    EXPECT_EQ(wolf->getPairedWith(), cub);
    EXPECT_EQ(cub->getPairedWith(), wolf);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(wolf->getPairedWith(), nullptr);
    EXPECT_EQ(cub->getPairedWith(), nullptr);
}

TEST_F(SoulbondPairingTest, AnAlreadyPairedCreatureIsNotPairedAgain)
{
    startGame();
    Server_Card *wolf = enter(players[0], "Test Wolf");
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_TRUE(wolf && bear);
    for (Server_Card *offer : offers(players[0])) {
        GameEventStorage ges;
        resolve(players[0], offer, ges); // the wolf's own trigger may still be asking; the bear's pairs below
    }
    wolf->setPairedWith(bear);
    bear->setPairedWith(wolf);
    Server_Card *cub = enter(players[0], "Test Cub");
    ASSERT_NE(cub, nullptr);
    for (Server_Card *offer : offers(players[0])) {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    }
    EXPECT_EQ(wolf->getPairedWith(), bear) << "the wolf is paired, so the cub stays unpaired";
    EXPECT_EQ(cub->getPairedWith(), nullptr);
}

TEST_F(SoulbondPairingTest, ThePairEndsWhenAPartnerLeaves)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    Server_Card *wolf = enter(players[0], "Test Wolf");
    ASSERT_TRUE(bear && wolf);
    wolf->setPairedWith(bear);
    bear->setPairedWith(wolf);
    ASSERT_EQ(serverrules::livePartnerOf(server.library, wolf), bear);
    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(bear->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(serverrules::livePartnerOf(server.library, wolf), nullptr);
}

TEST_F(SoulbondPairingTest, ThePairEndsWhenAPartnerChangesController)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    Server_Card *wolf = enter(players[0], "Test Wolf");
    ASSERT_TRUE(bear && wolf);
    wolf->setPairedWith(bear);
    bear->setPairedWith(wolf);
    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(bear->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::TABLE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(serverrules::livePartnerOf(server.library, wolf), nullptr);
}

TEST_F(SoulbondPairingTest, AutomationOffOffersNothing)
{
    startGame(false, false);
    Server_Card *wolf = enter(players[0], "Test Wolf");
    ASSERT_NE(wolf, nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
