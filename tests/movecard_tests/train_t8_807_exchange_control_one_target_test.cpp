/** @file train_t8_807_exchange_control_one_target_test.cpp
 *  @brief ExchangeControl of `Defined$ Self` with up to one target, and `CantFizzle$ True` (Gilded Drake): the
 *         support check no longer raises shape:exchangeTargetCount / param:ExchangeControl.CantFizzle.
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

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const auto &face : script.faces) {
        for (const rules::AbilitySupport &a : rules::checkSupport(face).abilities) {
            all.append(a.reasons);
        }
    }
    return all;
}

QString drake(const QString &exchange)
{
    return QStringLiteral("Name:Test Drake\nManaCost:1 U\nTypes:Creature Drake\nPT:3/3\nK:Flying\n"
                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                          "Execute$ TrigExchange | TriggerDescription$ x\n"
                          "SVar:TrigExchange:DB$ ExchangeControl | Defined$ Self | ValidTgts$ Creature.OppCtrl | ") +
           exchange +
           QStringLiteral(" | SubAbility$ DBSacSelf\n"
                          "SVar:DBSacSelf:DB$ Sacrifice | SacValid$ Self | ConditionDefined$ Self | ConditionPresent$ "
                          "Card.YouCtrl\n");
}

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

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Drake", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DrakeGameTest : public ::testing::Test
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
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("drake", drake(QStringLiteral("TargetMin$ 0 | TargetMax$ 1 | CantFizzle$ True")));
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

    static Server_Card *enter(Server_Player *player, const QString &name)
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    static bool onTable(Server_Player *player, const Server_Card *card)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId()) == card;
    }

    static int inGraveyard(Server_Player *player, const QString &name)
    {
        int n = 0;
        for (const Server_Card *c : player->getZones().value(ZoneNames::GRAVE)->getCards()) {
            n += c->getName() == name;
        }
        return n;
    }
};

} // namespace

TEST_F(DrakeGameTest, ExchangesWithTheTargetAndKeepsTheDrakeWithTheOpponent)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *drake = enter(players[0], "Test Drake");
    ASSERT_NE(drake, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_TRUE(onTable(players[1], drake));
    EXPECT_TRUE(onTable(players[0], bear));
    EXPECT_EQ(inGraveyard(players[1], "Test Drake"), 0) << "the exchange was made: the Drake is not sacrificed";
}

TEST_F(DrakeGameTest, ATargetThatLeftBeforeResolveDoesNotFizzleOrReprompt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *drake = enter(players[0], "Test Drake");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, bear), Response::RespOk);
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, table, {&move}, players[1]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no new target is asked for";
    EXPECT_FALSE(onTable(players[0], drake)) << "nothing was exchanged: the Drake is sacrificed";
    EXPECT_EQ(inGraveyard(players[0], "Test Drake"), 1);
}

TEST(ExchangeControlOneTarget, GildedDrakeIsSupported)
{
    const QStringList reasons = faceReasons(drake(QStringLiteral("TargetMin$ 0 | TargetMax$ 1 | CantFizzle$ True")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(ExchangeControlOneTarget, UpToOneTargetWithoutCantFizzleIsSupported)
{
    const QStringList reasons = faceReasons(drake(QStringLiteral("TargetMin$ 0 | TargetMax$ 1")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(ExchangeControlOneTarget, CantFizzleOtherThanTrueStaysManual)
{
    const QStringList reasons = faceReasons(drake(QStringLiteral("TargetMin$ 0 | TargetMax$ 1 | CantFizzle$ False")));
    EXPECT_TRUE(reasons.join(QLatin1Char(',')).contains(QStringLiteral("ExchangeControl.CantFizzle")));
}

TEST(ExchangeControlOneTarget, MoreThanOneTargetWithDefinedStaysManual)
{
    const QStringList reasons = faceReasons(drake(QStringLiteral("TargetMin$ 0 | TargetMax$ 2")));
    EXPECT_TRUE(reasons.join(QLatin1Char(',')).contains(QStringLiteral("shape:exchangeTargetCount")));
}
