/** @file pick_shuffle_test.cpp
 *  @brief Tests for Shuffle$ True on an untargeted hand or graveyard pick into a library. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"voucher", "Name:Test Voucher\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ Library | Shuffle$ True | ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True\n"},
    {"optvoucher", "Name:Test Optional Voucher\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ Library | Shuffle$ True | ChangeType$ Card | ChangeNum$ 1\n"},
    {"mayvoucher", "Name:Test May Voucher\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ Library | Shuffle$ True | ChangeType$ Card | ChangeNum$ 1 | Optional$ True\n"},
    {"aimed", "Name:Test Aimed Voucher\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Player | Origin$ Hand | Destination$ Library | Shuffle$ True | ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True\n"},
    {"stream", "Name:Test Stream\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ Library | DefinedPlayer$ You | Hidden$ True | ChangeNum$ 1 | Mandatory$ True | ChangeType$ Card.YouOwn | Shuffle$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Voucher", "Test Stream", "Test Optional Voucher", "Test May Voucher", "Test Aimed Voucher"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PickShuffleTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    static QList<int> libraryIds(Server_Player *player)
    {
        QList<int> ids;
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            ids.append(card->getId());
        }
        return ids;
    }
};

static bool hasShuffle(const GameEventStorage &ges, int playerId = -1)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_Shuffle::ext) && (playerId < 0 || event.player_id() == playerId)) {
            return true;
        }
    }
    return false;
}

#define CAST(spell, name, p) Server_Card *spell = put(p, name, ZoneNames::STACK); ASSERT_NE(spell, nullptr)

static int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

TEST_F(PickShuffleTest, HandPickShufflesTheCardIntoTheLibraryAndUndoIsRefused)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::HAND);
    CAST(spell, "Test Voucher", players[0]);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library + 1);
    GameEventStorage undoEvents;
    EXPECT_NE(undoResolve(players[0], undoEvents), Response::RespOk) << "a shuffle cannot be undone";
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library + 1) << "nothing moved back";
}

TEST_F(PickShuffleTest, GraveyardPickShufflesTheCardIntoTheLibraryAndUndoIsRefused)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    CAST(spell, "Test Stream", players[0]);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library + 1);
    GameEventStorage undoEvents;
    EXPECT_NE(undoResolve(players[0], undoEvents), Response::RespOk) << "a shuffle cannot be undone";
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library + 1) << "nothing moved back";
}

TEST_F(PickShuffleTest, InteractivePickShufflesAndHidesTheCardFromOpponents)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[0], "Forest", ZoneNames::HAND);
    CAST(spell, "Test Voucher", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    const unsigned id = game->getPendingResolve()->promptId;
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], id, {0}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), 1);
    EXPECT_TRUE(hasShuffle(done, players[0]->getPlayerId()));
    bool sawMove = false;
    for (const auto *item : done.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_MoveCard::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) &&
            event.GetExtension(Event_MoveCard::ext).target_zone() == ZoneNames::DECK) {
            sawMove = true;
            EXPECT_TRUE(event.GetExtension(Event_MoveCard::ext).card_name().empty()) << "opponents don't learn the card";
        }
    }
    EXPECT_TRUE(sawMove);
}

TEST_F(PickShuffleTest, NothingToPickStillShufflesAndUndoRestoresTheOrder)
{
    startGame();
    CAST(spell, "Test Voucher", players[0]);
    ASSERT_EQ(handSize(players[0]), 0);
    const QList<int> before = libraryIds(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(hasShuffle(ges, players[0]->getPlayerId())) << "an empty hand still shuffles";
    ASSERT_NE(libraryIds(players[0]), before) << "the shuffle changed the order";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(libraryIds(players[0]), before) << "the order the shuffle replaced is back";
}

TEST_F(PickShuffleTest, DecliningAnOptionalPickStillShuffles)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::HAND);
    CAST(spell, "Test Optional Voucher", players[0]);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    const QList<int> before = libraryIds(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    EXPECT_TRUE(hasShuffle(done, players[0]->getPlayerId()));
    ASSERT_NE(libraryIds(players[0]), before) << "the declined pick still shuffled";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(libraryIds(players[0]), before) << "the order the shuffle replaced is back";
    EXPECT_EQ(handSize(players[0]), 1) << "the declined card stayed in hand";
}

TEST_F(PickShuffleTest, DecliningOptionalTrueSkipsShuffle)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::HAND);
    CAST(spell, "Test May Voucher", players[0]);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    EXPECT_FALSE(hasShuffle(done, players[0]->getPlayerId()));
}

TEST_F(PickShuffleTest, TargetedPlayerPickShufflesThatPlayersLibrary)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::HAND);
    CAST(spell, "Test Aimed Voucher", players[0]);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    {
        ResponseContainer rc(0);
        GameEventStorage arrowEvents;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    }
    const int library = zone(players[1], ZoneNames::DECK)->getCards().size();
    const int mine = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[1]), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), library + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), mine);
    EXPECT_TRUE(hasShuffle(ges, players[1]->getPlayerId()));
    EXPECT_FALSE(hasShuffle(ges, players[0]->getPlayerId()));
}

} // namespace
