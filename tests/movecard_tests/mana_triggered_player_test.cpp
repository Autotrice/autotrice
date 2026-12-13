/** @file mana_triggered_player_test.cpp
 *  @brief MANA-TRIGGERED-PLAYER: `Mana | Defined$ TriggeredPlayer` is supported only where the trigger names a
 *         player, and the mana goes to that player. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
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

#include <QDir>
#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_event.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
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

class ReconnectServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    int getMaxGameInactivityTime() const override
    {
        return 120;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"vineyard", "Name:Test Vineyard\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                 "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigMana\n"
                 "SVar:TrigMana:DB$ Mana | Produced$ G | Amount$ 2 | Defined$ TriggeredPlayer\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Vineyard", "main");
    for (int i = 0; i < 29; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

rules::CardFace faceWith(const QString &trigger, const QString &mana)
{
    rules::CardFace f;
    f.triggers.append(rules::ScriptAbility::parse(trigger));
    f.svars.insert("TrigMana", mana);
    return f;
}

TEST(ManaTriggeredPlayerSupport, SupportedWithTheScope)
{
    const auto r = rules::checkSupport(faceWith("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ "
                                                "Battlefield | Execute$ TrigMana",
                                                "DB$ Mana | Produced$ G | Amount$ 2 | Defined$ TriggeredPlayer"))
                       .abilities[0];
    EXPECT_TRUE(r.supported) << qPrintable(r.reasons.join(","));
}

TEST(ManaTriggeredPlayerSupport, RefusedWithoutTheScope)
{
    // A trigger that does not name a player (a Phase-less mode), and no trigger at all.
    const auto noScope = rules::checkSupport(faceWith("Mode$ Taps | ValidCard$ Card.Self | Execute$ TrigMana",
                                                      "DB$ Mana | Produced$ G | Defined$ TriggeredPlayer"))
                             .abilities[0];
    EXPECT_FALSE(noScope.supported);
    EXPECT_TRUE(noScope.reasons.contains("defined:Mana.TriggeredPlayer")) << qPrintable(noScope.reasons.join(","));
    rules::CardFace spell;
    spell.abilities.append(rules::ScriptAbility::parse("SP$ Mana | Produced$ G | Defined$ TriggeredPlayer"));
    const auto r = rules::checkSupport(spell).abilities[0];
    EXPECT_FALSE(r.supported);
    EXPECT_TRUE(r.reasons.contains("defined:Mana.TriggeredPlayer"));
}

TEST(ManaTriggeredPlayerSupport, OtherTriggeredFormsStayRefused)
{
    const auto r = rules::checkSupport(faceWith("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ "
                                                "Battlefield | Execute$ TrigMana",
                                                "DB$ Mana | Produced$ G | Defined$ TriggeredCardController"))
                       .abilities[0];
    EXPECT_FALSE(r.supported);
}

/// The real scripts (read straight from FORGE_CARDSFOLDER; skipped when it is unset): the plain ones are supported,
/// the computed-amount ones only when their amount is computable, which is not this slice's business.
TEST(ManaTriggeredPlayerSupport, RealScripts)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to read real scripts";
    }
    const auto supported = [&](const QString &file) {
        QFile f(QDir(folder).filePath(file));
        EXPECT_TRUE(f.open(QIODevice::ReadOnly)) << file.toStdString();
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(f.readAll()));
        const rules::CardFace &face = script.faces.first();
        const rules::FaceSupport fs = rules::checkSupport(face);
        QStringList reasons;
        for (const auto &a : fs.abilities) {
            reasons += a.reasons;
        }
        return reasons;
    };
    for (const QString &file : {"e/eladamris_vineyard.txt", "m/magus_of_the_vineyard.txt", "h/hulking_raptor.txt",
                                "s/shizuko_caller_of_autumn.txt"}) {
        EXPECT_EQ(supported(file), QStringList{}) << file.toStdString();
    }
    for (const QString &file : {"b/blinkmoth_urn.txt", "b/belbe_corrupted_observer.txt",
                                "s/smoky_lounge_misty_salon.txt", "e/eladamri_lord_of_leaves_avatar.txt"}) {
        std::cout << file.toStdString() << ": " << supported(file).join(",").toStdString() << std::endl;
    }
}

class ManaTriggeredPlayerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ReconnectServer server;
    Server_Room *room = nullptr;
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
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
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
        game = new Server_Game(config, room);
        room->addGame(game);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Puts the vineyard on player 0's battlefield without a command (so it offers nothing).
    void putVineyard()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != QLatin1String("Test Vineyard")) {
                continue;
            }
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                           zone(players[0], ZoneNames::TABLE), 0, 0),
                      Response::RespOk);
            return;
        }
        ADD_FAILURE() << "no vineyard";
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return 0;
    }

    /// Begins the upkeep of the player whose turn it is after @p turns turn changes and resolves the offer.
    Response::ResponseCode upkeepAndResolve(int turns)
    {
        for (int i = 0; i < turns; ++i) {
            game->nextTurn();
        }
        const int before = static_cast<int>(offers(players[0]).size());
        game->setActivePhase(1);
        const QList<Server_Card *> now = offers(players[0]);
        EXPECT_EQ(now.size(), before + 1);
        if (now.size() != before + 1) {
            return Response::RespContextError;
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(now.last()->getId());
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }
};

TEST_F(ManaTriggeredPlayerTest, OwnUpkeepPaysTheController)
{
    startGame();
    putVineyard();
    ASSERT_EQ(upkeepAndResolve(2), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2);
    EXPECT_EQ(pool(players[1], "g"), 0);
}

TEST_F(ManaTriggeredPlayerTest, OpponentsUpkeepPaysTheOpponentAndUndoTakesItBack)
{
    startGame();
    putVineyard();
    ASSERT_EQ(upkeepAndResolve(1), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    EXPECT_EQ(pool(players[0], "g"), 0) << "the controller gets nothing";
    EXPECT_EQ(pool(players[1], "g"), 2) << "the player whose upkeep it is gets the mana";
    Command_UndoResolve undo;
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 0);
    EXPECT_EQ(pool(players[0], "g"), 0);
}

} // namespace
