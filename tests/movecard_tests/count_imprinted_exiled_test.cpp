/** @file count_imprinted_exiled_test.cpp
 *  @brief P2b-rest: Count$Imprinted (and Imprinted$CardManaCost) read the source's imprinted cards, and Exiled$Card* reads
 *         the card an ExileFromGrave cost exiled (paidExiled), including its undo.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    {"gem", "Name:Test Gem\nManaCost:3\nTypes:Artifact\n"},
    // A permanent whose imprinted cards feed Count$ImprintedSize / Imprinted$CardManaCost.
    {"imprinter", "Name:Test Imprinter\nManaCost:1\nTypes:Artifact\n"
                  "A:AB$ Token | Cost$ T | TokenAmount$ X | TokenScript$ w_1_1_herd | TokenOwner$ You\n"
                  "SVar:X:Count$ImprintedSize\n"},
    {"cmc_imprinter", "Name:Test Mana Imprinter\nManaCost:1\nTypes:Artifact\n"
                      "A:AB$ Token | Cost$ T | TokenAmount$ X | TokenScript$ w_1_1_herd | TokenOwner$ You\n"
                      "SVar:X:Imprinted$CardManaCost\n"},
    // An activated ability whose cost exiles a card from the graveyard; the exiled card's mana value is gained as life.
    {"exiler", "Name:Test Exiler\nManaCost:1\nTypes:Artifact\n"
               "A:AB$ GainLife | Cost$ ExileFromGrave<1/Card> | LifeAmount$ X\n"
               "SVar:X:Exiled$CardManaCost\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Imprinter", "Test Mana Imprinter", "Test Exiler", "Test Gem"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CountImprintedExiledTest : public ::testing::Test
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
        server.library.addTokenScript("w_1_1_herd",
                                      "Name:Test Herd Token\nColors:white\nTypes:Creature Sheep\nPT:1/1\nOracle:\n");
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

    /// Activates ability @p index of @p source with pay_cost and returns the ability token now on the stack.
    static Server_Card *activate(Server_Player *player, const Server_Card *source, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        Server_Card *token = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            token = card;
        }
        return token;
    }

    static Response::ResponseCode pay(Server_Player *player, Server_Card *token, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(token ? token->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdPayCost(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static int herdTokens(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getName() == QLatin1String("Test Herd Token");
        }
        return n;
    }
};

TEST_F(CountImprintedExiledTest, ImprintedSizeMakesOneTokenPerImprintedCardAndUndoes)
{
    startGame();
    Server_Card *imprinter = put(players[0], "Test Imprinter");
    Server_Card *gem = put(players[0], "Test Gem", ZoneNames::HAND);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(imprinter, nullptr);
    ASSERT_NE(gem, nullptr);
    ASSERT_NE(bear, nullptr);
    imprinter->setImprintedCards({gem, bear});

    GameEventStorage ges;
    Server_Card *token = activate(players[0], imprinter, 0, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], token, resolveEvents), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 2) << "Count$ImprintedSize read the two imprinted cards";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 0);
}

TEST_F(CountImprintedExiledTest, ImprintedCardManaCostSumsTheImprintedCards)
{
    startGame();
    Server_Card *imprinter = put(players[0], "Test Mana Imprinter");
    Server_Card *gem = put(players[0], "Test Gem", ZoneNames::HAND);   // mana value 3
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND); // mana value 2
    ASSERT_NE(imprinter, nullptr);
    ASSERT_NE(gem, nullptr);
    ASSERT_NE(bear, nullptr);
    imprinter->setImprintedCards({gem, bear});

    GameEventStorage ges;
    Server_Card *token = activate(players[0], imprinter, 0, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], token, resolveEvents), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 5) << "Imprinted$CardManaCost summed 3 + 2";
}

TEST_F(CountImprintedExiledTest, ExileFromGraveCostRecordsTheExiledCardAndItsManaValue)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *exiler = put(p, "Test Exiler");
    Server_Card *gem = put(p, "Test Gem", ZoneNames::GRAVE);
    ASSERT_NE(exiler, nullptr);
    ASSERT_NE(gem, nullptr);

    GameEventStorage activateEvents;
    Server_Card *token = activate(p, exiler, 0, activateEvents);
    ASSERT_NE(token, nullptr);
    EXPECT_FALSE(token->getPaidExiled().has_value()) << "the pick is asked first";

    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost asks which card to exile";
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(gem->getId())},
                                  answerEvents),
              Response::RespOk);
    ASSERT_TRUE(token->getPaidExiled().has_value());
    ASSERT_EQ(token->getPaidExiled()->size(), 1);
    EXPECT_EQ(token->getPaidExiled()->first().cmc, 3);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1);

    const int life = p->getLifeTotal();
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life + 3) << "Exiled$CardManaCost read the exiled card";
}

TEST_F(CountImprintedExiledTest, UndoOfTheExilePaymentRestoresTheCardAndClearsTheFacts)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *exiler = put(p, "Test Exiler");
    Server_Card *gem = put(p, "Test Gem", ZoneNames::GRAVE);
    ASSERT_NE(exiler, nullptr);
    ASSERT_NE(gem, nullptr);

    GameEventStorage activateEvents;
    Server_Card *token = activate(p, exiler, 0, activateEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(gem->getId())},
                                  answerEvents),
              Response::RespOk);
    ASSERT_TRUE(token->getPaidExiled().has_value());

    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1) << "the exiled card is back in the graveyard";
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_FALSE(token->getPaidExiled().has_value());
}

TEST_F(CountImprintedExiledTest, AutomationOffRefusesTheActivation)
{
    startGame(false, false);
    Server_Card *imprinter = put(players[0], "Test Imprinter");
    ASSERT_NE(imprinter, nullptr);
    Command_ActivateAbility cmd;
    cmd.set_card_id(imprinter->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespFunctionNotAllowed);
}

} // namespace
