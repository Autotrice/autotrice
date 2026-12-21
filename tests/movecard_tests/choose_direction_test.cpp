/** @file choose_direction_test.cpp
 *  @brief CHOOSE-DIRECTION and GAINCONTROL-DIRECTION: the support checks, the left/right pick, each player gaining
 *         the next player's matching permanents (attachments stay attached), and undo. GAINCONTROL-OWNER:
 *         `ChangeController$ CardOwner` gives them back. Made-up cards.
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
    {"direction", "Name:Test Direction\nManaCost:1 U\nTypes:Sorcery\n"
                  "A:SP$ ChooseDirection | SubAbility$ DBControl\n"
                  "SVar:DBControl:DB$ GainControlVariant | AllValid$ Permanent.nonLand+Other | "
                  "ChangeController$ NextPlayerInChosenDirection\n"},
    {"baredirection", "Name:Test Bare Direction\nManaCost:1 U\nTypes:Sorcery\n"
                      "A:SP$ ChooseDirection\n"},
    {"homecoming", "Name:Test Homecoming\nManaCost:1 U\nTypes:Sorcery\n"
                   "A:SP$ GainControlVariant | AllValid$ Creature | ChangeController$ CardOwner\n"},
    {"bear", "Name:Test Bear\nManaCost:1 U\nTypes:Creature Bear\n" "PT:2/2\n"},
    {"blade", "Name:Test Blade\nManaCost:1 U\nTypes:Artifact Equipment\n"},
    {"field", "Name:Test Field\nManaCost:1 U\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Direction", "Test Bare Direction", "Test Homecoming", "Test Bear", "Test Blade", "Test Field"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ChooseDirectionTest : public ::testing::Test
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

    /// Resolves the direction spell for player 0 and picks @p option.
    void resolveDirection(int option)
    {
        Server_Card *spell = put(players[0], "Test Direction", ZoneNames::STACK);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_NE(game->getPendingResolve(), nullptr);
        EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
        GameEventStorage answer;
        ASSERT_EQ(choose(players[0], pendingId(), option, answer), Response::RespOk) << refusalOf(answer).toStdString();
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Answers the pending PICK_MODE prompt by its option index (0 = left, 1 = right).
    static Response::ResponseCode choose(Server_Player *player, unsigned promptId, int option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }
};

TEST_F(ChooseDirectionTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // CHOOSE-DIRECTION: only a choice the next link reads is automated.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ ChooseDirection | SubAbility$ DBControl")), QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseDirection")).contains("choosedirection:unused"));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseDirection | Defined$ TriggeredPlayer"))
                    .contains("choosedirection:defined"));
    const QString mass = "DB$ GainControlVariant | AllValid$ Permanent.nonLand+Other | "
                         "ChangeController$ NextPlayerInChosenDirection";
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(mass)), QStringList{});
    // The parameter reason names the API that refused it (t5-reblame-dotless-params).
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse(mass + " | Untap$ True")).contains("param:GainControlVariant.Untap"));
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ GainControlVariant | AllValid$ Creature | "
                                                       "ChangeController$ ChooseNextPlayerInChosenDirection"))
                     .isEmpty());
}

TEST_F(ChooseDirectionTest, LeftGivesEachPlayerTheNextPlayersPermanentsAndUndoReturnsThem)
{
    startGame();
    Server_Card *bears[3];
    for (int i = 0; i < 3; ++i) {
        bears[i] = put(players[i], "Test Bear", ZoneNames::TABLE);
    }
    Server_Card *land = put(players[1], "Test Field", ZoneNames::TABLE);
    resolveDirection(0);
    EXPECT_TRUE(controls(players[0], bears[1]));
    EXPECT_TRUE(controls(players[1], bears[2]));
    EXPECT_TRUE(controls(players[2], bears[0]));
    EXPECT_TRUE(controls(players[1], land));
    EXPECT_FALSE(game->isTurnOrderReversed());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_TRUE(controls(players[i], bears[i])) << i;
    }
}

TEST_F(ChooseDirectionTest, RightGoesTheOtherWayAndAttachmentsStayAttached)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *blade = put(players[1], "Test Blade", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(blade->getId());
    attach.set_target_player_id(players[1]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdAttachCard(attach, rc, ges), Response::RespOk);

    resolveDirection(1);
    EXPECT_TRUE(controls(players[2], bear));
    EXPECT_TRUE(controls(players[2], blade));
    EXPECT_EQ(blade->getParentCard(), bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[1], bear));
    EXPECT_TRUE(controls(players[1], blade));
    EXPECT_EQ(blade->getParentCard(), bear);
}

TEST_F(ChooseDirectionTest, CardOwnerGivesCreaturesBackAndKeepsAttachmentsAndUndoRetakesThem)
{
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(
                  "DB$ GainControlVariant | AllValid$ Creature | ChangeController$ CardOwner")),
              QStringList{});
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *own = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blade = put(players[1], "Test Blade", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(blade->getId());
    attach.set_target_player_id(players[1]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdAttachCard(attach, rc, ges), Response::RespOk);
    resolveDirection(0);
    ASSERT_TRUE(controls(players[0], bear));
    ASSERT_TRUE(controls(players[2], own));

    Server_Card *spell = put(players[0], "Test Homecoming", ZoneNames::STACK);
    GameEventStorage home;
    ASSERT_EQ(resolve(players[0], spell, home), Response::RespOk) << refusalOf(home).toStdString();
    EXPECT_TRUE(controls(players[1], bear));
    EXPECT_TRUE(controls(players[0], own));
    EXPECT_TRUE(controls(players[0], blade)); // not a creature: stays where it went
    EXPECT_EQ(blade->getParentCard(), bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[0], bear));
    EXPECT_TRUE(controls(players[2], own));
    EXPECT_EQ(blade->getParentCard(), bear);
}

TEST_F(ChooseDirectionTest, ADirectionNothingReadsStaysManual)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bare Direction", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace
