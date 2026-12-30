/** @file t8_419_zone_filters_on_mass_effects_test.cpp
 *  @brief T8-419: PutCounterAll / RemoveCounterAll with `ValidZone$ Exile` act on suspended cards in exile, and
 *  undo takes the counters back as one unit.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"slow",
     "Name:Test Slow Time\nManaCost:2 W\nTypes:Instant\n"
     "A:SP$ PutCounterAll | ValidCards$ Card.suspended | CounterType$ TIME | CounterNum$ 2 | ValidZone$ Exile\n"},
    {"quick", "Name:Test Quicken Time\nManaCost:2 W\nTypes:Instant\n"
              "A:SP$ RemoveCounterAll | ValidCards$ Card.suspended | CounterType$ TIME | CounterNum$ 2 | "
              "ValidZone$ Exile\n"},
    {"badslow", "Name:Test Bad Slow\nManaCost:2 W\nTypes:Instant\n"
                "A:SP$ PutCounterAll | ValidCards$ Card | CounterType$ TIME | CounterNum$ 2 | ValidZone$ Graveyard\n"},
    {"badquick", "Name:Test Bad Quick\nManaCost:2 W\nTypes:Instant\n"
                 "A:SP$ RemoveCounterAll | ValidCards$ Card | CounterType$ TIME | CounterNum$ 2 | "
                 "ValidZone$ Graveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Slow Time", "Test Quicken Time"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The counters named @p type on @p card (0 when it has none).
int counterOf(const Server_Card *card, const QString &type)
{
    const QString wanted = Server_Card::normalizeCounterType(type);
    const QMap<int, QString> types = card->getCounterTypes();
    for (auto it = types.cbegin(); it != types.cend(); ++it) {
        if (it.value().compare(wanted, Qt::CaseInsensitive) == 0) {
            return card->getCounter(it.key());
        }
    }
    return 0;
}

class T8ZoneFiltersTest : public ::testing::Test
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

    /// Resolves @p onStack and answers its card pick, if one is asked, with the first option labelled @p label.
    Response::ResponseCode resolvePicking(Server_Player *caster, Server_Card *onStack, const QString &label)
    {
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(onStack->getId());
        ResponseContainer resolveRc(0);
        GameEventStorage resolved;
        const Response::ResponseCode code = caster->cmdResolveCard(resolveCmd, resolveRc, resolved);
        const PendingResolve *pending = game->getPendingResolve();
        if (code != Response::RespOk) {
            for (const auto *item : resolved.getGameEventList()) {
                if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                    std::cerr << "resolve refused: "
                              << item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason() << "\n";
                }
            }
        }
        if (code != Response::RespOk || !pending) {
            return code;
        }
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].label != label) {
                continue;
            }
            Command_PromptResponse cmd;
            cmd.set_prompt_id(pending->promptId);
            cmd.add_option(unsigned(i));
            ResponseContainer rc(0);
            GameEventStorage ges;
            const Response::ResponseCode answered = caster->cmdPromptResponse(cmd, rc, ges);
            EXPECT_EQ(answered, Response::RespOk) << "answer";
            return answered;
        }
        ADD_FAILURE() << "no option labelled " << label.toStdString();
        return Response::RespContextError;
    }
};

} // namespace

/// Puts a face-up card with @p time time counters into @p player's exile (how the server keeps a suspended card).
static Server_Card *suspendedCard(Server_Player *, Server_Card *card, int time)
{
    EXPECT_TRUE(card->setCounterByType(QStringLiteral("time"), time));
    return card;
}

TEST_F(T8ZoneFiltersTest, ZoneFilterIsReadOnlyForExile)
{
    for (const char *name : {"Test Slow Time", "Test Quicken Time"}) {
        const auto found = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(found) << name;
        for (const rules::AbilitySupport &ability : rules::checkSupport(found.script->faces[found.face]).abilities) {
            EXPECT_TRUE(ability.supported) << name << ": " << ability.reasons.join(',').toStdString();
        }
    }
    const char *bad[][2] = {{"Test Bad Slow", "param:PutCounterAll.ValidZone"},
                            {"Test Bad Quick", "param:RemoveCounterAll.ValidZone"}};
    for (const auto &entry : bad) {
        const auto found = server.library.find(QString::fromLatin1(entry[0]));
        ASSERT_TRUE(found) << entry[0];
        bool refused = false;
        for (const rules::AbilitySupport &ability : rules::checkSupport(found.script->faces[found.face]).abilities) {
            refused = refused || (!ability.supported && ability.reasons.contains(QString::fromLatin1(entry[1])));
        }
        EXPECT_TRUE(refused) << entry[0];
    }
}

TEST_F(T8ZoneFiltersTest, PutCounterAllReachesSuspendedCardsInExileAndUndoes)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *suspended = suspendedCard(p, put(p, QStringLiteral("Test Bear"), ZoneNames::EXILE), 3);
    Server_Card *plain = put(players[1], QStringLiteral("Test Bear"), ZoneNames::EXILE); // no time counter
    ASSERT_NE(plain, suspended);
    Server_Card *onField = put(p, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_EQ(resolve(p, put(p, QStringLiteral("Test Slow Time"), ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(counterOf(suspended, QStringLiteral("TIME")), 5);
    EXPECT_EQ(counterOf(plain, QStringLiteral("TIME")), 0);
    EXPECT_EQ(counterOf(onField, QStringLiteral("TIME")), 0);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(counterOf(suspended, QStringLiteral("TIME")), 3);
}

TEST_F(T8ZoneFiltersTest, RemoveCounterAllReachesSuspendedCardsInExileAndUndoes)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *other = players[1];
    Server_Card *suspended = suspendedCard(p, put(p, QStringLiteral("Test Bear"), ZoneNames::EXILE), 3);
    Server_Card *theirs = suspendedCard(other, put(other, QStringLiteral("Test Bear"), ZoneNames::EXILE), 1);
    ASSERT_EQ(resolve(p, put(p, QStringLiteral("Test Quicken Time"), ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(counterOf(suspended, QStringLiteral("TIME")), 1);
    EXPECT_EQ(counterOf(theirs, QStringLiteral("TIME")), 0);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(counterOf(suspended, QStringLiteral("TIME")), 3);
    EXPECT_EQ(counterOf(theirs, QStringLiteral("TIME")), 1);
}
