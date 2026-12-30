/** @file ability_source_secrecy_test.cpp
 *  @brief #4133: an ability on the stack doesn't say which face-down or hidden card its source has become, except to a
 *         player who may know it: in the state a reconnect or a late spectator gets, and after an undo. Made-up cards.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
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

/// The source ids (-1: none given) of the ability tokens in @p event.
QList<int> abilitySourcesIn(const GameEvent &event)
{
    QList<int> sources;
    if (event.HasExtension(Event_CreateToken::ext)) {
        const Event_CreateToken &made = event.GetExtension(Event_CreateToken::ext);
        if (made.ability_token()) {
            sources.append(made.has_ability_source_id() ? made.ability_source_id() : -1);
        }
    }
    if (event.HasExtension(Event_GameStateChanged::ext)) {
        for (const ServerInfo_Player &player : event.GetExtension(Event_GameStateChanged::ext).player_list()) {
            for (const ServerInfo_Zone &zone : player.zone_list()) {
                for (const ServerInfo_Card &card : zone.card_list()) {
                    if (card.ability_token()) {
                        sources.append(card.has_ability_source_id() ? card.ability_source_id() : -1);
                    }
                }
            }
        }
    }
    return sources;
}

/// Keeps the questions one client was asked, and the source it was given for every ability token it was sent.
class RecordingUserInterface : public Server_AbstractUserInterface
{
public:
    RecordingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
            sources += abilitySourcesIn(event);
            if (event.HasExtension(Event_PromptRequest::ext)) {
                prompts.append(event.GetExtension(Event_PromptRequest::ext).prompt());
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QList<int> sources;
    QList<ServerInfo_Prompt> prompts;
};

class ScriptedServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"plains", "Name:Test Plains\nTypes:Basic Land Plains\n"},
    {"mask", "Name:Test Mask\nManaCost:1 U\nTypes:Creature Rogue\nPT:3/3\nK:Disguise:3\n"
             "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1\n"},
    // Expose the Culprit's second mode.
    {"culprit", "Name:Test Culprit\nManaCost:2 U\nTypes:Instant\n"
                "A:SP$ ChangeZone | ChangeType$ Creature.faceUp+YouCtrl+withDisguise | Hidden$ True | ChangeNum$ X | "
                "Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | ExileFaceDown$ True | "
                "SubAbility$ DBCloak\n"
                "SVar:DBCloak:DB$ Cloak | Defined$ Remembered | Shuffle$ True | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                "SVar:X:Count$Valid Creature.YouCtrl+faceUp+withDisguise\n"},
    // Lagrella's exile, on a creature that can be cloaked.
    {"jailer", "Name:Test Jailer\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/3\nK:Disguise:3\n"
               "A:AB$ ChangeZone | Cost$ 0 | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.Other | "
               "Duration$ UntilHostLeavesPlay | ReturnAbility$ DBReturn\n"
               "SVar:DBReturn:DB$ PutCounter | Defined$ TriggeredCardLKICopy | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"runner", "Name:Test Runner\nManaCost:1 R\nTypes:Creature Scout\nPT:1/1\n"
               "A:AB$ ChangeZone | Cost$ 0 | Defined$ Self | Origin$ Battlefield | Destination$ Hand | "
               "SubAbility$ DBImm\n"
               "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigGain\n"
               "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // Shaped like Wall of Deceit: it turns face down where it is.
    {"wall", "Name:Test Wall\nManaCost:1 U\nTypes:Creature Wall\nPT:0/5\n"
             "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ TurnFaceDown\nK:Morph:U\n"},
};

/// Two players and a spectator who sees only what the table shows.
class AbilitySourceSecrecyTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room *room = nullptr; ///< the server owns it; a returning player's game is looked up through it
    ServerInfo_User users[3];
    RecordingUserInterface *uis[3] = {}; ///< the owner, an opponent, a spectator
    Server_Game *game = nullptr;
    Server_Player *me = nullptr;
    Server_Player *opponent = nullptr;

    void SetUp() override
    {
        rng = &testRng;
        room = new Server_Room(0, 0, "", "", "", "", false, "", {}, &server);
        server.addRoom(room);
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new RecordingUserInterface(&server, users[i]);
        }
        startGame();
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
                          .spectatorsAllowed = true,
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
        ResponseContainer rc(0);
        game->addPlayer(uis[0], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[1], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[2], rc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
        const auto all = game->getPlayers();
        me = qobject_cast<Server_Player *>(all.value(0));
        opponent = qobject_cast<Server_Player *>(all.value(1));
        ASSERT_NE(me, nullptr);
        ASSERT_NE(opponent, nullptr);
        for (Server_Player *player : {me, opponent}) {
            DeckList deck;
            for (const char *name : {"Test Mask", "Test Culprit", "Test Wall", "Test Jailer", "Test Runner"}) {
                deck.addCard(name, "main");
            }
            for (int i = 0; i < 20; ++i) {
                deck.addCard("Test Plains", "main");
            }
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
            GameEventStorage ges;
            ASSERT_EQ(player->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            player->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        game->setActivePhase(3); // first main phase
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    /// Moves my card called @p name from my hand or library to @p to.
    Server_Card *put(const char *name, const char *to)
    {
        for (const char *fromName : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *from = zone(me, fromName);
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == QLatin1String(name)) {
                    CardToMove move;
                    // A library is addressed by position, a hand by card id.
                    move.set_card_id(from->getName() == QLatin1String(ZoneNames::DECK) ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(me->moveCard(ges, from, {&move}, zone(me, to), 0, 0), Response::RespOk);
                    return cards[i];
                }
            }
        }
        ADD_FAILURE() << "no " << name;
        return nullptr;
    }

    template <typename Command> Response::ResponseCode send(const Command &cmd)
    {
        GameCommand command;
        command.MutableExtension(Command::ext)->CopyFrom(cmd);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = me->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode resolve(const Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        return send(cmd);
    }

    /// Puts the first ability of @p card on the stack.
    Server_Card *activate(const Server_Card *card)
    {
        const QList<Server_Card *> before = zone(me, ZoneNames::STACK)->getCards();
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        EXPECT_EQ(send(cmd), Response::RespOk);
        for (Server_Card *token : zone(me, ZoneNames::STACK)->getCards()) {
            if (!before.contains(token)) {
                return token;
            }
        }
        ADD_FAILURE() << "no ability on the stack";
        return nullptr;
    }

    /// Exiles @p mask face down and cloaks it.
    void cloak(const Server_Card *mask)
    {
        Server_Card *spell = put("Test Culprit", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        uis[0]->prompts.clear();
        ASSERT_EQ(resolve(spell), Response::RespOk);
        ASSERT_FALSE(uis[0]->prompts.isEmpty());
        Command_PromptResponse reply;
        reply.set_prompt_id(uis[0]->prompts.last().prompt_id());
        reply.add_option(0);
        ASSERT_EQ(send(reply), Response::RespOk);
        ASSERT_TRUE(mask->getFaceDown());
        ASSERT_TRUE(mask->isCloaked());
    }

    void clearSources()
    {
        for (auto *ui : uis) {
            ui->sources.clear();
        }
    }

    /// The sources in the game state that a join or a reconnect put into @p rc.
    static QList<int> sourcesInState(const ResponseContainer &rc)
    {
        QList<int> sources;
        for (const auto &item : rc.getPostResponseQueue()) {
            if (item.first == ServerMessage::GAME_EVENT_CONTAINER) {
                for (const GameEvent &event : static_cast<const GameEventContainer *>(item.second)->event_list()) {
                    sources += abilitySourcesIn(event);
                }
            }
        }
        return sources;
    }

    /// What @p player is told after losing the connection and coming back.
    QList<int> sourcesAfterRejoin(Server_Player *player, int index)
    {
        player->disconnectClient(uis[index]);
        RecordingUserInterface back(&server, users[index]);
        ResponseContainer rc(1);
        back.joinPersistentGames(rc);
        const QList<int> sources = sourcesInState(rc);
        player->disconnectClient(&back);
        return sources;
    }

    QList<int> sourcesForALateSpectator()
    {
        ServerInfo_User user;
        user.set_name("Late");
        user.set_user_level(ServerInfo_User::IsRegistered);
        RecordingUserInterface late(&server, user);
        ResponseContainer rc(2);
        game->addPlayer(&late, rc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
        const QList<int> sources = sourcesInState(rc);
        for (auto *participant : game->getParticipants()) {
            if (participant->isSpectator() && participant->getUserInterface() == &late) {
                game->removeParticipant(participant, Event_Leave::OTHER);
                break;
            }
        }
        return sources;
    }
};

} // namespace

TEST_F(AbilitySourceSecrecyTest, AStateSentAfterTheCloakNamesTheSourceOnlyToItsController)
{
    Server_Card *mask = put("Test Mask", ZoneNames::TABLE);
    ASSERT_NE(mask, nullptr);
    clearSources();
    ASSERT_NE(activate(mask), nullptr);
    const QList<int> open{mask->getId()};
    for (const auto *ui : uis) {
        EXPECT_EQ(ui->sources, open) << "a face-up source is public";
    }
    ASSERT_NO_FATAL_FAILURE(cloak(mask));

    EXPECT_EQ(sourcesForALateSpectator(), QList<int>{-1});
    EXPECT_EQ(sourcesAfterRejoin(opponent, 1), QList<int>{-1});
    EXPECT_EQ(sourcesAfterRejoin(me, 0), QList<int>{mask->getId()});
}

TEST_F(AbilitySourceSecrecyTest, AnUndoneResolveNamesTheSourceOnlyToItsController)
{
    Server_Card *mask = put("Test Mask", ZoneNames::TABLE);
    ASSERT_NE(mask, nullptr);
    Server_Card *ability = activate(mask);
    ASSERT_NE(ability, nullptr);
    ASSERT_NO_FATAL_FAILURE(cloak(mask));
    ASSERT_EQ(resolve(ability), Response::RespOk);
    clearSources();

    ASSERT_EQ(send(Command_UndoResolve()), Response::RespOk);
    ASSERT_TRUE(mask->getFaceDown());
    ASSERT_FALSE(uis[0]->sources.isEmpty()) << "the ability is back on the stack";
    for (int source : uis[0]->sources) {
        EXPECT_EQ(source, mask->getId());
    }
    for (int i : {1, 2}) {
        SCOPED_TRACE(i == 1 ? "opponent" : "spectator");
        ASSERT_FALSE(uis[i]->sources.isEmpty());
        for (int source : uis[i]->sources) {
            EXPECT_EQ(source, -1);
        }
    }
}

TEST_F(AbilitySourceSecrecyTest, ASourceBackInItsOwnersHandIsNotNamedToOthers)
{
    Server_Card *mask = put("Test Mask", ZoneNames::TABLE);
    ASSERT_NE(mask, nullptr);
    ASSERT_NE(activate(mask), nullptr);
    CardToMove move;
    move.set_card_id(mask->getId());
    GameEventStorage ges;
    ASSERT_EQ(me->moveCard(ges, zone(me, ZoneNames::TABLE), {&move}, zone(me, ZoneNames::HAND), 0, 0),
              Response::RespOk);
    ASSERT_EQ(mask->getZone(), zone(me, ZoneNames::HAND));

    EXPECT_EQ(sourcesForALateSpectator(), QList<int>{-1});
    EXPECT_EQ(sourcesAfterRejoin(opponent, 1), QList<int>{-1});
    EXPECT_EQ(sourcesAfterRejoin(me, 0), QList<int>{mask->getId()});
}

// The offer is made after its source left and was cloaked: the create event must not name it either.
TEST_F(AbilitySourceSecrecyTest, AReturnTriggerOfACloakedHostNamesItOnlyToItsController)
{
    Server_Card *jailer = put("Test Jailer", ZoneNames::TABLE);
    Server_Card *wall = put("Test Wall", ZoneNames::TABLE);
    ASSERT_NE(jailer, nullptr);
    ASSERT_NE(wall, nullptr);
    Server_Card *exile = activate(jailer);
    ASSERT_NE(exile, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(me->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(exile->getId());
    arrow.set_target_player_id(me->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(wall->getId());
    ASSERT_EQ(send(arrow), Response::RespOk);
    ASSERT_EQ(resolve(exile), Response::RespOk);
    ASSERT_EQ(wall->getZone(), zone(me, ZoneNames::EXILE));
    clearSources();

    ASSERT_NO_FATAL_FAILURE(cloak(jailer));
    ASSERT_EQ(wall->getZone(), zone(me, ZoneNames::TABLE)) << "the host left, so the card is back";
    EXPECT_EQ(uis[0]->sources, QList<int>{jailer->getId()});
    EXPECT_EQ(uis[1]->sources, QList<int>{-1});
    EXPECT_EQ(uis[2]->sources, QList<int>{-1});
}

TEST_F(AbilitySourceSecrecyTest, AReflexiveTriggerDoesNotNameASourceItsChainPutInAHand)
{
    Server_Card *runner = put("Test Runner", ZoneNames::TABLE);
    ASSERT_NE(runner, nullptr);
    Server_Card *ability = activate(runner);
    ASSERT_NE(ability, nullptr);
    clearSources();

    ASSERT_EQ(resolve(ability), Response::RespOk);
    ASSERT_EQ(runner->getZone(), zone(me, ZoneNames::HAND));
    EXPECT_EQ(uis[0]->sources, QList<int>{runner->getId()});
    EXPECT_EQ(uis[1]->sources, QList<int>{-1});
    EXPECT_EQ(uis[2]->sources, QList<int>{-1});
}

// Everyone watched this permanent turn face down, and it kept its id: there is nothing to hide.
TEST_F(AbilitySourceSecrecyTest, ASourceTurnedFaceDownInPlaceStaysNamed)
{
    Server_Card *wall = put("Test Wall", ZoneNames::TABLE);
    ASSERT_NE(wall, nullptr);
    ASSERT_NE(activate(wall), nullptr);
    Server_Card *second = activate(wall);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(resolve(second), Response::RespOk);
    ASSERT_TRUE(wall->getFaceDown());

    EXPECT_EQ(sourcesForALateSpectator(), QList<int>{wall->getId()});
    EXPECT_EQ(sourcesAfterRejoin(opponent, 1), QList<int>{wall->getId()});
}
