/** @file train_t8_781_alterattribute_commander_test.cpp
 *  @brief Tests for AlterAttribute `Attributes$ Commander`: the creature becomes its owner's commander (tax and
 *         damage counters) and undo takes it back. Demoting (`Activate$ False`) stays manual. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // standalone test: it owns the one definition of `rng`

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0;
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"crown", "Name:Test Crown\nManaCost:W\nTypes:Sorcery\nA:SP$ AlterAttribute | Defined$ Valid Creature.YouCtrl | "
              "Attributes$ Commander\n"},
    {"uncrown", "Name:Test Uncrown\nManaCost:W\nTypes:Sorcery\nA:SP$ AlterAttribute | Defined$ Valid "
                "Creature.YouCtrl | Attributes$ Commander | Activate$ False\n"},
    {"crownflagged", "Name:Test Crown Flagged\nManaCost:W\nTypes:Sorcery\nA:SP$ AlterAttribute | Defined$ Valid "
                     "Creature.YouCtrl | IncludeAllComponentCards$ True | Attributes$ Commander\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Crown", "Test Uncrown", "Test Crown Flagged"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CommanderAttrTest : public ::testing::Test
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

int counterCount(Server_Player *p)
{
    return p->getCounters().size();
}

TEST_F(CommanderAttrTest, PromotesTheCreatureAndUndoesIt)
{
    startGame(true);
    Server_Player *p = players[0];
    Server_Player *opp = players[1];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_FALSE(bear->isCommander());
    const int ownBefore = counterCount(p);
    const int oppBefore = counterCount(opp);
    CAST(spell, "Test Crown", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_TRUE(bear->isCommander());
    EXPECT_TRUE(p->ownsCommander(bear));
    EXPECT_NE(p->getCommanderTaxCounterId(bear), -1);
    EXPECT_NE(opp->getCommanderDamageCounterId(bear), -1);
    GameEventStorage undoEvents;
    const auto code = undoResolve(p, undoEvents);
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_FALSE(bear->isCommander());
    EXPECT_FALSE(p->ownsCommander(bear));
    EXPECT_EQ(p->getCommanderTaxCounterId(bear), -1);
    EXPECT_EQ(opp->getCommanderDamageCounterId(bear), -1);
    EXPECT_EQ(counterCount(p), ownBefore);
    EXPECT_EQ(counterCount(opp), oppBefore);
}

TEST_F(CommanderAttrTest, AlreadyACommanderChangesNothingAndKeepsItOnUndo)
{
    startGame(true);
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    p->registerCommander(bear, nullptr, true);
    CAST(spell, "Test Crown", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_TRUE(bear->isCommander());
    GameEventStorage undoEvents;
    undoResolve(p, undoEvents);
    EXPECT_TRUE(bear->isCommander());
    EXPECT_TRUE(p->ownsCommander(bear));
}

TEST_F(CommanderAttrTest, IncludeAllComponentCardsIsRead)
{
    startGame(true);
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Crown Flagged", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_TRUE(bear->isCommander());
}

TEST_F(CommanderAttrTest, DemoteStaysManual)
{
    startGame(true);
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    p->registerCommander(bear, nullptr, true);
    CAST(spell, "Test Uncrown", p);
    GameEventStorage ges;
    EXPECT_NE(resolve(p, spell, ges), Response::RespOk);
    EXPECT_TRUE(bear->isCommander());
}

TEST_F(CommanderAttrTest, NoCommanderRulesStaysManual)
{
    startGame(false);
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Crown", p);
    GameEventStorage ges;
    EXPECT_NE(resolve(p, spell, ges), Response::RespOk);
    EXPECT_FALSE(bear->isCommander());
}

TEST_F(CommanderAttrTest, StolenPermanentBecomesItsOwnersCommander)
{
    startGame(true);
    Server_Player *p = players[0];
    Server_Player *other = players[1];
    Server_Card *bear = put(other, "Test Bear");
    ASSERT_NE(bear, nullptr);
    CardToMove cardToMove;
    cardToMove.set_card_id(bear->getId());
    GameEventStorage stealEvents;
    ASSERT_EQ(
        other->moveCard(stealEvents, zone(other, ZoneNames::TABLE), {&cardToMove}, zone(p, ZoneNames::TABLE), 0, 0),
        Response::RespOk);
    Server_Card *stolen = nullptr;
    for (Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
        if (c->getName() == "Test Bear") {
            stolen = c;
        }
    }
    ASSERT_NE(stolen, nullptr);
    CAST(spell, "Test Crown", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_TRUE(other->ownsCommander(stolen));
    EXPECT_FALSE(p->ownsCommander(stolen));
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_FALSE(other->ownsCommander(stolen));
    EXPECT_FALSE(stolen->isCommander());
}

TEST_F(CommanderAttrTest, TokenIsNeverRegistered)
{
    startGame(true);
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    bear->setDestroyOnZoneChange(true);
    CAST(spell, "Test Crown", p);
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_FALSE(bear->isCommander());
    EXPECT_FALSE(p->ownsCommander(bear));
    EXPECT_TRUE(p->getCommanders().isEmpty());
}

} // namespace
