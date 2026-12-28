/** @file t8_771_trigger_always_event_test.cpp
 *  @brief T8-771: an Effect's `Mode$ Always | Static$ True` line that exiles the Effect once a remembered player has
 *         (no) counters of a kind, the line Miss Highwater writes.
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
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

// Miss Highwater's two SVars as Forge writes them, behind a sorcery whose Effect remembers the targeted player.
std::string contractScript()
{
    return "Name:Test Contract\nManaCost:B\nTypes:Sorcery\n"
           "A:SP$ Effect | ValidTgts$ Player | RememberObjects$ Targeted | Triggers$ ExileEffect | "
           "Duration$ Permanent\n"
           "SVar:ExileEffect:Mode$ Always | TriggerZones$ Battlefield | CheckDefinedPlayer$ "
           "Player.IsRemembered+counters_EQ0_Contract | Execute$ RemoveEffect | Static$ True\n"
           "SVar:RemoveEffect:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self\n";
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Contract", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList cardReasons(const std::string &text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromStdString(text));
    QStringList all;
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        all += support.vetoReasons;
        for (const auto &ability : support.abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("m/miss_highwater.txt").isEmpty())                                                                  \
    GTEST_SKIP() << "FORGE_CARDSFOLDER not set"

TEST(T8771Reading, MissHighwaterNoLongerRaisesAnAlwaysReason)
{
    NEED_SCRIPTS();
    const QStringList reasons = cardReasons(realScript("m/miss_highwater.txt").toStdString());
    EXPECT_TRUE(reasons.filter("trigger-param:Always").isEmpty()) << reasons.join(' ').toStdString();
}

// Temporal Aperture's lines end the Effect through a conditional ChangeZone and a library gate: still manual.
TEST(T8771Reading, TemporalApertureStaysManual)
{
    NEED_SCRIPTS();
    const QStringList reasons = cardReasons(realScript("t/temporal_aperture.txt").toStdString());
    EXPECT_TRUE(reasons.contains("trigger-param:Always.Static")) << reasons.join(' ').toStdString();
    EXPECT_TRUE(reasons.contains("zone:Library"));
}

TEST(T8771Reading, TheEndLineIsRead)
{
    const QStringList reasons = cardReasons(contractScript());
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

// A printed line has no remembered players, and an Effect that remembers a card has none either.
TEST(T8771Reading, WithoutRememberedPlayersTheGateIsRefused)
{
    const std::string printed = "Name:Test Printed\nManaCost:B\nTypes:Creature Imp\nPT:1/1\n"
                                "T:Mode$ Always | CheckDefinedPlayer$ Player.IsRemembered+counters_EQ0_Contract | "
                                "Execute$ TrigDraw\n"
                                "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n";
    EXPECT_TRUE(cardReasons(printed).contains("trigger-param:Always.CheckDefinedPlayer"));

    std::string cards = contractScript();
    const std::string from = "RememberObjects$ Targeted";
    cards.replace(cards.find(from), from.size(), "RememberObjects$ Self");
    EXPECT_FALSE(cardReasons(cards).isEmpty());
}

class AlwaysEndsEffectTest : public ::testing::Test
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
        server.library.addScript("contract", QString::fromStdString(contractScript()));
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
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

    static Server_Counter *contractOf(Server_Player *player)
    {
        for (Server_Counter *counter : player->getCounters()) {
            if (counter->getName().compare("contract", Qt::CaseInsensitive) == 0) {
                return counter;
            }
        }
        return nullptr;
    }

    /// A counter changed by hand, then the state checks the server runs after every command.
    Response::ResponseCode setCounter(Server_Player *player, const Server_Counter *counter, int value)
    {
        Command_SetCounter cmd;
        cmd.set_counter_id(counter->getId());
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        game->markCommandStart(); // the ending is this command's undo step, not the last resolve's
        const Response::ResponseCode code = player->cmdSetCounter(cmd, rc, ges);
        game->applyAdvisorySbas(ges);
        return code;
    }

    static Response::ResponseCode createContract(Server_Player *player, int count)
    {
        Command_CreateCounter cmd;
        cmd.set_counter_name("contract");
        cmd.set_radius(20);
        cmd.set_value(count);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateCounter(cmd, rc, ges);
    }

    /// Player B has a contract counter and player A casts the sorcery at them.
    void giveContract()
    {
        startGame();
        ASSERT_EQ(createContract(players[1], 1), Response::RespOk);
        ASSERT_NE(contractOf(players[1]), nullptr);
        Server_Card *spell = put(players[0], "Test Contract", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ASSERT_EQ(game->getEffectStatics().size(), 1);
    }
};

TEST_F(AlwaysEndsEffectTest, EffectStaysWhileTheRememberedPlayerHasTheCounter)
{
    ASSERT_NO_FATAL_FAILURE(giveContract());
    ASSERT_EQ(setCounter(players[1], contractOf(players[1]), 2), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

TEST_F(AlwaysEndsEffectTest, EffectEndsWhenTheCounterGoesAndUndoBringsItBack)
{
    ASSERT_NO_FATAL_FAILURE(giveContract());
    const int id = game->getEffectStatics().first().id;
    ASSERT_EQ(setCounter(players[1], contractOf(players[1]), 0), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());

    // The ending is an undo step of its own, then the spell is.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().id, id);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

// Only the remembered player is counted: the caster having no contract counter ends nothing.
TEST_F(AlwaysEndsEffectTest, AnotherPlayersCountersDoNotCount)
{
    ASSERT_NO_FATAL_FAILURE(giveContract());
    EXPECT_EQ(contractOf(players[0]), nullptr);
    ASSERT_EQ(setCounter(players[2], players[2]->getCounters().value(Server_Player::LIFE_COUNTER_ID), 39),
              Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

} // namespace
