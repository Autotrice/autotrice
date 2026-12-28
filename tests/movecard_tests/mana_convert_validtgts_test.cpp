/** @file mana_convert_validtgts_test.cpp
 *  @brief W23-3: ManaConvert server enforcement, Mana.ValidTgts, and remaining mana-x: W23-3: ManaConvert server
 * enforcement, Mana.ValidTgts, and remaining mana-x Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
    // I10: an UnlessCost$ is paid from the pool; a ManaConvert on the board or in an Effect applies to it too.
    {"tithe", "Name:Test Tithe\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 5 | UnlessCost$ R | "
              "UnlessSwitched$ True\n"},
    {"lens", "Name:Test Lens\nManaCost:2\nTypes:Artifact\nS:Mode$ ManaConvert | ValidPlayer$ You | ManaConversion$ "
             "AnyType->AnyColor\n"},
    {"spellonly", "Name:Test Spell Lens\nManaCost:2\nTypes:Artifact\nS:Mode$ ManaConvert | ValidPlayer$ You | ValidSA$ "
                  "Spell | ManaConversion$ AnyType->AnyColor\n"},
    {"dawnfx", "Name:Test Dawn Effect\nManaCost:1\nTypes:Sorcery\nA:SP$ Effect | StaticAbilities$ Conv\n"
               "SVar:Conv:Mode$ ManaConvert | ValidPlayer$ You | ManaConversion$ White->AnyColor\n"},
    {"boon", "Name:Test Boon\nManaCost:R\nTypes:Instant\nA:SP$ Mana | ValidTgts$ Player | Produced$ R | Amount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Boon", "main");
    }
    for (const char *name : {"Test Tithe", "Test Lens", "Test Spell Lens", "Test Dawn Effect"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ManaConvertValidtgtsTest : public ::testing::Test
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

    static void setPool(Server_Player *player, const QString &counterName, int amount)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                (void)c->setCount(amount);
            }
        }
    }

    /// Resolves Test Tithe and answers "pay"; the spell gains 5 life only when the payer paid.
    int tithe(Server_Player *p)
    {
        Server_Card *spell = put(p, "Test Tithe", ZoneNames::STACK);
        GameEventStorage ges;
        EXPECT_EQ(resolve(p, spell, ges), Response::RespOk);
        if (!game->getPendingResolve()) {
            return p->getLifeTotal(); // nothing was asked: the payer couldn't pay
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(game->getPendingResolve()->promptId);
        cmd->add_option(0);
        ResponseContainer rc2(0);
        GameEventStorage ges2;
        EXPECT_EQ(p->processGameCommand(command, rc2, ges2), Response::RespOk);
        ges2.sendToGame(game);
        return p->getLifeTotal();
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return 0;
    }

    static void aim(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        cmd.set_target_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }
};

TEST_F(ManaConvertValidtgtsTest, TargetPlayerGetsTheManaAndUndoTakesItBack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pool(players[1], "r"), 2);
    EXPECT_EQ(pool(players[0], "r"), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(pool(players[1], "r"), 0);
}

TEST_F(ManaConvertValidtgtsTest, UnlessCostIsNotPayableWithTheWrongColourWithoutAConvertingPermanent)
{
    startGame();
    setPool(players[0], "g", 1);
    tithe(players[0]);
    // The payer pays by hand: nothing is taken from the pool for a colour that can't pay it.
    EXPECT_EQ(pool(players[0], "g"), 1);
}

TEST_F(ManaConvertValidtgtsTest, UnlessCostIsPaidWithAnotherColourThroughABoardManaConvert)
{
    startGame();
    put(players[0], "Test Lens");
    setPool(players[0], "g", 1);
    const int life = players[0]->getLifeTotal();
    EXPECT_EQ(tithe(players[0]), life + 5);
    EXPECT_EQ(pool(players[0], "g"), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
}

TEST_F(ManaConvertValidtgtsTest, ALineForSpellsOnlyDoesNotReachAnUnlessCost)
{
    startGame();
    put(players[0], "Test Spell Lens");
    setPool(players[0], "g", 1);
    tithe(players[0]);
    // The payer pays by hand: nothing is taken from the pool for a colour that can't pay it.
    EXPECT_EQ(pool(players[0], "g"), 1);
}

TEST_F(ManaConvertValidtgtsTest, AnEffectsManaConvertPaysAnUnlessCostThisTurn)
{
    startGame();
    Server_Card *fx = put(players[0], "Test Dawn Effect", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], fx, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    setPool(players[0], "w", 1);
    const int life = players[0]->getLifeTotal();
    EXPECT_EQ(tithe(players[0]), life + 5);
    EXPECT_EQ(pool(players[0], "w"), 0);
}

} // namespace
