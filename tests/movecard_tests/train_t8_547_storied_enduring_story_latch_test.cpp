// STORIED (Condition$ EnduringStory): three or more artifacts, legendaries and/or Sagas a player controls give them an
// enduring story for the rest of the game. The game latches it after each command, an undo puts it back, and a board
// that dropped below three keeps answering true. A game that never latched answers false; one that tracks no latch
// stays Unknown (manual). Made-up cards.

#include "game/effect_handler.h"
#include "game/effects/resolve_arms.h"
#include "game/game_config.h"
#include "game/game_state_snapshot.h"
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
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
    {"king", "Name:Test King\nManaCost:2\nTypes:Legendary Creature Dwarf\nPT:1/1\n"},
    {"story",
     "Name:Test Story\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 5 | Condition$ EnduringStory\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const auto &script : kScripts) {
            // The deck names the card, not the script key: "Name:..." is its first line.
            const QString text = QString::fromUtf8(script[1]);
            const QString name = text.mid(5, text.indexOf(QLatin1Char('\n')) - 5);
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class StoriedLatchTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                Server_Card *card = cards[i];
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return card; // not the last of the zone: an undone spell can be back on the stack
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p auraName from @p player's library onto the battlefield and attaches it to @p host.
    Server_Card *attach(Server_Player *player, const QString &auraName, Server_Card *host)
    {
        Server_Card *aura = put(player, auraName, ZoneNames::TABLE);
        EXPECT_NE(aura, nullptr);
        if (aura && host) {
            aura->setParentCard(host);
        }
        return aura;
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

    /// Puts @p name on @p caster's stack, points it at @p target and resolves it.
    Response::ResponseCode
    castAt(Server_Player *caster, const QString &name, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (!spell) {
            return Response::RespInvalidData;
        }
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }
};

int lifeOf(Server_Player *player)
{
    return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

TEST_F(StoriedLatchTest, TheLatchHoldsAfterTheBoardShrinksAndNeverSetMeansFalse)
{
    startGame();
    EXPECT_EQ(game->hasEnduringStory(0), std::optional<bool>(false)) << "a tracked game that never latched";
    Server_Card *rocks[3] = {put(players[0], "Test Rock", ZoneNames::TABLE),
                             put(players[0], "Test Rock", ZoneNames::TABLE),
                             put(players[0], "Test King", ZoneNames::TABLE)};
    GameEventStorage ges;
    // Every command ends with this check (the dispatcher runs it; these tests call the pieces themselves).
    game->applyAdvisorySbas(ges);
    ASSERT_EQ(castAt(players[0], "Test Story", players[0], ges), Response::RespOk);
    EXPECT_EQ(game->hasEnduringStory(0), std::optional<bool>(true));
    EXPECT_EQ(game->hasEnduringStory(1), std::optional<bool>(false));
    EXPECT_EQ(lifeOf(players[0]), 45) << "three on the board proves the story";

    // Two of them leave: the board is below three but the story stays.
    for (int i = 0; i < 2; ++i) {
        Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
        Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
        CardToMove move;
        move.set_card_id(rocks[i]->getId());
        GameEventStorage moveGes;
        ASSERT_EQ(players[0]->moveCard(moveGes, table, {&move}, grave, 0, 0), Response::RespOk);
    }
    GameEventStorage ges2;
    game->applyAdvisorySbas(ges2);
    const Response::ResponseCode second = castAt(players[0], "Test Story", players[0], ges2);
    ASSERT_EQ(second, Response::RespOk);
    EXPECT_EQ(refusalOf(ges2), QString());
    EXPECT_EQ(lifeOf(players[0]), 50) << "the condition still runs with only one on the board";

    // Another player with two permanents never had it: the condition is false, the spell does nothing.
    put(players[1], "Test Rock", ZoneNames::TABLE);
    GameEventStorage ges3;
    game->applyAdvisorySbas(ges3);
    ASSERT_EQ(castAt(players[1], "Test Story", players[1], ges3), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), 40) << "no enduring story: the gain is skipped";
}

TEST_F(StoriedLatchTest, AGameWithoutALatchStaysUnknown)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    // A restored older state carries no latch: the game does not claim false.
    gamestate::GameScalars scalars = gamestate::captureGameScalars(game);
    scalars.enduringStoryTracked = false;
    gamestate::restoreGameScalars(game, scalars);
    EXPECT_EQ(game->hasEnduringStory(0), std::nullopt);
}

TEST_F(StoriedLatchTest, ASkippedCheckMakesAMissingLatchUnknownButKeepsASetOne)
{
    startGame(false);
    put(players[0], "Test Rock", ZoneNames::TABLE);
    put(players[0], "Test Rock", ZoneNames::TABLE);
    put(players[0], "Test King", ZoneNames::TABLE);
    GameEventStorage ges;
    game->applyAdvisorySbas(ges); // automation is off: the check is skipped, nothing was learned
    EXPECT_EQ(game->hasEnduringStory(0), std::nullopt) << "not \"no\": the server did not look";
    EXPECT_EQ(game->hasEnduringStory(1), std::nullopt);
    gamestate::GameScalars scalars = gamestate::captureGameScalars(game);
    scalars.enduringStory.insert(2); // a latch seen earlier stays true
    gamestate::restoreGameScalars(game, scalars);
    EXPECT_EQ(game->hasEnduringStory(2), std::optional<bool>(true));
}

TEST_F(StoriedLatchTest, UndoPutsTheLatchBack)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    put(players[0], "Test Rock", ZoneNames::TABLE);
    put(players[0], "Test King", ZoneNames::TABLE);
    // The undo snapshot is the game scalars taken before the command; restoring them takes the latch back.
    const gamestate::GameScalars before = gamestate::captureGameScalars(game);
    GameEventStorage ges;
    game->applyAdvisorySbas(ges);
    ASSERT_EQ(game->hasEnduringStory(0), std::optional<bool>(true));
    EXPECT_FALSE(gamestate::captureGameScalars(game) == before) << "the latch is part of the snapshot";
    gamestate::restoreGameScalars(game, before);
    EXPECT_EQ(game->hasEnduringStory(0), std::optional<bool>(false));
}

} // namespace
