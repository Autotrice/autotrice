/** @file t8_183_copypermanent_subjects_enchanted_exiled_imprin_test.cpp
 *  @brief t8-183: CopyPermanent copies its `Defined$` subjects Enchanted (the host of the source's attachment) and
 *         Exiled (the card a cost exiled), with undo; Imprinted stays planned. Made-up cards.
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
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    // An Aura that copies the creature it is attached to.
    {"aura", "Name:Test Aura\nManaCost:1\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "A:AB$ CopyPermanent | Cost$ 0 | Defined$ Enchanted\n"},
    // An artifact whose activated cost exiles a creature card from a graveyard; the copy is of that card.
    {"exiler", "Name:Test Exiler\nManaCost:1\nTypes:Artifact\n"
               "A:AB$ CopyPermanent | Cost$ ExileFromGrave<1/Creature> | Defined$ Exiled\n"},
    // A permanent that copies the cards imprinted on it.
    {"imprinter", "Name:Test Imprinter\nManaCost:1\nTypes:Artifact\n"
                  "A:AB$ CopyPermanent | Cost$ 0 | Defined$ Imprinted\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Aura", "Test Exiler", "Test Imprinter"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Gem", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopySubjectTest : public ::testing::Test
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

    /// Moves the first card called @p name from the hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }
};

// Enchanted is the host of the source's attachment: the token is a copy of the enchanted creature, and undo removes it.
TEST_F(CopySubjectTest, EnchantedCopiesTheHostAndUndoRemovesIt)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::TABLE);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(aura, nullptr);
    aura->setParentCard(host);
    GameEventStorage activateEvents;
    Server_Card *token = activate(players[0], aura, 0, activateEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], token, resolveEvents), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

// Exiled is the card a cost exiled: the token is a copy of the creature card the ExileFromGrave cost sent to exile.
TEST_F(CopySubjectTest, ExiledCopiesTheCostExiledCard)
{
    startGame();
    Server_Card *exiler = put(players[0], "Test Exiler", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(exiler, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage activateEvents;
    Server_Card *token = activate(players[0], exiler, 0, activateEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(players[0], token, payEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost asks which card to exile";
    GameEventStorage answerEvents;
    ASSERT_EQ(players[0]->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(bear->getId())},
                                           answerEvents),
              Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], token, resolveEvents), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
}

// Imprinted is the source's imprinted cards, one copy of each.
TEST_F(CopySubjectTest, ImprintedCopiesTheImprintedCards)
{
    startGame();
    Server_Card *imprinter = put(players[0], "Test Imprinter", ZoneNames::TABLE);
    Server_Card *gem = put(players[0], "Test Gem", ZoneNames::EXILE); // an imprinted card is in exile
    ASSERT_NE(imprinter, nullptr);
    ASSERT_NE(gem, nullptr);
    imprinter->setImprintedCards({gem});
    GameEventStorage activateEvents;
    Server_Card *token = activate(players[0], imprinter, 0, activateEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], token, resolveEvents), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Gem"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Gem"), 0);
}

} // namespace
