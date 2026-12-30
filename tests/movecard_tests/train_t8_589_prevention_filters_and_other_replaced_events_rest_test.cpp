/** @file train_t8_589_prevention_filters_and_other_replaced_events_test.cpp
 *  @brief An Animate that grants "doesn't untap during your untap step while it has a <type> counter" (Glyph of
 *  Delusion, Mindbender Spores): parse and untap-step behaviour. Made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
    {"glyph", "Name:Test Glyph\nManaCost:U\nTypes:Instant\n"
              "A:SP$ Animate | ValidTgts$ Creature | Replacements$ Held | Triggers$ Up | Duration$ Permanent\n"
              "SVar:Held:Event$ Untap | ValidCard$ Card.Self+counters_GE1_GLYPH | ValidStepTurnToController$ You | "
              "Layer$ CantHappen | Description$ Held.\n"
              "SVar:Up:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ Lose | "
              "TriggerDescription$ Lose a glyph.\n"
              "SVar:Lose:DB$ RemoveCounter | CounterType$ GLYPH | CounterNum$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 2 == 0 ? "Test Bear" : "Test Glyph", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8589RestTest : public ::testing::Test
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
};

Response::ResponseCode targetCard(Server_Card *spell, Server_Card *target)
{
    Command_CreateArrow cmd;
    Server_Player *owner = qobject_cast<Server_Player *>(spell->getZone()->getPlayer());
    cmd.set_start_player_id(owner->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(ZoneNames::TABLE);
    cmd.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return owner->cmdCreateArrow(cmd, rc, ges);
}
} // namespace

TEST(T8589RestParse, AnAnimateGrantingAnUntapHoldWithAnUpkeepTriggerIsSupported)
{
    const QString text = QString::fromLatin1(kScripts[0][1]);
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8589RestParse, AnUntapLineWithAnOtherShapeStaysManual)
{
    QString text = QString::fromLatin1(kScripts[0][1]);
    text.replace(QStringLiteral("counters_GE1_GLYPH"), QStringLiteral("counters_GE2_GLYPH"));
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}

TEST_F(T8589RestTest, TheGrantedHoldKeepsTheCreatureTappedWhileItHasTheCounterOnly)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *glyph = put(players[0], "Test Glyph", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(glyph, nullptr);
    ASSERT_EQ(targetCard(glyph, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], glyph, ges), Response::RespOk);
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("GLYPH"), 2));
    bear->setTapped(true);
    game->setActivePlayer(1);
    EXPECT_TRUE(bear->getDoesntUntap());
    game->setActivePhase(1);

    // Without the counter the creature untaps as normal.
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("GLYPH"), 0));
    bear->setTapped(true);
    game->setActivePlayer(0);
    game->setActivePlayer(1);
    EXPECT_FALSE(bear->getDoesntUntap());
}

TEST_F(T8589RestTest, TheHoldBelongsToTheCreatureNotToItsNeighbours)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *other = put(players[1], "Test Bear");
    Server_Card *glyph = put(players[0], "Test Glyph", ZoneNames::STACK);
    ASSERT_EQ(targetCard(glyph, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], glyph, ges), Response::RespOk);
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("GLYPH"), 1));
    ASSERT_TRUE(other->setCounterByType(QStringLiteral("GLYPH"), 1));
    bear->setTapped(true);
    other->setTapped(true);
    game->setActivePlayer(1);
    EXPECT_TRUE(bear->getDoesntUntap());
    EXPECT_FALSE(other->getDoesntUntap());
}
