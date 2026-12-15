/** @file mobilizekw_test.cpp
 *  @brief Mobilize keyword: Mobilize keyword
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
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
    {"raider", "Name:Test Raider\nManaCost:2 R\nTypes:Creature Human\nPT:2/2\nK:Mobilize:2\n"},
    {"xraider", "Name:Test XRaider\nManaCost:2 R\nTypes:Creature Human\nPT:2/2\nK:Mobilize:X\nSVar:X:Count$xPaid\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Raider", "main");
        deck.addCard("Test XRaider", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MobilizekwTest : public ::testing::Test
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
        server.library.addTokenScript(
            "r_1_1_warrior", "Name:Warrior Token\nManaCost:no cost\nTypes:Creature Warrior\nPT:1/1\nColors:red\n");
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

static QList<Server_Card *> warriors(Server_Player *player)
{
    QList<Server_Card *> result;
    for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Warrior Token")) {
            result.append(card);
        }
    }
    return result;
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

static constexpr int kDeclareAttackers = 5;
static constexpr int kEndStep = 10;

TEST_F(MobilizekwTest, AttackMakesTappedAttackingWarriorsSacrificedAtEndStep)
{
    startGame();
    Server_Card *raider = put(players[0], "Test Raider");
    ASSERT_NE(raider, nullptr);
    game->setActivePhase(kDeclareAttackers);
    ResponseContainer rc(0);
    Command_DeclareAttacker declare;
    declare.set_card_id(raider->getId());
    declare.set_defender_player_id(players[1]->getPlayerId());
    declare.set_defender_card_id(-1);
    {
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    {
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    ASSERT_EQ(offers(players[0]).size(), 1);
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offers(players[0]).first()->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    const QList<Server_Card *> made = warriors(players[0]);
    ASSERT_EQ(made.size(), 2);
    for (Server_Card *token : made) {
        EXPECT_TRUE(token->getTapped());
        EXPECT_TRUE(token->getAttacking());
    }
    int entered = 0;
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        if (attack.enteredAttacking) {
            ++entered;
            EXPECT_EQ(attack.defenderPlayerId, players[1]->getPlayerId());
        }
    }
    EXPECT_EQ(entered, 2);

    game->setActivePhase(kEndStep);
    EXPECT_EQ(warriors(players[0]).size(), 0) << "sacrificed at the beginning of the next end step";
    EXPECT_NE(raider->getZone(), nullptr);
}

TEST_F(MobilizekwTest, OutsideCombatNothingHappens)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Raider"), nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(warriors(players[0]).isEmpty());
}

TEST_F(MobilizekwTest, AutomationOffAutomatesNothing)
{
    startGame(false, false);
    Server_Card *raider = put(players[0], "Test Raider");
    ASSERT_NE(raider, nullptr);
    game->setActivePhase(kDeclareAttackers);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(warriors(players[0]).isEmpty());
}

TEST_F(MobilizekwTest, NonNumericAmountStaysManual)
{
    startGame();
    Server_Card *raider = put(players[0], "Test XRaider");
    ASSERT_NE(raider, nullptr);
    game->setActivePhase(kDeclareAttackers);
    ResponseContainer rc(0);
    Command_DeclareAttacker declare;
    declare.set_card_id(raider->getId());
    declare.set_defender_player_id(players[1]->getPlayerId());
    declare.set_defender_card_id(-1);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(warriors(players[0]).isEmpty());
}

} // namespace
