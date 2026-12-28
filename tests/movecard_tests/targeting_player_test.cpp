/** @file targeting_player_test.cpp
 *  @brief S1a2: TargetingPlayer$ chooses the target, player-target GainControl (33 cards): S1a2: TargetingPlayer$
 * chooses the target, player-target GainControl (33 cards) Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
    {"sear", "Name:Test Sear\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | "
             "TargetingPlayer$ Player.Opponent | TargetingPlayerControls$ True\n"},
    {"mixed", "Name:Test Mixed\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | "
              "TargetingPlayer$ Player.Opponent | SubAbility$ Hit\nSVar:Hit:DB$ Destroy | ValidTgts$ Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Sear", "main");
    deck.addCard("Test Mixed", "main");
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TargetingPlayerTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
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
};

// Answers the pending prompt as @p player with the option whose key or cardId matches.
#define PICK_FOR(player, expr)                                                                                         \
    do {                                                                                                               \
        const auto *pending = game->getPendingResolve();                                                               \
        ASSERT_NE(pending, nullptr);                                                                                   \
        int idx = -1;                                                                                                  \
        for (int o = 0; o < pending->spec.options.size(); ++o) {                                                       \
            const auto &option = pending->spec.options[o];                                                             \
            if (expr) {                                                                                                \
                idx = o;                                                                                               \
            }                                                                                                          \
        }                                                                                                              \
        ASSERT_GE(idx, 0);                                                                                             \
        Command_PromptResponse cmd;                                                                                    \
        cmd.set_prompt_id(pending->promptId);                                                                          \
        cmd.add_option(unsigned(idx));                                                                                 \
        ResponseContainer rc(0);                                                                                       \
        GameEventStorage answered;                                                                                     \
        ASSERT_EQ((player)->cmdPromptResponse(cmd, rc, answered), Response::RespOk);                                   \
    } while (false)

TEST_F(TargetingPlayerTest, TheChosenOpponentPicksAmongWhatTheyControl)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs1 = put(players[1], "Test Bear");
    Server_Card *theirs2 = put(players[1], "Test Bear");
    Server_Card *other = put(players[2], "Test Bear");
    Server_Card *spell = put(players[0], "Test Sear", ZoneNames::STACK);
    ASSERT_TRUE(mine && theirs1 && theirs2 && other && spell);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    // two opponents could pick: the caster says which one
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    PICK_FOR(players[0], option.key == QString::number(players[1]->getPlayerId()));
    // then that opponent is asked, and sees only the creatures they control
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    for (const auto &option : game->getPendingResolve()->spec.options) {
        EXPECT_EQ(option.playerId, players[1]->getPlayerId());
    }
    PICK_FOR(players[1], option.cardId == theirs2->getId());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(theirs2->getId()), nullptr);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(theirs1->getId()), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(mine->getId()), nullptr);
    EXPECT_NE(zone(players[2], ZoneNames::TABLE)->getCard(other->getId()), nullptr);
    // the whole resolve undoes as one unit
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(theirs2->getId()), nullptr);
}

TEST_F(TargetingPlayerTest, ChooserWithNothingToPickFollowsNoLegalTarget)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *other = put(players[2], "Test Bear");
    Server_Card *spell = put(players[0], "Test Sear", ZoneNames::STACK);
    ASSERT_TRUE(mine && other && spell);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    PICK_FOR(players[0], option.key == QString::number(players[1]->getPlayerId())); // controls no creature
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(mine->getId()), nullptr);
    EXPECT_NE(zone(players[2], ZoneNames::TABLE)->getCard(other->getId()), nullptr);
}

TEST_F(TargetingPlayerTest, TargetsThePickerAndTheCasterChooseTogetherStayManual)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Mixed", ZoneNames::STACK);
    ASSERT_TRUE(theirs && spell);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(noticeText(ges).isEmpty());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(theirs->getId()), nullptr);
}

TEST_F(TargetingPlayerTest, AutomationOffLeavesTheSpellAlone)
{
    startGame(false, false);
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Sear", ZoneNames::STACK);
    ASSERT_TRUE(theirs && spell);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(theirs->getId()), nullptr);
}

} // namespace
