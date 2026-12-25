/** @file copy_controller_test.cpp
 *  @brief CopyPermanent `Controller$` (COPY-CONTROLLER): the token copies are created by, and under the control of,
 *         another player. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
    {"sovereign",
     "Name:Test Sovereign\nManaCost:2 G\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+!token | TriggerZones$ "
     "Battlefield | Execute$ TrigCopy | TriggerDescription$ Copy it.\n"
     "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredCardLKICopy | Controller$ TriggeredCardController\n"},
    {"gift", "Name:Test Gift\nManaCost:2 G\nTypes:Enchantment\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+!token | "
             "TriggerZones$ Battlefield | Execute$ TrigCopy | TriggerDescription$ Copy it.\n"
             "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredCardLKICopy | Controller$ Opponent\n"},
    {"envoy", "Name:Test Envoy\nManaCost:3\nTypes:Creature Spirit\nPT:1/1\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self+!token | "
              "Execute$ TrigCopy | TriggerDescription$ Copy it.\n"
              "SVar:TrigCopy:DB$ CopyPermanent | ValidTgts$ Opponent | Defined$ Self | Controller$ TargetedPlayer\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Parnesse, the Subtle Brush: "up to one target opponent may copy that spell"
    {"brush",
     "Name:Test Brush\nManaCost:2\nTypes:Enchantment\n"
     "T:Mode$ SpellCast | ValidCard$ Instant | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigTarget | TriggerDescription$ An opponent may copy it.\n"
     "SVar:TrigTarget:DB$ TargetOnly | ValidTgts$ Opponent | TargetMin$ 0 | TargetMax$ 1 | SubAbility$ DBCopy\n"
     "SVar:DBCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Controller$ Targeted | Optional$ "
     "True\n"},
    {"tonic", "Name:Test Tonic\nManaCost:G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Sovereign", "Test Gift", "Test Envoy", "Test Bear", "Test Brush", "Test Tonic"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopyTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p zone.
    Server_Card *put(Server_Player *player, const QString &name, const char *zone)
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
                Server_Card *moved = to->getCards().last();
                game->offerTriggers(ges);
                return moved;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    void send(Server_Player *player, Server_Card *card, const char *zone)
    {
        Server_CardZone *from = card->getZone();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, from, {&move}, player->getZones().value(zone), 0, 0), Response::RespOk);
        game->offerTriggers(ges);
    }

    static Server_Card *onStack(Server_Player *player)
    {
        const auto cards = player->getZones().value(ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static void expectOneToken(Server_Player *player, const QString &name, const QString &pt)
    {
        int tokens = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getCopyOf() == name) {
                ++tokens;
                EXPECT_EQ(card->getPT(), pt);
            }
        }
        EXPECT_EQ(tokens, 1);
    }
};

TEST_F(CopyTest, SupportCheck)
{
    const auto supported = [](const char *line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, nullptr).isEmpty();
    };
    EXPECT_TRUE(supported("SP$ CopyPermanent | ValidTgts$ Creature | Controller$ You"));
    EXPECT_TRUE(supported("SP$ CopyPermanent | ValidTgts$ Creature | Controller$ Opponent"));
    EXPECT_TRUE(supported("AB$ CopyPermanent | Defined$ Self | ValidTgts$ Player | Controller$ Targeted"));
    EXPECT_FALSE(supported("SP$ CopyPermanent | ValidTgts$ Creature | Controller$ TargetedPlayer"));
    EXPECT_FALSE(supported("SP$ CopyPermanent | ValidTgts$ Creature | Controller$ TriggeredCardController"));
    EXPECT_FALSE(supported("SP$ CopyPermanent | ValidTgts$ Creature | Controller$ Remembered"));
    EXPECT_FALSE(supported("SP$ CopyPermanent | Populate$ True | Controller$ Opponent"));
    EXPECT_FALSE(supported("DB$ Clone | Choices$ Creature.Other | Controller$ You"));
    // A "may pay" trigger of the same shape.
    server.library.addScript("paid", "Name:Test Paid\nManaCost:2 G G\nTypes:Creature Dryad\nPT:4/4\n"
                                     "T:Mode$ ChangesZone | ValidCard$ Creature.!token+Other | Origin$ Any | "
                                     "Destination$ Battlefield | TriggerZones$ Battlefield | Execute$ TrigCopy | "
                                     "OptionalDecider$ You | TriggerDescription$ Copy it.\n"
                                     "SVar:TrigCopy:AB$ CopyPermanent | Cost$ 1 G | Defined$ TriggeredCardLKICopy | "
                                     "Controller$ TriggeredCardController\n");
    for (const char *name : {"Test Sovereign", "Test Gift", "Test Envoy", "Test Paid"}) {
        const auto found = server.library.find(name);
        ASSERT_TRUE(static_cast<bool>(found));
        const rules::FaceSupport support = rules::checkSupport(found.script->faces[found.face]);
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.reasons.isEmpty()) << ability.reasons.join(',').toStdString();
        }
        EXPECT_FALSE(support.vetoed) << name;
        EXPECT_TRUE(support.anythingAutomated(found.script->faces[found.face])) << name;
    }
}

/// #3270: no arrow on an "up to one target" trigger must not pass for "nobody is targeted".
TEST_F(CopyTest, ACopyForAnUpToOneTargetedPlayerIsNotSkippedWithoutAnArrow)
{
    startGame();
    put(players[0], "Test Brush", ZoneNames::TABLE);
    ASSERT_NE(put(players[0], "Test Tonic", ZoneNames::STACK), nullptr);
    Server_Card *trigger = onStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_TRUE(trigger->isOfferedTrigger());

    GameEventStorage refused;
    EXPECT_NE(resolve(players[0], trigger, refused), Response::RespOk);
    EXPECT_TRUE(refusalOf(refused).contains("draw an arrow")) << refusalOf(refused).toStdString();
    ASSERT_EQ(onStack(players[0]), trigger) << "nothing is skipped";

    ASSERT_EQ(arrow(players[0], trigger, players[1]), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], trigger, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the targeted opponent decides";
}

TEST_F(CopyTest, TheEnteringCreaturesControllerGetsTheTokenAndUndoRemovesIt)
{
    startGame();
    put(players[0], "Test Sovereign", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *trigger = onStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    expectOneToken(players[1], "Test Bear", "2/2");
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CopyTest, AnOpponentGetsTheToken)
{
    startGame();
    put(players[0], "Test Gift", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *trigger = onStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    expectOneToken(players[1], "Test Bear", "2/2");
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CopyTest, TheTargetedPlayerGetsACopyOfTheSource)
{
    startGame();
    put(players[0], "Test Envoy", ZoneNames::TABLE);
    Server_Card *trigger = onStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    expectOneToken(players[1], "Test Envoy", "1/1");
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Envoy"), 1);
}

} // namespace
