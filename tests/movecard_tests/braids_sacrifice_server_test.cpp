/** @file braids_sacrifice_server_test.cpp
 *  @brief Braids, Arisen Nightmare (the real script): the end-step sacrifice, then each opponent may sacrifice a
 *         permanent sharing a card type with it; each who doesn't loses 2 life and the controller draws a card.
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
#include "game/server_trigger_offers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:3/3\n"},
};

/// The real script of @p file ("b/braids_arisen_nightmare.txt"), or an empty string (FORGE_CARDSFOLDER unset).
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Braids, Arisen Nightmare", "main");
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Relic", "main");
    }
    deck.addCard("Test Golem", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// One open prompt: who answers, what kind, and its id.
struct Open
{
    bool found = false;
    int responder = -1;
    unsigned id = 0;
    ServerInfo_Prompt::Kind kind = ServerInfo_Prompt::UNLESS_PAY;
    int options = 0;
    QList<int> cardIds;
};

Open openOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            const ServerInfo_Prompt &prompt = event.GetExtension(Event_PromptRequest::ext).prompt();
            Open open{true, prompt.responder_player_id(), prompt.prompt_id(), prompt.kind(), prompt.options_size(), {}};
            for (const auto &option : prompt.options()) {
                open.cardIds.append(option.card_id());
            }
            return open;
        }
    }
    return {};
}

class BraidsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        const QString braids = realScript("b/braids_arisen_nightmare.txt");
        if (braids.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        server.library.addScript("braids", braids);
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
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

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p player's battlefield, outside any command.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(
                    player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                    Response::RespOk);
                for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Server_Card *offer(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    Response::ResponseCode answer(unsigned promptId, const QList<unsigned> &options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        Server_Player *responder = nullptr;
        for (Server_Player *p : players) {
            if (p->getPlayerId() == pendingResponder) {
                responder = p;
            }
        }
        return responder ? responder->cmdPromptResponse(cmd, rc, ges) : Response::RespNameNotFound;
    }

    int pendingResponder = -1;

    static int life(const Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static bool in(Server_Player *player, const char *zoneName, const Server_Card *card)
    {
        return zone(player, zoneName)->getCard(card->getId()) != nullptr;
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    /// Moves to the end step and resolves the offered end-step trigger; returns the first open prompt.
    Open resolveTrigger(GameEventStorage &ges)
    {
        EXPECT_EQ(phase(players[0], 9), Response::RespOk);
        EXPECT_EQ(phase(players[0], 10), Response::RespOk);
        Server_Card *trigger = offer(players[0]);
        EXPECT_NE(trigger, nullptr);
        if (!trigger) {
            return {};
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(trigger->getId());
        EXPECT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        return openOf(ges);
    }

    /// Answers @p open (for whoever it asks) with @p options and returns the next open prompt.
    Open reply(const Open &open, const QList<unsigned> &options)
    {
        pendingResponder = open.responder;
        GameEventStorage next;
        EXPECT_EQ(answer(open.id, options, next), Response::RespOk);
        return openOf(next);
    }

    static unsigned indexOf(const Open &open, const Server_Card *card)
    {
        return static_cast<unsigned>(open.cardIds.indexOf(card->getId()));
    }
};

} // namespace

TEST_F(BraidsTest, OpponentSacrificesWhileTheOtherDeclinesAndLosesLifeAndYouDraw)
{
    Server_Card *braids = put(players[0], "Braids, Arisen Nightmare");
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *a = put(players[1], "Test Bear");
    Server_Card *b = put(players[2], "Test Bear");
    ASSERT_TRUE(braids && mine && a && b);
    const int hand = handSize(players[0]);

    GameEventStorage ges;
    Open open = resolveTrigger(ges);
    ASSERT_TRUE(open.found);
    ASSERT_EQ(open.responder, players[0]->getPlayerId());
    ASSERT_GE(open.cardIds.indexOf(mine->getId()), 0);
    open = reply(open, {indexOf(open, mine)}); // you sacrifice a creature
    ASSERT_TRUE(open.found);
    ASSERT_EQ(open.responder, players[1]->getPlayerId());
    open = reply(open, {indexOf(open, a)}); // opponent A sacrifices a creature that shares a type
    ASSERT_TRUE(open.found);
    ASSERT_EQ(open.responder, players[2]->getPlayerId());
    open = reply(open, {}); // opponent B declines
    EXPECT_FALSE(open.found);
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    EXPECT_TRUE(in(players[0], ZoneNames::GRAVE, mine));
    EXPECT_TRUE(in(players[1], ZoneNames::GRAVE, a));
    EXPECT_TRUE(in(players[2], ZoneNames::TABLE, b));
    EXPECT_EQ(life(players[1]), 40) << "A sacrificed, so A loses nothing";
    EXPECT_EQ(life(players[2]), 38);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(handSize(players[0]), hand + 1) << "one card for the one opponent who did not sacrifice";

    GameEventStorage undoEvents;
    Command_UndoResolve undo;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoEvents), Response::RespOk);
    EXPECT_TRUE(in(players[0], ZoneNames::TABLE, mine));
    EXPECT_TRUE(in(players[1], ZoneNames::TABLE, a));
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(BraidsTest, NotSacrificingRunsNoOpponentPass)
{
    Server_Card *braids = put(players[0], "Braids, Arisen Nightmare");
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *a = put(players[1], "Test Bear");
    ASSERT_TRUE(braids && mine && a);
    const int hand = handSize(players[0]);

    GameEventStorage ges;
    Open open = resolveTrigger(ges);
    ASSERT_TRUE(open.found);
    open = reply(open, {}); // you sacrifice nothing
    EXPECT_FALSE(open.found);
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    EXPECT_TRUE(in(players[0], ZoneNames::TABLE, mine));
    EXPECT_TRUE(in(players[1], ZoneNames::TABLE, a));
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(BraidsTest, OpponentWithNothingSharingATypeCannotSacrificeAndLoses)
{
    put(players[0], "Braids, Arisen Nightmare");
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *a = put(players[1], "Test Bear");
    Server_Card *relic = put(players[2], "Test Relic"); // an artifact shares no type with a creature
    ASSERT_TRUE(mine && a && relic);
    const int hand = handSize(players[0]);

    GameEventStorage ges;
    Open open = resolveTrigger(ges);
    ASSERT_TRUE(open.found);
    open = reply(open, {indexOf(open, mine)});
    ASSERT_TRUE(open.found);
    ASSERT_EQ(open.responder, players[1]->getPlayerId());
    open = reply(open, {indexOf(open, a)});
    EXPECT_FALSE(open.found) << "B has nothing to offer, so is not asked";
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    EXPECT_TRUE(in(players[2], ZoneNames::TABLE, relic));
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 38);
    EXPECT_EQ(handSize(players[0]), hand + 1);
}

TEST_F(BraidsTest, SacrificedCardOfAnEarlierOpponentDoesNotCountAgainstTheNext)
{
    // Each opponent's own sacrifice is theirs: A's sacrifice must not spare B the loss.
    put(players[0], "Braids, Arisen Nightmare");
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *a = put(players[1], "Test Bear");
    put(players[2], "Test Bear");
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    Open open = resolveTrigger(ges);
    open = reply(open, {indexOf(open, mine)});
    open = reply(open, {}); // A declines
    ASSERT_TRUE(open.found);
    open = reply(open, {0}); // B sacrifices
    EXPECT_FALSE(open.found);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(handSize(players[0]), hand + 1);
    EXPECT_TRUE(in(players[1], ZoneNames::TABLE, a));
}

TEST_F(BraidsTest, AnEarlierOpponentsSacrificedTypesAreNotShared)
{
    // "Shares a card type with it" is the permanent you sacrificed: A's artifact creature lets B give up no artifact.
    put(players[0], "Braids, Arisen Nightmare");
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *golem = put(players[1], "Test Golem");
    Server_Card *relic = put(players[2], "Test Relic");
    ASSERT_TRUE(mine && golem && relic);
    const int hand = handSize(players[0]);

    GameEventStorage ges;
    Open open = resolveTrigger(ges);
    ASSERT_TRUE(open.found);
    open = reply(open, {indexOf(open, mine)});
    ASSERT_TRUE(open.found);
    ASSERT_EQ(open.responder, players[1]->getPlayerId());
    open = reply(open, {indexOf(open, golem)});
    EXPECT_FALSE(open.found) << "B has no creature, so is not asked";
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    EXPECT_TRUE(in(players[2], ZoneNames::TABLE, relic));
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 38);
    EXPECT_EQ(handSize(players[0]), hand + 1);

    GameEventStorage undoEvents;
    Command_UndoResolve undo;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoEvents), Response::RespOk);
    EXPECT_TRUE(in(players[0], ZoneNames::TABLE, mine));
    EXPECT_TRUE(in(players[1], ZoneNames::TABLE, golem));
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(BraidsTest, SacrificingAnOpponentsPermanentDoesNotSpareThatOpponent)
{
    put(players[0], "Braids, Arisen Nightmare");
    Server_Card *stolen = put(players[1], "Test Bear");
    ASSERT_NE(stolen, nullptr);
    CardToMove move;
    move.set_card_id(stolen->getId());
    GameEventStorage moved;
    ASSERT_EQ(players[1]->moveCard(moved, zone(players[1], ZoneNames::TABLE), {&move},
                                   zone(players[0], ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    stolen = zone(players[0], ZoneNames::TABLE)->getCards().last();

    GameEventStorage ges;
    Open open = resolveTrigger(ges);
    ASSERT_TRUE(open.found);
    open = reply(open, {indexOf(open, stolen)});
    EXPECT_FALSE(open.found) << "neither opponent has a creature";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(life(players[2]), 38);
}
