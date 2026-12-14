/** @file expr_count_2_test.cpp
 *  @brief EXPR-COUNT-2: X/X tokens (`TokenPower$`/`TokenToughness$`, Abzan Monument) and `NumAtt$ Double`
 *         (Bulk Up), with undo and automation off.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <QFile>
#include <QProcessEnvironment>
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
// Real Forge lines (Abzan Monument's ETB search trigger left out: it plays no part here).
const char *kScripts[][2] = {
    {"abzan", "Name:Abzan Monument\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Token | Cost$ 1 W B G T Sac<1/CARDNAME> | TokenPower$ X | TokenToughness$ X | TokenScript$ w_x_x_spirit | "
              "TokenOwner$ You | SorcerySpeed$ True | SpellDescription$ Create an X/X white Spirit creature token, where X is the "
              "greatest toughness among creatures you control. Activate only as a sorcery.\n"
              "SVar:X:Count$Valid Creature.YouCtrl$GreatestCardToughness\n"},
    {"bulk", "Name:Bulk Up\nManaCost:1 R\nTypes:Instant\n"
             "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ Double | StackDescription$ REP target creature_{c:Targeted} | "
             "SpellDescription$ Double target creature's power until end of turn.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wall", "Name:Test Wall\nManaCost:2 W\nTypes:Creature Wall\nPT:0/5\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:3/4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Abzan Monument", "Bulk Up", "Test Bear", "Test Wall", "Test Golem"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ExprCount2Test : public ::testing::Test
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
        server.library.addTokenScript("w_x_x_spirit", "Name:Spirit Token\nManaCost:no cost\nTypes:Creature Spirit\nPT:*/*\nColors:white\n");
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

    bool automate = true;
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
                          .automateCardEffects = automate};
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

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static QList<Server_Card *> spirits(Server_Player *player)
    {
        QList<Server_Card *> out;
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getTokenScript() == QLatin1String("w_x_x_spirit")) {
                out.append(card);
            }
        }
        return out;
    }

    int powerBonusOn(const Server_Card *card) const
    {
        int sum = 0;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            sum += buff.targetCardId == card->getId() ? buff.addPower : 0;
        }
        return sum;
    }

    /// Abzan Monument on the table with the given creatures, its ability on the stack, resolved.
    Response::ResponseCode monument(const QStringList &creatures)
    {
        for (const QString &name : creatures) {
            put(players[0], name, ZoneNames::TABLE);
        }
        Server_Card *artifact = put(players[0], QStringLiteral("Abzan Monument"), ZoneNames::TABLE);
        if (activate(players[0], artifact, 0) != Response::RespOk) {
            return Response::RespContextError;
        }
        Server_Card *token = stackTop(players[0]);
        return token ? resolve(players[0], token) : Response::RespContextError;
    }
};

} // namespace

TEST_F(ExprCount2Test, AbzanMonumentMakesAnXXSpiritFromTheGreatestToughness)
{
    startGame();
    ASSERT_EQ(monument({QStringLiteral("Test Bear"), QStringLiteral("Test Wall")}), Response::RespOk);
    const QList<Server_Card *> made = spirits(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made[0]->getPT(), QStringLiteral("5/5")); // the wall's toughness, not the bear's
}

TEST_F(ExprCount2Test, AbzanMonumentWithNoCreaturesMakesAZeroZeroSpirit)
{
    startGame();
    ASSERT_EQ(monument({}), Response::RespOk);
    const QList<Server_Card *> made = spirits(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made[0]->getPT(), QStringLiteral("0/0"));
}

TEST_F(ExprCount2Test, UndoRemovesTheXXSpirit)
{
    startGame();
    ASSERT_EQ(monument({QStringLiteral("Test Golem")}), Response::RespOk);
    ASSERT_EQ(spirits(players[0]).size(), 1);
    EXPECT_EQ(spirits(players[0])[0]->getPT(), QStringLiteral("4/4"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(spirits(players[0]).isEmpty());
}

TEST_F(ExprCount2Test, BulkUpDoublesTheTargetsPower)
{
    startGame();
    Server_Card *golem = put(players[0], QStringLiteral("Test Golem"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Bulk Up"), ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(powerBonusOn(golem), 3); // 3 power doubled: +3/+0
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(powerBonusOn(golem), 0);
}

TEST_F(ExprCount2Test, BulkUpOnAZeroPowerCreatureGivesNothing)
{
    startGame();
    Server_Card *wall = put(players[0], QStringLiteral("Test Wall"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Bulk Up"), ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, wall), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(powerBonusOn(wall), 0);
}

TEST_F(ExprCount2Test, AutomationOffLeavesBothManual)
{
    automate = false;
    startGame();
    Server_Card *golem = put(players[0], QStringLiteral("Test Golem"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Bulk Up"), ZoneNames::STACK);
    arrow(players[0], spell, golem);
    resolve(players[0], spell);
    EXPECT_EQ(powerBonusOn(golem), 0);
    monument({});
    EXPECT_TRUE(spirits(players[0]).isEmpty());
}
