/** @file t6_repl_dmg_redirect_test.cpp
 *  @brief t6-repl-dmg-redirect: a DamageDone redirect sends the damage to the permanent an aura is attached to,
 *         and a permanent's own redirect gated by `IsPresent$` applies only while the gate holds.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // Pariah: damage to the Aura's controller is dealt to the creature it enchants instead.
    {"pariah",
     "Name:Test Pariah\nManaCost:2 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgEnchanted | "
     "DamageTarget$ Enchanted | Description$ All damage that would be dealt to you is dealt to enchanted creature "
     "instead.\n"
     "SVar:DmgEnchanted:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Enchanted | VarType$ Card\n"},
    // Martyrs of Korlis: as long as this is untapped, damage to you is dealt to it instead.
    {"martyr",
     "Name:Test Martyr\nManaCost:2 W\nTypes:Creature Human\nPT:1/4\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgMe | "
     "IsPresent$ Card.Self+untapped | DamageTarget$ Self | Description$ As long as CARDNAME is untapped, all damage "
     "that would be dealt to you is dealt to CARDNAME instead.\n"
     "SVar:DmgMe:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0 ? "Test Bear" : i % 3 == 1 ? "Test Bolt" : "Test Martyr", "main");
    }
    deck.addCard("Test Pariah", "main");
    return deck.writeToString_Native().toStdString();
}

class DamageRedirectTest : public ::testing::Test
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

    void startGame()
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

    static Response::ResponseCode arrowTo(const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        Server_Player *owner = qobject_cast<Server_Player *>(spell->getZone()->getPlayer());
        cmd.set_start_player_id(owner->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(ZoneNames::TABLE);
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return owner->cmdCreateArrow(cmd, rc, ges);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

// Pariah: the bolt aimed at the Aura's controller damages the enchanted creature instead.
TEST_F(DamageRedirectTest, DamageToYouGoesToTheEnchantedCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *pariah = put(players[0], "Test Pariah");
    ASSERT_TRUE(bear && pariah);
    pariah->setParentCard(bear);
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_TRUE(bolt);
    ASSERT_EQ(arrowTo(bolt, players[0]), Response::RespOk);
    GameEventStorage dealt;
    ASSERT_EQ(resolve(players[1], bolt, dealt), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(bear->getDamage(), 3);
}

// Martyrs of Korlis: the untapped creature takes the damage; tapped, the gate fails and you take it.
TEST_F(DamageRedirectTest, UntappedGateRedirectsOnlyWhileUntapped)
{
    startGame();
    Server_Card *martyr = put(players[0], "Test Martyr");
    ASSERT_TRUE(martyr);
    {
        Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
        ASSERT_TRUE(bolt);
        ASSERT_EQ(arrowTo(bolt, players[0]), Response::RespOk);
        GameEventStorage dealt;
        ASSERT_EQ(resolve(players[1], bolt, dealt), Response::RespOk);
        EXPECT_EQ(life(players[0]), 40);
        EXPECT_EQ(martyr->getDamage(), 3);
    }
    martyr->setTapped(true);
    {
        GameEventStorage undone;
        ASSERT_EQ(undoResolve(players[1], undone), Response::RespOk);
        Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
        ASSERT_TRUE(bolt);
        ASSERT_EQ(arrowTo(bolt, players[0]), Response::RespOk);
        GameEventStorage dealt;
        ASSERT_EQ(resolve(players[1], bolt, dealt), Response::RespOk);
        EXPECT_EQ(life(players[0]), 37);
        EXPECT_EQ(martyr->getDamage(), 0);
    }
}

} // namespace
