/** @file t8_172_key_changecontroller_param_across_1_effects_test.cpp
 *  @brief `GainControlVariant | AllValid$ | ChangeController$ Random` (Scrambleverse): the support check, a random
 *         player drawn per permanent, a draw of the current controller changing nothing, and undo as one unit.
 *         The per-player-choice values stay manual. Made-up cards.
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Answers each draw from a fixed list (the last value repeats), clamped into the asked range.
class ScriptedRng : public RNG_Abstract
{
public:
    QList<int> values;
    int next = 0;
    unsigned int rand(int min, int max) override
    {
        const int v = values.isEmpty() ? min : values.at(qMin(next, int(values.size()) - 1));
        ++next;
        return static_cast<unsigned int>(qBound(min, v, max));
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
    {"scramble", "Name:Test Scramble\nManaCost:1 U\nTypes:Sorcery\n"
                 "A:SP$ GainControlVariant | AllValid$ Permanent.nonLand | ChangeController$ Random\n"},
    {"bear", "Name:Test Bear\nManaCost:1 U\nTypes:Creature Bear\n"
             "PT:2/2\n"},
    {"field", "Name:Test Field\nManaCost:1 U\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Scramble", "Test Bear", "Test Field"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8172RandomControlTest : public ::testing::Test
{
protected:
    ScriptedRng testRng;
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

    /// Whether @p card is on @p player's battlefield.
    static bool controls(Server_Player *player, Server_Card *card)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().contains(card);
    }

    /// Resolves the scramble spell for player 0.
    Response::ResponseCode resolveScramble(GameEventStorage &ges)
    {
        Server_Card *spell = put(players[0], "Test Scramble", ZoneNames::STACK);
        return resolve(players[0], spell, ges);
    }
};

TEST_F(T8172RandomControlTest, SupportCheckAcceptsRandomAndKeepsPlayerChoicesManual)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ GainControlVariant | AllValid$ Permanent.nonLand | ChangeController$ Random")),
              QStringList{});
    // The per-player-choice forms are not run by the server yet.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ GainControlVariant | AllValid$ Permanent.nonLand | "
                                                       "ChangeController$ ChooseFromPlayerToTheirRight"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ GainControlVariant | AllValid$ Creature | "
                                                       "ChangeController$ ChooseNextPlayerInChosenDirection"))
                     .isEmpty());
}

TEST_F(T8172RandomControlTest, EachPermanentDrawsItsOwnPlayerLandsStayAndUndoReturnsThemTogether)
{
    startGame();
    Server_Card *bears[3];
    for (int i = 0; i < 3; ++i) {
        bears[i] = put(players[i], "Test Bear", ZoneNames::TABLE);
    }
    Server_Card *land = put(players[1], "Test Field", ZoneNames::TABLE);
    // Draws, in seat order: bear0 -> seat 2, bear1 -> seat 1 (its own controller: no change), bear2 -> seat 0.
    testRng.values = {2, 1, 0};
    testRng.next = 0; // the game start shuffled with it
    GameEventStorage ges;
    ASSERT_EQ(resolveScramble(ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(controls(players[2], bears[0]));
    EXPECT_TRUE(controls(players[1], bears[1]));
    EXPECT_TRUE(controls(players[0], bears[2]));
    EXPECT_TRUE(controls(players[1], land)); // nonLand only
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_TRUE(controls(players[i], bears[i])) << i;
    }
    EXPECT_TRUE(controls(players[1], land));
}

TEST_F(T8172RandomControlTest, TwoPermanentsOfOnePlayerCanGoToDifferentPlayers)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = put(players[0], "Test Bear", ZoneNames::TABLE);
    testRng.values = {1, 2};
    testRng.next = 0;
    GameEventStorage ges;
    ASSERT_EQ(resolveScramble(ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(controls(players[1], a));
    EXPECT_TRUE(controls(players[2], b));
}

} // namespace
