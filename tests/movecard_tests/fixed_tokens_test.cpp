/** @file fixed_tokens_test.cpp
 *  @brief Tests for Investigate (MASS-S1): the fixed-token APIs run as Token effects. The support check, the
 *         Clue made for the caster, amounts, the missing token script refusal, the 100 token cap and undo.
 *         Scripts are made-up cards; the Clue token script is a made-up stand-in for the operator's checkout.
 *  @ingroup Tests
 */

// Grouped test: the suite main defines `RNG_Abstract *rng = nullptr;`, so it is not redefined here.

#include "game/effect_handler.h"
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
const char *kScripts[][2] = {
    {"investigate", "Name:Test Investigate\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Investigate\n"},
    {"investigate3", "Name:Test Investigate Three\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Investigate | Num$ 3\n"},
    {"investigatemany", "Name:Test Investigate Many\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Investigate | Num$ 101\n"},
    // TOKEN-AMOUNT-EXPR: Num$ is a computed amount (here, one Clue per opponent).
    {"investigateopps", "Name:Test Investigate Opponents\nManaCost:2 U\nTypes:Sorcery\n"
                        "A:SP$ Investigate | Num$ X\nSVar:X:PlayerCountOpponents$Amount\n"},
    // A summed player number: each opponent's hand size added up once.
    {"investigatehands", "Name:Test Investigate Hands\nManaCost:2 U\nTypes:Sorcery\n"
                         "A:SP$ Investigate | Num$ X\nSVar:X:PlayerCountOpponents$CardsInHand\n"},
    // One resolve, three links: a Token link then two Investigate links. 60 + 20 + 20 = 100 is allowed; 60 + 21 + 20 is
    // not.
    {"chainunder", "Name:Test Chain Under\nManaCost:2 U\nTypes:Sorcery\n"
                   "A:SP$ Token | TokenScript$ c_a_clue_draw | TokenAmount$ 60 | SubAbility$ DBOne\n"
                   "SVar:DBOne:DB$ Investigate | Num$ 20 | SubAbility$ DBTwo\nSVar:DBTwo:DB$ Investigate | Num$ 20\n"},
    {"chainover", "Name:Test Chain Over\nManaCost:2 U\nTypes:Sorcery\n"
                  "A:SP$ Token | TokenScript$ c_a_clue_draw | TokenAmount$ 60 | SubAbility$ DBOne\n"
                  "SVar:DBOne:DB$ Investigate | Num$ 21 | SubAbility$ DBTwo\nSVar:DBTwo:DB$ Investigate | Num$ 20\n"},
    {"investigatecasts", "Name:Test Investigate Casts\nManaCost:2 U\nTypes:Sorcery\n"
                         "A:SP$ Investigate | Num$ X\nSVar:X:Count$TotalCommanderCastFromCommandZone\n"},
    {"investigategrave", "Name:Test Investigate Grave\nManaCost:2 U\nTypes:Sorcery\n"
                         "A:SP$ Investigate | Num$ X\nSVar:X:Count$wasCastFromGraveyard.3.1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Investigate", "Test Investigate Three", "Test Investigate Many",
                             "Test Investigate Opponents", "Test Investigate Hands", "Test Chain Under",
                             "Test Chain Over", "Test Investigate Casts", "Test Investigate Grave"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FixedTokensTest : public ::testing::Test
{
protected:
    bool withClueScript = true;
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
        withClueScript = std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()).find("Missing") ==
                         std::string::npos;
        if (withClueScript) {
            server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                                           "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
        }
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
        GameConfig config{
            .creatorInfo = users[0],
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
            .commanderRules =
                std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()).find("Commander") !=
                std::string::npos,
            .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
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

    static int tokenCount(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String("c_a_clue_draw") ? 1 : 0;
        }
        return n;
    }
};

TEST_F(FixedTokensTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Investigate")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Investigate | Num$ 2 | Defined$ You")), QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ Investigate | Num$ X")).isEmpty()); // no SVar to read X from
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Investigate | Num$ 0")).isEmpty());
    // TOKEN-AMOUNT-EXPR: a computed Num$ stands when the board can work the SVar out, as for Token's TokenAmount$.
    const QMap<QString, QString> opponentCount{{"X", "PlayerCountOpponents$Amount"}};
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Investigate | Num$ X"), false, &opponentCount), QStringList{});
    const QMap<QString, QString> unreadable{{"X", "Count$Colors"}};
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Investigate | Num$ X"), false, &unreadable).isEmpty());
    // #1983: Investigate reads ValidTgts$ naming a player. Defined$ Player names several token makers, which the
    // handler refuses, so it stays manual (#2283).
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Investigate | Defined$ Player")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Investigate | ValidTgts$ Player")).isEmpty());
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ Investigate | RememberInvestigatingPlayers$ True")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Investigate")), nullptr);
}

TEST_F(FixedTokensTest, InvestigateMakesAClueForTheCasterAndUndoes)
{
    startGame();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Investigate", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 1);
    EXPECT_EQ(tokenCount(players[1]), 0);
    const Server_Card *clue = players[0]->getZones().value(ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(clue->getName(), QStringLiteral("Clue Token"));
    EXPECT_FALSE(clue->getTapped());

    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 0);
}

TEST_F(FixedTokensTest, NumMakesThatManyClues)
{
    startGame();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Investigate Three", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 0);
}

TEST_F(FixedTokensTest, ComputedNumMakesOneCluePerOpponent)
{
    startGame();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Investigate Opponents", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2); // 3 players in the game: 2 opponents
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 0);
}

TEST_F(FixedTokensTest, SummedPlayerNumberCountsEachPlayerOnce)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[2], "Test Bear", ZoneNames::HAND);
    int hands = 0;
    for (int i = 1; i < 3; ++i) {
        hands += players[i]->getZones().value(ZoneNames::HAND)->getCards().size();
    }
    ASSERT_EQ(hands, 2);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Investigate Hands", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), hands); // every opponent's hand summed once, not once per fill
}

/// Moves @p card from its zone to @p player's stack, as casting it does.
void castFrom(Server_Player *player, Server_Card *card, const char *zone)
{
    Server_CardZone *from = player->getZones().value(zone);
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    EXPECT_EQ(player->moveCard(ges, from, {&move}, player->getZones().value(ZoneNames::STACK), 0, 0), Response::RespOk);
}

/// A client's explicit cast of @p card from @p zone onto @p player's stack.
void castCommand(Server_Player *player, Server_Card *card, const char *zone)
{
    Command_MoveCard cmd;
    cmd.set_start_player_id(player->getPlayerId());
    cmd.set_start_zone(zone);
    cmd.set_target_player_id(player->getPlayerId());
    cmd.set_target_zone(ZoneNames::STACK);
    cmd.set_x(-1);
    cmd.set_y(0);
    cmd.set_intent(Command_MoveCard::INTENT_CAST);
    cmd.mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(player->cmdMoveCard(cmd, rc, ges), Response::RespOk);
}

TEST_F(FixedTokensTest, CommanderCastCountReadsTheTax)
{
    startGame();
    Server_Card *commander = put(players[0], "Test Bear", ZoneNames::COMMAND);
    ASSERT_TRUE(commander->isCommander()); // entering your own command zone designates it
    castCommand(players[0], commander, ZoneNames::COMMAND);
    put(players[0], "Test Investigate Casts", ZoneNames::STACK);
    Server_Card *spell = nullptr; // the stack inserts at the front, so find the sorcery by name
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        spell = card->getName() == QLatin1String("Test Investigate Casts") ? card : spell;
    }
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 1);
}

TEST_F(FixedTokensTest, CastFromGraveyardPicksTheBiggerAmount)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Investigate Grave", ZoneNames::GRAVE);
    castFrom(players[0], spell, ZoneNames::GRAVE);
    ASSERT_EQ(resolve(players[0], players[0]->getZones().value(ZoneNames::STACK)->getCards().last()), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 3);
}

TEST_F(FixedTokensTest, AMissingTokenScriptRefusesWithTheTokenReason)
{

    startGame();
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Investigate", ZoneNames::STACK)), Response::RespContextError);
    EXPECT_EQ(tokenCount(players[0]), 0);
}

TEST_F(FixedTokensTest, MoreThanTheTokenCapRefuses)
{
    startGame();
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Investigate Many", ZoneNames::STACK)),
              Response::RespContextError);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(FixedTokensTest, TheCapCountsEveryLinkOfOneResolveAndStaysOneUndoUnit)
{
    startGame();
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Chain Under", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 100);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 0);
}

TEST_F(FixedTokensTest, ALinkThatPushesTheResolveOverTheCapRefusesTheWholeResolve)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Chain Over", ZoneNames::STACK);
    EXPECT_EQ(resolve(players[0], spell), Response::RespContextError);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

} // namespace
