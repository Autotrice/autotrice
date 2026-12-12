/** @file copy_types_test.cpp
 *  @brief CopyPermanent SetCreatureTypes$ / RemoveCardTypes$ / RemoveSubTypes$ / comma SetColor$: the token copy has the
 *         changed types and colours, the original keeps its own, undo takes the token back. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"frogify", "Name:Test Frogify\nManaCost:1 G\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
                "SetCreatureTypes$ Frog | SetColor$ Black,Green\n"},
    {"artify", "Name:Test Artify\nManaCost:1 G\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
               "AddTypes$ Artifact | RemoveCardTypes$ True\n"},
    {"strip", "Name:Test Strip\nManaCost:1 G\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
              "RemoveSubTypes$ True\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Legendary Artifact Creature Golem\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Frogify", "Test Artify", "Test Strip"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Golem", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopyTypesTest : public ::testing::Test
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
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    QStringList colorsOf(const Server_Card *card) const
    {
        return serverrules::factsOf(server.library, card, true).colors;
    }

    QStringList typesOf(const Server_Card *card) const
    {
        return serverrules::factsOf(server.library, card, true).types;
    }

    /// Casts @p spellName at a Golem and returns the new token copy.
    Server_Card *copyWith(const QString &spellName)
    {
        startGame();
        Server_Card *golem = put(players[0], "Test Golem", ZoneNames::TABLE);
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], spell, golem), Response::RespOk);
        GameEventStorage ges;
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
        const QList<Server_Card *> table = players[0]->getZones().value(ZoneNames::TABLE)->getCards();
        EXPECT_EQ(table.size(), 2);
        return table.size() == 2 ? table.at(1) : nullptr;
    }
};

TEST_F(CopyTypesTest, SetCreatureTypesReplacesCreatureSubtypesOnly)
{
    Server_Card *token = copyWith("Test Frogify");
    ASSERT_NE(token, nullptr);
    const QStringList types = typesOf(token);
    EXPECT_TRUE(types.contains("Frog"));
    EXPECT_FALSE(types.contains("Golem"));
    EXPECT_TRUE(types.contains("Artifact"));
    EXPECT_TRUE(types.contains("Creature"));
    EXPECT_TRUE(types.contains("Legendary"));
    const QStringList colors = colorsOf(token);
    EXPECT_TRUE(colors.contains("Black") && colors.contains("Green"));
    EXPECT_TRUE(typesOf(players[0]->getZones().value(ZoneNames::TABLE)->getCards().at(0)).contains("Golem"));

    Command_UndoResolve undo;
    ResponseContainer rc2(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges2), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(CopyTypesTest, RemoveCardTypesDropsCardTypesAndTheirSubtypes)
{
    Server_Card *token = copyWith("Test Artify");
    ASSERT_NE(token, nullptr);
    const QStringList types = typesOf(token);
    EXPECT_TRUE(types.contains("Artifact"));
    EXPECT_FALSE(types.contains("Creature"));
    EXPECT_FALSE(types.contains("Golem")); // CR 205.1b: no Creature, so no creature subtype
    EXPECT_TRUE(types.contains("Legendary")); // a supertype is not a card type
}

TEST_F(CopyTypesTest, RemoveSubTypesKeepsCardTypes)
{
    Server_Card *token = copyWith("Test Strip");
    ASSERT_NE(token, nullptr);
    const QStringList types = typesOf(token);
    EXPECT_FALSE(types.contains("Golem"));
    EXPECT_TRUE(types.contains("Artifact"));
    EXPECT_TRUE(types.contains("Creature"));
}

} // namespace
