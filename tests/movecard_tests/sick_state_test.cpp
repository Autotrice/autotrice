/** @file sick_state_test.cpp
 *  @brief Summoning-sickness state (rule 302.6) and haste reported per card, cleared at the controller's
 *         turn start, set on arrival and control change. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>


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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"gain", "Name:Test Gain\nManaCost:1\nTypes:Instant\nA:SP$ GainLife | Cost$ 1 | LifeAmount$ 3\n"},
    {"haster", "Name:Test Haster\nManaCost:1\nTypes:Creature Elemental\nPT:1/1\nK:Haste\n"},
    {"crossroads", "Name:Test Crossroads\nManaCost:G\nTypes:World Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature | AddKeyword$ Haste | Description$ All creatures have haste.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Haster", "Test Relic", "Test Gain", "Test Gain", "Test Crossroads"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SickStateTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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

    void startGame(bool automate = true)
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

    /// Moves the first card called @p name from @p fromZone to @p toZone outside any command; returns the moved card.
    Server_Card *move(Server_Player *player, const QString &name, const char *fromZone, const char *toZone)
    {
        const QList<Server_Card *> cards = zone(player, fromZone)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            Server_Card *card = cards[index];
            if (card->getName() == name) {
                const QList<Server_Card *> before = zone(player, toZone)->getCards();
                CardToMove cm;
                cm.set_card_id(QString(fromZone) == ZoneNames::DECK ? index : card->getId()); // a library is addressed by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, fromZone), {&cm}, zone(player, toZone), 0, 0),
                          Response::RespOk);
                for (Server_Card *c : zone(player, toZone)->getCards()) {
                    if (!before.contains(c)) {
                        return c;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << fromZone;
        return nullptr;
    }

    void gainLife(Server_Player *player, int delta)
    {
        Command_IncCounter cmd;
        cmd.set_counter_id(Server_Player::LIFE_COUNTER_ID);
        cmd.set_delta(delta);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdIncCounter(cmd, rc, ges), Response::RespOk);
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }
};

ServerInfo_Card infoOf(Server_Card *card)
{
    ServerInfo_Card info;
    card->getInfo(&info);
    return info;
}
} // namespace

TEST_F(SickStateTest, ArrivalOnTheBattlefieldIsSickAndOtherZonesAreNot)
{
    startGame();
    Server_Card *bear = move(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    EXPECT_FALSE(infoOf(bear).summoning_sick());
    bear = move(players[0], "Test Bear", ZoneNames::HAND, ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(bear->getSummoningSick());
    EXPECT_TRUE(infoOf(bear).summoning_sick());
    bear = move(players[0], "Test Bear", ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    EXPECT_FALSE(bear->getSummoningSick());
    EXPECT_FALSE(infoOf(bear).summoning_sick());
}

TEST_F(SickStateTest, ClearedAtTheControllersTurnStartNotTheOpponents)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *mine = players[active];
    Server_Player *other = players[1 - active];
    Server_Card *mineBear = move(mine, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *otherBear = move(other, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(mineBear && otherBear);
    EXPECT_TRUE(mineBear->getSummoningSick());
    EXPECT_TRUE(otherBear->getSummoningSick());
    ASSERT_EQ(nextTurn(mine), Response::RespOk); // the other player's turn begins
    EXPECT_TRUE(mineBear->getSummoningSick());   // still sick: not yet back in its controller's turn
    EXPECT_FALSE(otherBear->getSummoningSick());
    ASSERT_EQ(nextTurn(other), Response::RespOk);
    EXPECT_FALSE(mineBear->getSummoningSick());
    EXPECT_FALSE(infoOf(mineBear).summoning_sick());
}

TEST_F(SickStateTest, RepositioningOnTheBattlefieldKeepsItCleared)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Card *bear = move(players[active], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(nextTurn(players[active]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[1 - active]), Response::RespOk);
    ASSERT_FALSE(bear->getSummoningSick());
    CardToMove cm;
    cm.set_card_id(bear->getId());
    GameEventStorage ges;
    Server_CardZone *table = zone(players[active], ZoneNames::TABLE);
    ASSERT_EQ(players[active]->moveCard(ges, table, {&cm}, table, 5, 0), Response::RespOk);
    EXPECT_FALSE(bear->getSummoningSick());
}

TEST_F(SickStateTest, ControlChangeMakesItSickUnderTheNewController)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *mine = players[active];
    Server_Player *other = players[1 - active];
    Server_Card *bear = move(mine, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(nextTurn(mine), Response::RespOk);
    ASSERT_EQ(nextTurn(other), Response::RespOk);
    ASSERT_FALSE(bear->getSummoningSick());
    CardToMove cm;
    cm.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(mine->moveCard(ges, zone(mine, ZoneNames::TABLE), {&cm}, zone(other, ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    ASSERT_EQ(zone(other, ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(zone(other, ZoneNames::TABLE)->getCards().first()->getSummoningSick());
}

TEST_F(SickStateTest, ReportedEvenWhenAutomationIsOff)
{
    startGame(false);
    Server_Card *bear = move(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(infoOf(bear).summoning_sick());
}

TEST_F(SickStateTest, HasteIsReportedFromTheScriptAndIgnoredForSickness)
{
    startGame();
    Server_Card *haster = move(players[0], "Test Haster", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *bear = move(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(haster && bear);
    EXPECT_TRUE(infoOf(haster).has_haste());
    EXPECT_TRUE(infoOf(haster).summoning_sick()); // haste is reported separately; the sickness flag ignores it
    EXPECT_FALSE(infoOf(bear).has_haste());
}

TEST_F(SickStateTest, StaticHasteIsRecomputedLiveWhileTheSickFlagStays)
{
    startGame();
    Server_Card *bear = move(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_FALSE(bear->getHasteReported());
    EXPECT_FALSE(infoOf(bear).has_haste());
    // The enabler arrives (on the other player's side: "all creatures"): the sick creature now has haste.
    Server_Card *roads = move(players[1], "Test Crossroads", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(roads, nullptr);
    game->recomputeStatics(ges);
    EXPECT_TRUE(bear->getHasteReported());
    EXPECT_TRUE(infoOf(bear).has_haste());
    EXPECT_TRUE(bear->getSummoningSick());
    EXPECT_TRUE(infoOf(bear).summoning_sick()); // the real state stays; the client combines the two
    // It leaves: sick without haste again.
    ASSERT_NE(move(players[1], "Test Crossroads", ZoneNames::TABLE, ZoneNames::GRAVE), nullptr);
    game->recomputeStatics(ges);
    EXPECT_FALSE(bear->getHasteReported());
    EXPECT_FALSE(infoOf(bear).has_haste());
    EXPECT_TRUE(bear->getSummoningSick());
}

TEST_F(SickStateTest, UntilEndOfTurnHasteIsReportedAndExpires)
{
    startGame();
    Server_Card *bear = move(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    EndOfTurnBuff buff;
    buff.targetPlayerId = players[0]->getPlayerId();
    buff.targetCardId = bear->getId();
    buff.addKeywords = {QStringLiteral("Haste")};
    game->addEotBuffs({buff});
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_TRUE(bear->getHasteReported());
    EXPECT_TRUE(infoOf(bear).has_haste());
    ASSERT_EQ(nextTurn(players[game->getActivePlayer()]), Response::RespOk); // the buffs end with the turn
    EXPECT_FALSE(bear->getHasteReported());
    EXPECT_FALSE(infoOf(bear).has_haste());
}

TEST_F(SickStateTest, PrintedHasteAndAZoneChangeStartFromAFreshReport)
{
    startGame();
    Server_Card *haster = move(players[0], "Test Haster", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(haster, nullptr);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_TRUE(haster->getHasteReported());
    haster = move(players[0], "Test Haster", ZoneNames::TABLE, ZoneNames::HAND);
    ASSERT_NE(haster, nullptr);
    EXPECT_FALSE(haster->getHasteReported()); // cleared on the zone change
}
