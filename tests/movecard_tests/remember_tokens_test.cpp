/** @file remember_tokens_test.cpp
 *  @brief W16-REMEMBER-TOKENS: later links that read RememberTokens$ tokens.
 *  @ingroup Tests
 */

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

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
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
    {"coup",
     "Name:Test Coup\nManaCost:2 W\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 2 | TokenScript$ g_1_1_saproling | "
     "RememberTokens$ True | SubAbility$ D\nSVar:D:DB$ DestroyAll | ValidCards$ Creature.!IsRemembered | "
     "SubAbility$ C\nSVar:C:DB$ Cleanup | ClearRemembered$ True\n"},
    {"charm",
     "Name:Test Charm\nManaCost:2 W\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 2 | TokenScript$ g_1_1_saproling | "
     "RememberTokens$ True | SubAbility$ P\nSVar:P:DB$ PumpAll | ValidCards$ Creature.IsRemembered | "
     "KW$ First Strike | SubAbility$ C\nSVar:C:DB$ Cleanup | ClearRemembered$ True\n"},
    {"appeal", "Name:Test Appeal\nManaCost:R R\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_saproling | "
               "RememberTokens$ True | SubAbility$ P\nSVar:P:DB$ Pump | Defined$ Remembered | NumAtt$ +7 | "
               "SubAbility$ C\nSVar:C:DB$ Cleanup | ClearRemembered$ True\n"},
    {"chosen", "Name:Test Chosen\nManaCost:2 W\nTypes:Creature Cat\nPT:3/3\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Enchantment.YouCtrl | "
               "TriggerZones$ Battlefield | Execute$ T\n"
               "SVar:T:DB$ Token | TokenScript$ g_1_1_saproling | RememberTokens$ True | SubAbility$ A\n"
               "SVar:A:DB$ Attach | Object$ TriggeredCardLKICopy | Defined$ Remembered | Optional$ True | "
               "ConditionDefined$ TriggeredCardLKICopy | ConditionPresent$ Aura | ConditionCompare$ GE1 | "
               "SubAbility$ C\nSVar:C:DB$ Cleanup | ClearRemembered$ True\n"},
    {"stage", "Name:Test Stage\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_saproling | "
              "RememberTokens$ True | SubAbility$ S\nSVar:S:DB$ PutCounterAll | ValidCards$ "
              "Saproling.!IsRemembered+token+YouCtrl | "
              "CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ C\nSVar:C:DB$ Cleanup | ClearRemembered$ True\n"},
    {"visage", "Name:Test Visage\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | SubAbility$ T\n"
               "SVar:T:DB$ Token | TokenScript$ b_x_x_spirit | TokenOwner$ You | TokenPower$ dX | TokenToughness$ dY\n"
               "SVar:dX:Targeted$CardPower\nSVar:dY:Targeted$CardToughness\n"},
    {"ward", "Name:Test Ward\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};
static ServerInfo_Prompt promptOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext).prompt();
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Coup", "Test Charm", "Test Appeal", "Test Chosen", "Test Ward", "Test Stage",
                             "Test Stage", "Test Visage"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RememberTokensTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                                       "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
        server.library.addTokenScript("b_x_x_spirit",
                                      "Name:Spirit Token\nManaCost:no cost\nTypes:Creature Spirit\nPT:0/0\n");
        server.library.addTokenScript("g_1_1_saproling",
                                      "Name:Saproling Token\nManaCost:no cost\nTypes:Creature Saproling\nPT:1/1\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    static int tokenCount(Server_Player *player, const char *script = "c_a_clue_draw")
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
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

    static Server_Card *only(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::TABLE)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

} // namespace

TEST_F(RememberTokensTest, DestroyAllOtherCreaturesSparesTheNewTokens)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Coup", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 2);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_TRUE(players[1]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(RememberTokensTest, PumpAllRememberedReachesOnlyTheNewTokens)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Charm", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 2);
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        EXPECT_EQ(buff.addKeywords, QStringList({"First Strike"}));
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(RememberTokensTest, PumpOfRememberedTokensAddsPower)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Appeal", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().addPower, 7);
}

TEST_F(RememberTokensTest, TheEnteringAuraMayMoveOntoTheNewToken)
{
    startGame();
    put(players[0], "Test Chosen", ZoneNames::TABLE);
    Server_Card *ward = enter(players[0], "Test Ward");
    ASSERT_NE(ward, nullptr);
    // #1781: an Aura put onto the battlefield without being cast first chooses what it enchants (CR 303.4f); Test
    // Chosen is the only creature. Its enters trigger is offered once the Aura has entered.
    const PendingResolve *host = game->getPendingResolve();
    ASSERT_NE(host, nullptr);
    ASSERT_TRUE(host->enterAttachHost);
    GameEventStorage hostGes;
    ASSERT_EQ(answer(players[0], host->promptId, {0}, hostGes), Response::RespOk);
    ASSERT_NE(ward->getParentCard(), nullptr);
    EXPECT_EQ(ward->getParentCard()->getName(), QStringLiteral("Test Chosen"));
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    const ServerInfo_Prompt may = promptOf(ges);
    ASSERT_EQ(may.kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage yes;
    ASSERT_EQ(answer(players[0], may.prompt_id(), {0}, yes), Response::RespOk);
    ASSERT_EQ(tokenCount(players[0], "g_1_1_saproling"), 1);
    ASSERT_NE(ward->getParentCard(), nullptr);
    EXPECT_EQ(ward->getParentCard()->getTokenScript(), QStringLiteral("g_1_1_saproling"));
}

TEST_F(RememberTokensTest, CounterSweepSkipsTheNewTokenButReachesTheOlderOne)
{
    startGame();
    Server_Card *first = put(players[0], "Test Stage", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], first), Response::RespOk);
    ASSERT_EQ(tokenCount(players[0], "g_1_1_saproling"), 1);
    Server_Card *older = only(players[0]);
    EXPECT_EQ(older->getCounter(older->counterIdForType(QStringLiteral("P1P1"))), 0);
    Server_Card *second = put(players[0], "Test Stage", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], second), Response::RespOk);
    ASSERT_EQ(tokenCount(players[0], "g_1_1_saproling"), 2);
    Server_Card *newer = only(players[0]);
    ASSERT_NE(newer, older);
    EXPECT_EQ(older->getCounter(older->counterIdForType(QStringLiteral("P1P1"))), 1);
    EXPECT_EQ(newer->getCounter(newer->counterIdForType(QStringLiteral("P1P1"))), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 1);
    EXPECT_EQ(older->getCounter(older->counterIdForType(QStringLiteral("P1P1"))), 0);
}

TEST_F(RememberTokensTest, TokenIsMadeAsBigAsTheDestroyedCreatureAndUndoRemovesIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Visage", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_TRUE(players[1]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(tokenCount(players[0], "b_x_x_spirit"), 1);
    EXPECT_EQ(only(players[0])->getPT(), QStringLiteral("2/2"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "b_x_x_spirit"), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}
