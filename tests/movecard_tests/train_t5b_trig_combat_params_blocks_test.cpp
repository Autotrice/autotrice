/** @file train_t5b_trig_combat_params_blocks_test.cpp
 *  @brief The block trigger parameters the server reads: ValidBlockerAmount$ on AttackerBlocked, ValidBlocked$ on
 *         AttackerBlockedByCreature and ValidDefender$ on AttackerUnblocked. Has its own scripts and deck; scripts are
 *         made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    // ValidBlockerAmount$: offered when at least two blockers pass ValidBlocker$.
    {"seifer", "Name:Test Seifer\nManaCost:2 R\nTypes:Creature Human Knight\nPT:2/2\n"
               "T:Mode$ AttackerBlocked | ValidCard$ Creature | ValidBlocker$ Creature | ValidBlockerAmount$ GE2 | "
               "TriggerZones$ Battlefield | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // ValidBlocked$: the attacker that was blocked.
    {"tiger", "Name:Test Tiger\nManaCost:1 G\nTypes:Creature Cat\nPT:2/2\n"
              "T:Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | ValidBlocked$ Creature | "
              "TriggerZones$ Battlefield | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // ValidDefender$ You: the watcher's controller is the player being attacked.
    {"guard", "Name:Test Guard\nManaCost:W\nTypes:Creature Human Soldier\nPT:1/1\n"
              "T:Mode$ AttackerUnblocked | ValidCard$ Creature | ValidDefender$ You | TriggerZones$ Battlefield | "
              "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // ValidDefender$ Opponent: the attacked player is someone else.
    {"hunter", "Name:Test Hunter\nManaCost:B\nTypes:Creature Human Rogue\nPT:1/1\n"
               "T:Mode$ AttackerUnblocked | ValidCard$ Creature | ValidDefender$ Opponent | TriggerZones$ Battlefield "
               "| Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // ValidDefender$ Planeswalker.YouCtrl: a planeswalker the watcher's controller controls was attacked.
    {"walker_guard", "Name:Test Walker Guard\nManaCost:U\nTypes:Creature Human Wizard\nPT:1/1\n"
                     "T:Mode$ AttackerUnblocked | ValidCard$ Creature | ValidDefender$ Planeswalker.YouCtrl | "
                     "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Planeswalker Jace\nLoyalty:3\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Seifer", "Test Tiger", "Test Guard", "Test Hunter", "Test Walker Guard"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Walker", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrigCombatParamsBlocksTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmBlockers(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static int offeredNamed(const QList<Server_Card *> &list, const char *name)
    {
        int n = 0;
        for (const Server_Card *card : list) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }
};

TEST_F(TrigCombatParamsBlocksTest, BlockerAmountIsOfferedOnlyForThatManyBlockers)
{
    startGame();
    place(players[0], "Test Seifer", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], place(players[1], "Test Bear", ZoneNames::TABLE), bear), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[0]), "Test Seifer"), 0) << "one blocker is not GE2";

    // A second blocker makes the amount hold.
    ASSERT_EQ(confirmBlockers(players[1], true), Response::RespOk);
    ASSERT_EQ(block(players[1], place(players[1], "Test Bear", ZoneNames::TABLE), bear), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[0]), "Test Seifer"), 1) << "two blockers";
}

TEST_F(TrigCombatParamsBlocksTest, BlockedByCreatureJudgesValidBlocked)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *tiger = place(players[0], "Test Tiger", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], tiger, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], place(players[1], "Test Bear", ZoneNames::TABLE), tiger), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[0]), "Test Tiger"), 1);
}

TEST_F(TrigCombatParamsBlocksTest, DefenderWordsPickTheAttackedTarget)
{
    startGame();
    place(players[1], "Test Guard", ZoneNames::TABLE);        // ValidDefender$ You
    place(players[1], "Test Hunter", ZoneNames::TABLE);       // ValidDefender$ Opponent
    place(players[1], "Test Walker Guard", ZoneNames::TABLE); // ValidDefender$ Planeswalker.YouCtrl
    game->setActivePhase(kDeclareAttackers);
    Server_Card *atOne = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *atTwo = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], atOne, 1), Response::RespOk);
    ASSERT_EQ(declare(players[0], atTwo, 2), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    // Blocks lock once every attacked player confirmed: both defenders have an attacker to answer.
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[2]), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[1]);
    EXPECT_EQ(offeredNamed(mine, "Test Guard"), 1) << "player 1 was attacked";
    EXPECT_EQ(offeredNamed(mine, "Test Hunter"), 1) << "player 2 is an opponent";
    EXPECT_EQ(offeredNamed(mine, "Test Walker Guard"), 0) << "no planeswalker was attacked";
}

TEST_F(TrigCombatParamsBlocksTest, DefenderPlaneswalkerFormIsOfferedForAPlaneswalkerYouControl)
{
    startGame();
    place(players[1], "Test Walker Guard", ZoneNames::TABLE);
    Server_Card *walker = place(players[1], "Test Walker", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], bear, 1, walker->getId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[1]), "Test Walker Guard"), 1);
}

} // namespace
