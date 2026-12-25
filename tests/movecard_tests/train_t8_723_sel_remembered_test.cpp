/** @file train_t8_723_sel_remembered_test.cpp
 *  @brief t8-723: Unforge's `DB$ PumpAll | ValidCards$ Creature.EquippedByTargeted | RememberPumped$ True` chain: the
 *         targeted Equipment's host takes 2 damage, an unattached Equipment does not, and undo restores both.
 *  @ingroup Tests
 */

#include "game/effect_duration.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server library refers to the global RNG; a standalone test defines its own (the grouped suite shares one).
RNG_Abstract *rng = nullptr;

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
    {"unforge", "Name:Test Unforge\nManaCost:2 R\nTypes:Instant\n"
                "A:SP$ Pump | ValidTgts$ Equipment | IsCurse$ True | SubAbility$ DBRem | SpellDescription$ x\n"
                "SVar:DBRem:DB$ PumpAll | ValidCards$ Creature.EquippedByTargeted | RememberPumped$ True | "
                "SubAbility$ DBDestroy\n"
                "SVar:DBDestroy:DB$ Destroy | Defined$ Targeted | SubAbility$ DBDmg\n"
                "SVar:DBDmg:DB$ DealDamage | Defined$ Remembered | NumDmg$ 2 | ConditionDefined$ Remembered | "
                "ConditionPresent$ Creature | ConditionCompare$ EQ1 | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"grimoire", "Name:Test Grimoire\nManaCost:3\nTypes:Instant\n"
                 "A:SP$ PumpAll | ValidCards$ Creature.TopGraveyard2+YouCtrl | PumpZone$ Graveyard | NumAtt$ +3 | "
                 "Duration$ Perpetual | "
                 "SpellDescription$ x\n"},
    {"sword", "Name:Test Sword\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Unforge", "Test Sword", "Test Bear", "Test Grimoire"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Bear", "main"); // three Bears in all, for the graveyard depth test
    }
    return deck.writeToString_Native().toStdString();
}

class SelRememberedTest : public ::testing::Test
{
protected:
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode resolveAimed(Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[0]->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage g1;
        EXPECT_EQ(players[0]->cmdCreateArrow(arrow, rc, g1), Response::RespOk);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        GameEventStorage g2;
        const Response::ResponseCode response = players[0]->cmdResolveCard(cmd, rc, g2);
        g2.sendToGame(game);
        return response;
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

} // namespace

TEST_F(SelRememberedTest, UnforgeSupportsTheEquippedByTargetedChain)
{
    const auto lookup = server.library.find("Test Unforge");
    ASSERT_TRUE(lookup);
    const rules::FaceSupport s = rules::checkSupport(lookup.script->faces[lookup.face]);
    EXPECT_TRUE(s.abilities.value(0).supported) << s.vetoReasons.join(",").toStdString();
}

TEST_F(SelRememberedTest, UnforgeDamagesTheEquippedCreatureAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/4");
    Server_Card *sword = put(players[0], "Test Sword", ZoneNames::TABLE);
    sword->setParentCard(bear);
    Server_Card *spell = put(players[0], "Test Unforge", ZoneNames::STACK);
    ASSERT_EQ(resolveAimed(spell, sword), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 2);
    EXPECT_EQ(sword->getZone()->getName(), QString(ZoneNames::GRAVE));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(sword->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(SelRememberedTest, UnforgeOnAnUnattachedEquipmentDamagesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/4");
    Server_Card *sword = put(players[0], "Test Sword", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Unforge", ZoneNames::STACK);
    // No creature is equipped, so nothing is remembered and the damage step's condition can't be checked: the
    // resolve is refused for a manual resolution and nothing moves or takes damage.
    EXPECT_EQ(resolveAimed(spell, sword), Response::RespContextError);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(sword->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(SelRememberedTest, TopGraveyard2PumpAllReachesOnlyTheTopTwoGraveyardCards)
{
    startGame();
    Server_Card *deep = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *top = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().first(), top);
    Server_Card *spell = put(players[0], "Test Grimoire", ZoneNames::STACK);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    // The perpetual +3/+0 sits on the card object, so the buffs name which graveyard cards the pump reached.
    QList<Server_Card *> buffed;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        buffed.append(const_cast<Server_Card *>(static_cast<const Server_Card *>(buff.duration.card.data())));
    }
    EXPECT_TRUE(buffed.contains(top));
    EXPECT_TRUE(buffed.contains(second));
    EXPECT_FALSE(buffed.contains(deep));
}
