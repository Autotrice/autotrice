/** @file dig_until_destination_zone_test.cpp
 *  @brief DigUntil destination words the dig can't place cards in (Stack, Command) stay manual instead of sending
 *  the cards to the library. Uses made-up scripts only.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"digok", "Name:Test Dig Ok\nManaCost:G\nTypes:Sorcery\n"
              "A:SP$ DigUntil | Valid$ Card.Bear | FoundDestination$ Hand | RevealedDestination$ Graveyard\n"},
    {"digrest", "Name:Test Dig Rest Command\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ DigUntil | Valid$ Card.Bear | FoundDestination$ Hand | RevealedDestination$ Command\n"},
    {"digfound", "Name:Test Dig Found Stack\nManaCost:G\nTypes:Sorcery\n"
                 "A:SP$ DigUntil | Valid$ Card.Bear | FoundDestination$ Stack | RevealedDestination$ Graveyard\n"},
    {"dignone", "Name:Test Dig None Zone\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ DigUntil | Valid$ Card.Land | FoundDestination$ Hand | NoneFoundDestination$ Sideboard\n"},
    {"digopt", "Name:Test Dig Optional Zone\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ DigUntil | Valid$ Card.Bear | FoundDestination$ Hand | RevealedDestination$ Graveyard | "
               "OptionalFoundMove$ True | OptionalNoDestination$ Ante\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        static const char *specials[] = {"Test Dig Ok", "Test Dig Rest Command", "Test Dig Found Stack",
                                         "Test Dig None Zone", "Test Dig Optional Zone"};
        deck.addCard(i < 5 ? specials[i] : "Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DigDestinationZoneTest : public ::testing::Test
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

static QList<int> ids(const Server_CardZone *zone)
{
    QList<int> result;
    for (const Server_Card *card : zone->getCards()) {
        result.append(card->getId());
    }
    return result;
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

/// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
Server_Card *cast(Server_Player *player, const QString &name)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == name) {
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
            return stack->getCards().last();
        }
    }
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    for (Server_Card *card : hand->getCards()) {
        if (card->getName() == name) {
            CardToMove move;
            move.set_card_id(card->getId());
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, hand, {&move}, stack, 0, 0), Response::RespOk);
            return stack->getCards().last();
        }
    }
    ADD_FAILURE() << "no " << name.toStdString();
    return nullptr;
}

TEST_F(DigDestinationZoneTest, ADestinationTheDigCanPlaceResolves)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Ok");
    ASSERT_NE(spell, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

TEST_F(DigDestinationZoneTest, ARevealedDestinationOfCommandStaysManual)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Rest Command");
    ASSERT_NE(spell, nullptr);
    const QList<int> before = ids(zone(players[0], ZoneNames::DECK));
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(ids(zone(players[0], ZoneNames::DECK)), before);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(DigDestinationZoneTest, AFoundDestinationOfStackStaysManual)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Found Stack");
    ASSERT_NE(spell, nullptr);
    const QList<int> before = ids(zone(players[0], ZoneNames::DECK));
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(ids(zone(players[0], ZoneNames::DECK)), before);
}

TEST_F(DigDestinationZoneTest, ANoneFoundDestinationOfSideboardStaysManual)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig None Zone");
    ASSERT_NE(spell, nullptr);
    const QList<int> before = ids(zone(players[0], ZoneNames::DECK));
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(ids(zone(players[0], ZoneNames::DECK)), before);
}

TEST_F(DigDestinationZoneTest, AnOptionalNoDestinationOfAnteStaysManual)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Optional Zone");
    ASSERT_NE(spell, nullptr);
    const QList<int> before = ids(zone(players[0], ZoneNames::DECK));
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    const Event_PromptRequest ask = requestOf(ges);
    if (ask.has_prompt()) {
        GameEventStorage done;
        answer(players[0], ask.prompt().prompt_id(), {1}, done); // decline the move
    }
    EXPECT_EQ(ids(zone(players[0], ZoneNames::DECK)), before);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

} // namespace
