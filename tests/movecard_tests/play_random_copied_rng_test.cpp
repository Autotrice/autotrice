/** @file play_random_copied_rng_test.cpp
 *  @brief The RandomCopied cast pick (Play with AnySupportedCard$ Names:...) draws from the server RNG, so a
 *         scripted RNG fixes which named card is copied (CR 706.10 style random choice; no hidden generator).
 *  @ingroup Tests
 */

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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class FixedRng : public RNG_Abstract
{
public:
    bool highest = false;
    unsigned int rand(int min, int max) override
    {
        return static_cast<unsigned int>(highest ? max : min);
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
    {"roulette",
     "Name:Test Roulette\n"
     "ManaCost:U\n"
     "Types:Sorcery\n"
     "A:SP$ Play | AnySupportedCard$ Names:Test Cheap Bolt,Test Big Blast | RandomCopied$ True | CopyCard$ True | "
     "WithoutManaCost$ True\n"},
    {"cheap_bolt", "Name:Test Cheap Bolt\nManaCost:1 R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 3\n"},
    {"big_blast", "Name:Test Big Blast\nManaCost:3 R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 5\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Roulette", "main");
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayRandomCopiedRngTest : public ::testing::Test
{
protected:
    FixedRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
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

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    /// Resolves Test Roulette and returns the name of the card copied onto the stack.
    QString resolveRoulette()
    {
        Server_Player *p0 = players[0];
        Server_CardZone *deck = p0->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = p0->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == QLatin1String("Test Roulette")) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(p0->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                break;
            }
        }
        Server_Card *spell = stack->getCards().value(0);
        EXPECT_NE(spell, nullptr);
        if (!spell) {
            return {};
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(p0->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        for (Server_Card *c : stack->getCards()) {
            if (c != spell && c->getName() != QLatin1String("Test Roulette")) {
                return c->getName();
            }
        }
        return {};
    }
};

} // namespace

// The pick is index(size) on the server RNG: a lowest RNG picks the first named card, a highest RNG the last.
TEST_F(PlayRandomCopiedRngTest, LowestRngCopiesTheFirstNamedCard)
{
    testRng.highest = false;
    EXPECT_EQ(resolveRoulette(), QStringLiteral("Test Cheap Bolt"));
}

TEST_F(PlayRandomCopiedRngTest, HighestRngCopiesTheLastNamedCard)
{
    testRng.highest = true;
    EXPECT_EQ(resolveRoulette(), QStringLiteral("Test Big Blast"));
}
