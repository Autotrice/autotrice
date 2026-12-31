/** @file phase_enchanted_trigger_test.cpp
 *  @brief Mode$ Phase `ValidPlayer$` naming the source's attachment (`Player.EnchantedBy`, `Opponent.EnchantedBy`,
 *         `Player.EnchantedController`) and `Phase$` naming both main phases. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kCurse = "Name:Test Curse\nManaCost:B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\nT:Mode$ Phase | "
                     "Phase$ Upkeep | ValidPlayer$ Player.EnchantedBy | TriggerZones$ Battlefield | Execute$ "
                     "TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
const char *kOppCurse = "Name:Test Opp Curse\nManaCost:B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\nT:Mode$ "
                        "Phase | Phase$ Upkeep | ValidPlayer$ Opponent.EnchantedBy | TriggerZones$ Battlefield | "
                        "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
const char *kAura = "Name:Test Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\nT:Mode$ Phase | Phase$ "
                    "Upkeep | ValidPlayer$ Player.EnchantedController | TriggerZones$ Battlefield | Execute$ "
                    "TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
const char *kClock = "Name:Test Clock\nManaCost:2\nTypes:Artifact\nT:Mode$ Phase | Phase$ Main | ValidPlayer$ You | "
                     "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Curse", "Test Opp Curse", "Test Aura", "Test Clock", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PhaseEnchantedTriggerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("curse", kCurse);
        server.library.addScript("oppcurse", kOppCurse);
        server.library.addScript("aura", kAura);
        server.library.addScript("clock", kClock);
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    void startGame(bool automate = true)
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

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    void phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        ResponseContainer rc(0);
        GameEventStorage ges;
        passAsJudge(command, ges);
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    void nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        passAsJudge(command, ges);
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static int offers(Server_Player *player)
    {
        int count = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            count += card->isOfferedTrigger() ? 1 : 0;
        }
        return count;
    }
};

TEST_F(PhaseEnchantedTriggerTest, ACurseFiresOnlyOnTheEnchantedPlayersUpkeep)
{
    startGame();
    Server_Card *curse = put(players[0], "Test Curse", ZoneNames::TABLE);
    ASSERT_NE(curse, nullptr);
    curse->setEnchantedPlayerId(players[1]->getPlayerId());
    phase(players[0], 1);
    EXPECT_EQ(offers(players[0]), 0);
    nextTurn(players[0]);
    phase(players[1], 1);
    EXPECT_EQ(offers(players[0]), 1);
}

TEST_F(PhaseEnchantedTriggerTest, OpponentEnchantedByIgnoresACurseOnItsOwnController)
{
    startGame();
    Server_Card *curse = put(players[0], "Test Opp Curse", ZoneNames::TABLE);
    ASSERT_NE(curse, nullptr);
    curse->setEnchantedPlayerId(players[0]->getPlayerId());
    phase(players[0], 1);
    EXPECT_EQ(offers(players[0]), 0);
    curse->setEnchantedPlayerId(players[1]->getPlayerId());
    nextTurn(players[0]);
    phase(players[1], 1);
    EXPECT_EQ(offers(players[0]), 1);
}

TEST_F(PhaseEnchantedTriggerTest, AnAuraFiresOnTheUpkeepOfTheEnchantedCreaturesController)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrow(players[0], aura, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], aura), Response::RespOk);
    phase(players[0], 1);
    EXPECT_EQ(offers(players[0]), 0);
    nextTurn(players[0]);
    phase(players[1], 1);
    EXPECT_EQ(offers(players[0]), 1);
}

TEST_F(PhaseEnchantedTriggerTest, AnUnattachedAuraNeverFires)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Aura", ZoneNames::TABLE), nullptr);
    phase(players[0], 1);
    EXPECT_EQ(offers(players[0]), 0);
}

TEST_F(PhaseEnchantedTriggerTest, MainNamesBothMainPhases)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Clock", ZoneNames::TABLE), nullptr);
    phase(players[0], 3);
    EXPECT_EQ(offers(players[0]), 1);
    phase(players[0], 4);
    EXPECT_EQ(offers(players[0]), 1);
    phase(players[0], 9);
    EXPECT_EQ(offers(players[0]), 2);
}

} // namespace
