/** @file train_t8_425_new_controllers_and_token_owners_test.cpp
 *  @brief T8-425: new controllers and token owners. A GainControl whose NewController$ is RememberedController
 *         (the controller of the card an earlier link exiled), a Token whose owner is NonTargeted (each player but
 *         the link's target) or Player.controlsCreature_EQX (the players with the fewest creatures).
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
    {"trinket", "Name:Test Trinket\nManaCost:1\nTypes:Artifact\n"},
    // Act of Authority: exile a target artifact, then hand this enchantment to its controller.
    {"act", "Name:Test Act\nManaCost:1 W\nTypes:Enchantment\n"
            "A:AB$ ChangeZone | Cost$ 0 | ValidTgts$ Artifact | Origin$ Battlefield | Destination$ Exile | "
            "RememberChanged$ True | SubAbility$ DBGain\n"
            "SVar:DBGain:DB$ GainControl | Defined$ Self | NewController$ RememberedController | "
            "ConditionCheckSVar$ X | SubAbility$ DBCleanup\n"
            "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
            "SVar:X:Remembered$Amount\n"},
    // Death by Dragons: each player other than the targeted player makes a Dragon.
    {"dragons", "Name:Test Dragons\nManaCost:4 R R\nTypes:Sorcery\n"
                "A:SP$ Token | ValidTgts$ Player | TokenScript$ r_5_5_dragon_flying | TokenOwner$ NonTargeted\n"},
    // Gor Muldrak: each player who controls the fewest creatures makes a Salamander Warrior.
    {"muldrak", "Name:Test Muldrak\nManaCost:1 G U\nTypes:Legendary Creature Human Scout\nPT:3/2\n"
                "A:SP$ Token | TokenScript$ u_4_3_salamander_warrior | "
                "TokenOwner$ Player.controlsCreature_EQX\n"
                "SVar:X:PlayerCountPlayers$LowestValid Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Trinket", "Test Act", "Test Dragons", "Test Muldrak"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrainT8425NewControllersAndTokenOwnersTest : public ::testing::Test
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
        server.library.addTokenScript("r_5_5_dragon_flying",
                                      "Name:Dragon Token\nManaCost:no cost\nTypes:Creature Dragon\nPT:5/5\n");
        server.library.addTokenScript("u_4_3_salamander_warrior",
                                      "Name:Salamander Warrior Token\nManaCost:no cost\nTypes:Creature Salamander "
                                      "Warrior\nPT:4/3\n");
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

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Response::ResponseCode aim(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode aimAtPlayer(Server_Player *player, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    static int count(const Server_Player *player, const char *zoneName, const QString &name)
    {
        int found = 0;
        for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
            found += card->getName() == name ? 1 : 0;
        }
        return found;
    }
};

TEST_F(TrainT8425NewControllersAndTokenOwnersTest, RememberedControllerHandsTheSourceToTheExiledCardsController)
{
    startGame();
    Server_Card *act = put(players[0], QStringLiteral("Test Act"));
    Server_Card *trinket = put(players[1], QStringLiteral("Test Trinket"));
    ASSERT_NE(act, nullptr);
    ASSERT_NE(trinket, nullptr);
    GameEventStorage activated;
    ASSERT_EQ(activate(players[0], act, 0, activated), Response::RespOk);
    Server_Card *ability = stackTop(players[0]);
    ASSERT_NE(ability, nullptr);
    GameEventStorage aimed;
    ASSERT_EQ(aim(players[0], ability, trinket), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], ability, done), Response::RespOk);

    // The artifact is exiled and Test Act now lies on the battlefield of its controller (player B).
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Trinket"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Act"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Act"), 0);

    ASSERT_EQ(undoResolve(players[0], done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Act"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Act"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Trinket"), 1);
}

TEST_F(TrainT8425NewControllersAndTokenOwnersTest, NonTargetedTokenOwnerGivesEveryOtherPlayerAToken)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Dragons"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage aimed;
    ASSERT_EQ(aimAtPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], spell, done), Response::RespOk);

    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Dragon Token"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Dragon Token"), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Dragon Token"), 1);

    ASSERT_EQ(undoResolve(players[0], done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Dragon Token"), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Dragon Token"), 0);
}

TEST_F(TrainT8425NewControllersAndTokenOwnersTest, FewestCreaturesTokenOwnerGivesEveryTiedPlayerAToken)
{
    startGame();
    // A has a creature, B and C have none: the fewest is 0, so B and C each make one.
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Test Muldrak"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], spell, done), Response::RespOk);

    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Salamander Warrior Token"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Salamander Warrior Token"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Salamander Warrior Token"), 1);

    ASSERT_EQ(undoResolve(players[0], done), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Salamander Warrior Token"), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Salamander Warrior Token"), 0);
}

} // namespace
