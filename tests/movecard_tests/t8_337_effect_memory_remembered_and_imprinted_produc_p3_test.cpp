/** @file t8_337_effect_memory_remembered_and_imprinted_produc_p3_test.cpp
 *  @brief Effect memory, Remembered and Imprinted, producer and value forms (part 3 of 4): a token that remembers
 *         the permanent that made it (RememberSource$), read by the token's own static as
 *         `Remembered$CardCounters.<KIND>`.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    // Gutter Grime / Saproling Burst: the token remembers the permanent that made it, and its own static reads the
    // counters on that card.
    {"grime", "Name:Test Grime\nManaCost:1 G\nTypes:Enchantment\n"
              "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | SubAbility$ DBToken\n"
              "SVar:DBToken:DB$ Token | TokenScript$ mem_token | TokenOwner$ You | RememberSource$ True\n"},
    {"plain", "Name:Test Plain\nManaCost:1 G\nTypes:Enchantment\n"
              "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | SubAbility$ DBToken\n"
              "SVar:DBToken:DB$ Token | TokenScript$ mem_token | TokenOwner$ You\n"},
    // Synth Eradicator: an optional player counter remembers the player, and a later Effect reads that memory.
    {"battery", "Name:Test Battery\nManaCost:1\nTypes:Artifact\n"
                "A:AB$ PutCounter | Cost$ 0 | Defined$ You | CounterType$ ENERGY | CounterNum$ 2 | "
                "RememberPut$ True | SubAbility$ DBRead\n"
                "SVar:DBRead:DB$ GainLife | LifeAmount$ 3 | ConditionDefined$ Remembered | "
                "ConditionPresent$ Player | ConditionCompare$ GE1\n"},
    {"batteryopp", "Name:Test Battery Opp\nManaCost:1\nTypes:Artifact\n"
                   "A:AB$ PutCounter | Cost$ 0 | Defined$ Opponent | CounterType$ ENERGY | CounterNum$ 1 | "
                   "RememberPut$ True | SubAbility$ DBRead\n"
                   "SVar:DBRead:DB$ GainLife | LifeAmount$ 3 | ConditionDefined$ Remembered | "
                   "ConditionPresent$ Opponent | ConditionCompare$ GE1\n"},
};

const char *kMemToken =
    "Name:Memory Token\nManaCost:no cost\nTypes:Creature Memory\nPT:0/0\n"
    "S:Mode$ Continuous | SetPower$ MemPT | SetToughness$ MemPT | CharacteristicDefining$ True\n"
    "SVar:MemPT:Remembered$CardCounters.P1P1\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Grime", "Test Grime", "Test Plain", "Test Plain", "Test Battery", "Test Battery",
                             "Test Battery Opp", "Test Battery Opp"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8337EffectMemoryP3Test : public ::testing::Test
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
        server.library.addTokenScript("mem_token", kMemToken);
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to (a zone name) outside any command.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(from == ZoneNames::DECK ? index : cards[index]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                          Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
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

    /// Activates ability @p index of @p source and resolves it.
    Response::ResponseCode activateAndResolve(Server_Card *source, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode activated = players[0]->cmdActivateAbility(cmd, rc, ges);
        if (activated != Response::RespOk) {
            return activated;
        }
        Server_Card *onStack = zone(players[0], ZoneNames::STACK)->getCards().last();
        return resolve(players[0], onStack, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int life(Server_Player *player)
    {
        const Server_Counter *life = player->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr);
        return life ? life->getCount() : 0;
    }

    /// A player counter by name ("energy", "poison", ...), 0 when the player has none.
    static int playerCounter(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName().compare(name, Qt::CaseInsensitive) == 0) {
                return counter->getCount();
            }
        }
        return 0;
    }

    /// The first token made from @p script on @p player's battlefield.
    static Server_Card *token(Server_Player *player, const QString &script)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getTokenScript() == script) {
                return card;
            }
        }
        return nullptr;
    }

    /// The reasons the chain check gives a one-link face (`A:` line plus SVars).
    static QStringList chainReasons(const QString &link, const QString &svars = {})
    {
        const QString text =
            QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + link + QLatin1Char('\n') + svars;
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no-ability")};
    }
};

// ---------------------------------------------------------------------------------------------------------------
// Token RememberSource$: the token remembers the permanent that made it.
// ---------------------------------------------------------------------------------------------------------------

TEST_F(T8337EffectMemoryP3Test, TokenRememberSourceIsRead)
{
    const QStringList reasons =
        chainReasons(QStringLiteral("SP$ Token | TokenScript$ mem_token | RememberSource$ True"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("token-param:Token.RememberSource")))
        << reasons.join(',').toStdString();
}

TEST_F(T8337EffectMemoryP3Test, TokenRememberSourceUnreadableValueStaysManual)
{
    const QStringList reasons =
        chainReasons(QStringLiteral("SP$ Token | TokenScript$ mem_token | RememberSource$ Sometimes"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("token-param:Token.RememberSource")))
        << reasons.join(',').toStdString();
}

TEST_F(T8337EffectMemoryP3Test, TokenRemembersItsSource)
{
    startGame();
    Server_Card *source = put(players[0], "Test Grime");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    Server_Card *made = token(players[0], QStringLiteral("mem_token"));
    ASSERT_NE(made, nullptr);
    EXPECT_EQ(made->getRememberedCards(), QList<Server_Card *>({source}));
    EXPECT_TRUE(made->isRememberedKnown());
}

// The token's own static reads the source's counters through `Remembered$CardCounters.P1P1`.
TEST_F(T8337EffectMemoryP3Test, TokenStaticReadsCountersOnTheRememberedSource)
{
    startGame();
    Server_Card *source = put(players[0], "Test Grime");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_EQ(source->getCounter(source->counterIdForType(QStringLiteral("P1P1"))), 2);
    Server_Card *made = token(players[0], QStringLiteral("mem_token"));
    ASSERT_NE(made, nullptr);
    EXPECT_EQ(made->getPT(), QStringLiteral("2/2"));
}

// Without RememberSource$ the token has no memory of its maker, so the static has nothing to read.
TEST_F(T8337EffectMemoryP3Test, TokenWithoutRememberSourceHasNoMemory)
{
    startGame();
    Server_Card *source = put(players[0], "Test Plain");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    Server_Card *made = token(players[0], QStringLiteral("mem_token"));
    ASSERT_NE(made, nullptr);
    EXPECT_FALSE(made->isRememberedKnown());
    EXPECT_TRUE(made->getRememberedCards().isEmpty());
}

// One undo removes the token and the counters the same resolve put on the source.
TEST_F(T8337EffectMemoryP3Test, UndoRemovesTheTokenAndTheSourceCounters)
{
    startGame();
    Server_Card *source = put(players[0], "Test Grime");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_NE(token(players[0], QStringLiteral("mem_token")), nullptr);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(token(players[0], QStringLiteral("mem_token")), nullptr);
    EXPECT_EQ(source->getCounter(source->counterIdForType(QStringLiteral("P1P1"))), 0);
}

// ---------------------------------------------------------------------------------------------------------------
// PutCounter RememberPut$ on a player counter: the player is remembered, and a later condition counts it.
// ---------------------------------------------------------------------------------------------------------------

TEST_F(T8337EffectMemoryP3Test, PutCounterRememberPutOnAPlayerIsRead)
{
    const QStringList reasons = chainReasons(QStringLiteral(
        "SP$ PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ 2 | RememberPut$ True"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:PutCounter.RememberPut-with-form")))
        << reasons.join(',').toStdString();
}

TEST_F(T8337EffectMemoryP3Test, RememberedPlayerSatisfiesALaterCondition)
{
    startGame();
    Server_Card *source = put(players[0], "Test Battery");
    ASSERT_NE(source, nullptr);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    // The energy counters landed and the later link saw one remembered player (GE1), so it gained 3 life.
    EXPECT_EQ(playerCounter(players[0], QStringLiteral("energy")), 2);
    EXPECT_EQ(life(players[0]), before + 3);
}

TEST_F(T8337EffectMemoryP3Test, RememberedOpponentSatisfiesTheOpponentCondition)
{
    startGame();
    Server_Card *source = put(players[0], "Test Battery Opp");
    ASSERT_NE(source, nullptr);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    EXPECT_EQ(playerCounter(players[1], QStringLiteral("energy")), 1);
    EXPECT_EQ(life(players[0]), before + 3);
}

TEST_F(T8337EffectMemoryP3Test, UndoRemovesThePlayerCounterAndTheLife)
{
    startGame();
    Server_Card *source = put(players[0], "Test Battery");
    ASSERT_NE(source, nullptr);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_EQ(life(players[0]), before + 3);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(playerCounter(players[0], QStringLiteral("energy")), 0);
    EXPECT_EQ(life(players[0]), before);
}

} // namespace

