/** @file train_t6_sel_numeric_var_a_test.cpp
 *  @brief t6-sel-numeric-var-a: ChangeZoneAll and Dig resolve a stat test against SVar Y (cmcLEY), not only X.
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"}, // mana value 2
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:4/4\n"}, // mana value 4
    {"rock", "Name:Test Rock\nManaCost:0\nTypes:Artifact\n"},                // mana value 0
    // Exile every creature with mana value <= Y (Y is a named SVar, not X).
    {"whip", "Name:Test Whip\nManaCost:R\nTypes:Sorcery\n"
             "A:SP$ ChangeZoneAll | ChangeType$ Creature.cmcLEY | Origin$ Battlefield | Destination$ Exile\n"
             "SVar:Y:Number$2\n"},
    // The same without Y: the selector can't be read, so the link stays manual.
    {"whipnoy", "Name:Test Whip Noy\nManaCost:R\nTypes:Sorcery\n"
                "A:SP$ ChangeZoneAll | ChangeType$ Creature.cmcLEY | Origin$ Battlefield | Destination$ Exile\n"},
    // Look at three cards, take one creature with mana value <= Y.
    {"digy", "Name:Test Dig Y\nManaCost:G\nTypes:Sorcery\n"
             "A:SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | ChangeValid$ Creature.cmcLEY\n"
             "SVar:Y:Number$2\n"},
    // The same without Y: the dig stays manual.
    {"dignoy", "Name:Test Dig Noy\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | ChangeValid$ Creature.cmcLEY\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Ogre", "Test Rock", "Test Whip", "Test Whip Noy", "Test Dig Y", "Test Dig Noy"}) {
        for (int i = 0; i < 5; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T6SelNumericVarA : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame()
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
                          .startingLifeTotal = 20,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    /// Makes the first @p name of the library sit at @p index (moved through the library's own order).
    static void cardAt(Server_Player *player, int index, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int tries = 0; tries < 20; ++tries) {
            int first = -1;
            const QList<Server_Card *> cards = deck->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    first = i;
                    break;
                }
            }
            ASSERT_GE(first, 0);
            if (first == index) {
                return;
            }
            CardToMove move;
            move.set_card_id(first);
            GameEventStorage ges;
            const int target = first > index ? index : int(cards.size()) - 1;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, target, 0), Response::RespOk);
            if (first > index) {
                return;
            }
        }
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
};

int countIn(Server_Player *player, const char *zoneName, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

// The ChangeZoneAll resolver reads the selector's own SVar (Y here), not a hard-coded X, and moves the matching
// creatures only.
TEST_F(T6SelNumericVarA, ChangeZoneAllReadsSVarY)
{
    startGame();
    put(players[0], "Test Bear"); // mana value 2: matches Y = 2
    put(players[1], "Test Bear");
    put(players[1], "Test Ogre"); // mana value 4: survives
    put(players[0], "Test Rock"); // not a creature
    Server_Card *spell = put(players[0], "Test Whip", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Rock"), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::EXILE, "Test Bear"), 0);
}

// Without the Y SVar the link stays manual: the resolve is refused and nothing moves.
TEST_F(T6SelNumericVarA, ChangeZoneAllWithoutTheValueStaysManual)
{
    startGame();
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Whip Noy", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

// The Dig resolver reads the selector's own SVar (Y here) and takes the one matching card among the looked ones.
TEST_F(T6SelNumericVarA, DigReadsSVarY)
{
    startGame();
    cardAt(players[0], 0, QStringLiteral("Test Ogre"));
    cardAt(players[0], 1, QStringLiteral("Test Bear"));
    cardAt(players[0], 2, QStringLiteral("Test Rock"));
    Server_Card *spell = put(players[0], "Test Dig Y", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The bear is the only creature with mana value <= 2, so it is taken and the other two are ordered.
    const Event_PromptRequest order = requestOf(ges);
    ASSERT_EQ(order.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
    ASSERT_EQ(order.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], order.prompt().prompt_id(), {0, 1}, done), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND, "Test Ogre"), 0);
}

// Without the Y SVar the dig stays manual and nothing is taken.
TEST_F(T6SelNumericVarA, DigWithoutTheValueStaysManual)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Dig Noy", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
}

} // namespace
