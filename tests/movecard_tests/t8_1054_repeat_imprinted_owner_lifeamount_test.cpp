/** @file t8_1054_repeat_imprinted_owner_lifeamount_test.cpp
 *  @brief t8-1054: RepeatPlayers$ ImprintedOwner and a LoseLife amount over the pass player's imprinted cards (Kefka,
 * Dancing Mad + 3): t8-1054: RepeatPlayers$ ImprintedOwner and a LoseLife amount over the pass player's imprinted cards
 * (Kefka, Dancing Mad + 3) Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"},
    // Imprint every creature, then each of their owners loses life equal to the mana value of the imprinted cards
    // they own (the shape of a "cast them free, each owner loses life" chain, without the cast).
    {"dance", "Name:Test Dance\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ Bookkeeping | ImprintCards$ Valid Creature | StackDescription$ None | SubAbility$ DBEach\n"
              "SVar:DBEach:DB$ RepeatEach | RepeatPlayers$ ImprintedOwner | RepeatSubAbility$ DBLose | "
              "SubAbility$ DBCleanup\n"
              "SVar:DBLose:DB$ LoseLife | Defined$ Remembered | LifeAmount$ X\n"
              "SVar:X:Count$ValidAll Card.IsImprinted+OwnedBy Remembered$CardManaCost\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearImprinted$ True\n"},
    // The same owner loop over what a permanent already holds imprinted (a cast card Kefka imprinted earlier).
    {"keep", "Name:Test Keep\nManaCost:B\nTypes:Enchantment\n"
             "A:AB$ RepeatEach | Cost$ 0 | RepeatPlayers$ ImprintedOwner | RepeatSubAbility$ DBLose\n"
             "SVar:DBLose:DB$ LoseLife | Defined$ Remembered | LifeAmount$ X\n"
             "SVar:X:Count$ValidAll Card.IsImprinted+OwnedBy Remembered$CardManaCost\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Ogre", "main");
        deck.addCard("Test Dance", "main");
        deck.addCard("Test Keep", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81054RepeatImprintedOwnerLifeamountTest : public ::testing::Test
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

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(T81054RepeatImprintedOwnerLifeamountTest, EachOwnerLosesTheManaValueOfTheirImprintedCardsAndUndoRestores)
{
    startGame();
    put(players[1], "Test Bear");
    put(players[1], "Test Ogre");
    put(players[2], "Test Bear");
    Server_Card *spell = put(players[0], "Test Dance", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 40); // owns none of them: no pass
    EXPECT_EQ(players[1]->getLifeTotal(), 34); // 2 + 4
    EXPECT_EQ(players[2]->getLifeTotal(), 38); // 2
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

// The source itself holds the imprinted card, and that card is a cast spell still on the stack (no owner zone): its
// owner is read from the card, so the owner's loss is automated rather than refused.
TEST_F(T81054RepeatImprintedOwnerLifeamountTest, ASourceHeldImprintedCardOnTheStackStillHasItsOwner)
{
    startGame();
    Server_Card *cast = put(players[1], "Test Ogre", ZoneNames::STACK);
    ASSERT_NE(cast, nullptr);
    Server_Card *keep = put(players[0], "Test Keep");
    ASSERT_NE(keep, nullptr);
    keep->setImprintedCards({cast});
    Command_ActivateAbility activate;
    activate.set_card_id(keep->getId());
    activate.set_ability_index(0);
    activate.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage activateEvents;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activateEvents), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *candidate : zone(players[0], ZoneNames::STACK)->getCards()) {
        token = candidate;
    }
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(T81054RepeatImprintedOwnerLifeamountTest, AnOwnerWithTwoCardsIsOnePass)
{
    startGame();
    put(players[2], "Test Ogre");
    put(players[2], "Test Ogre");
    Server_Card *spell = put(players[0], "Test Dance", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[2]->getLifeTotal(), 32); // one pass of 4 + 4, not two passes
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(T81054RepeatImprintedOwnerLifeamountTest, NothingImprintedMeansNoPasses)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Dance", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    for (auto *player : players) {
        EXPECT_EQ(player->getLifeTotal(), 40);
    }
}

TEST_F(T81054RepeatImprintedOwnerLifeamountTest, AutomationOffAutomatesNothing)
{
    startGame(false, false);
    put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Dance", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

} // namespace
