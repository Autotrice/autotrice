/** @file static_trigger_run_test.cpp
 *  @brief M1-2: Static$ True runner for chains that ask nothing: the offer is resolved at the end of the command.
 *         Uses made-up scripts only.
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
    // Enters with two +1/+1 counters, put on it by a stackless trigger.
    {"grower", "Name:Test Grower\nManaCost:1 G\nTypes:Creature Beast\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Static$ True | "
               "Execute$ DBGrow\nSVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2\n"},
    // The same, and an ordinary (stack) trigger of the same event.
    {"both", "Name:Test Both\nManaCost:2 G\nTypes:Creature Beast\nPT:1/1\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Static$ True | "
             "Execute$ DBGrow\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
             "Execute$ DBDraw\nSVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"
             "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    // Every counter it gets sets off another one: the runner stops after eight passes.
    {"loop", "Name:Test Loop\nManaCost:3\nTypes:Creature Construct\nPT:1/1\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Static$ True | "
             "Execute$ DBMore\n"
             "T:Mode$ CounterAddedOnce | ValidCard$ Card.Self | CounterType$ P1P1 | TriggerZones$ Battlefield | "
             "Static$ True | Execute$ DBMore\nSVar:DBMore:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | "
             "CounterNum$ 1\n"},
    // Upkeep, on its own turn.
    {"upkeeper", "Name:Test Upkeeper\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
                 "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Static$ True | "
                 "Execute$ DBGrow\nSVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    // Its controller's casts.
    {"caster", "Name:Test Caster\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
               "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
               "Static$ True | Execute$ DBGrow\nSVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | "
               "CounterNum$ 1\n"},
    // Draws a card as it dies.
    {"dier", "Name:Test Dier\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
             "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
             "Static$ True | Execute$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    // A question in the chain keeps it out of the runner.
    {"asker", "Name:Test Asker\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Static$ True | "
              "Execute$ DBGrow\nSVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
              "Optional$ True\n"},
    // P3b: an Effect in the command zone whose own Static$ True trigger draws when its controller casts a spell.
    {"watcher",
     "Name:Test Watcher\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ MakeFx\n"
     "SVar:MakeFx:DB$ Effect | Triggers$ HostedCast\n"
     "SVar:HostedCast:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | Static$ True | "
     "Execute$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    // The same, and the static exiles the Effect as it runs.
    {"leaver", "Name:Test Leaver\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ MakeFx\n"
               "SVar:MakeFx:DB$ Effect | Triggers$ HostedCast\n"
               "SVar:HostedCast:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | Static$ True | "
               "Execute$ DBDrawThenExile\n"
               "SVar:DBDrawThenExile:DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ ExileSelf\n"
               "SVar:ExileSelf:DB$ ChangeZone | Origin$ Command | Destination$ Exile\n"},
    // P3b rest: leaves for anything but a graveyard; draws when it does.
    {"excluder", "Name:Test Excluder\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ExcludedDestinations$ Graveyard | "
                 "ValidCard$ Card.Self | Static$ True | Execute$ DBDraw\n"
                 "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    // Its static ChangesZone line is controlled by the controller of the card that moved, not by its own controller.
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Creature | "
               "TriggerController$ TriggeredCardController | Static$ True | Execute$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Grower", "Test Both", "Test Loop", "Test Upkeeper", "Test Caster", "Test Dier",
                             "Test Asker", "Test Watcher", "Test Leaver", "Test Excluder", "Test Warden"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 23; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StaticTriggerRunTest : public ::testing::Test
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

    ResponseContainer commandRc{0};

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, commandRc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// A card of that name enters the battlefield by a move command from the hand.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        EXPECT_EQ(moveCmd(player, card, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    static int counters(const Server_Card *card)
    {
        int total = 0;
        if (card) {
            for (int n : card->getCounters()) {
                total += n;
            }
        }
        return total;
    }

    static int offers(Server_Player *player)
    {
        int n = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    static int size(Server_Player *player, const char *name)
    {
        return zone(player, name)->getCards().size();
    }

    /// The offered trigger token on @p player's stack, if any.
    static Server_Card *offerOf(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Enters @p name and resolves its ETB offer, so any Effect it makes is running.
    Server_Card *enterAndSettle(Server_Player *player, const QString &name)
    {
        Server_Card *card = enter(player, name);
        Server_Card *offer = offerOf(player);
        EXPECT_NE(offer, nullptr);
        if (offer) {
            EXPECT_EQ(resolveCmd(player, offer), Response::RespOk);
        }
        return card;
    }
};

TEST_F(StaticTriggerRunTest, RunsInTheSameCommand)
{
    startGame();
    Server_Card *grower = enter(players[0], "Test Grower");
    ASSERT_NE(grower, nullptr);
    EXPECT_EQ(counters(grower), 2);
    EXPECT_EQ(offers(players[0]), 0); // nothing waits on the stack
    EXPECT_EQ(size(players[0], ZoneNames::STACK), 0);
}

TEST_F(StaticTriggerRunTest, AutomationOffDoesNothing)
{
    startGame(false, false);
    Server_Card *grower = enter(players[0], "Test Grower");
    ASSERT_NE(grower, nullptr);
    EXPECT_EQ(counters(grower), 0);
    EXPECT_EQ(offers(players[0]), 0);
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(StaticTriggerRunTest, ManualMoveGetsItsOwnUndoRecord)
{
    startGame();
    ASSERT_FALSE(game->hasResolveHistory());
    Server_Card *grower = enter(players[0], "Test Grower");
    ASSERT_NE(grower, nullptr);
    ASSERT_TRUE(game->hasResolveHistory());
    EXPECT_TRUE(game->lastResolveRecord().noSpell);
    EXPECT_EQ(game->getResolvesRecorded(), 1);
    // One undo takes the counters back and leaves the card where the player put it.
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(counters(zone(players[0], ZoneNames::TABLE)->getCard(grower->getId())), 0);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(size(players[0], ZoneNames::STACK), 0);
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(StaticTriggerRunTest, JoinsTheCausingResolveRecord)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Grower", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getResolvesRecorded(), 1); // the static steps added no record of their own
    ASSERT_EQ(size(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(counters(zone(players[0], ZoneNames::TABLE)->getCards().first()), 2);
    EXPECT_FALSE(game->lastResolveRecord().noSpell);
}

TEST_F(StaticTriggerRunTest, OneUndoTakesBackBoth)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Grower", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 0); // the creature is a spell on the stack again
    EXPECT_EQ(size(players[0], ZoneNames::STACK), 1);
    EXPECT_FALSE(game->hasResolveHistory());
    // Resolving it again gives the counters again, once.
    ASSERT_EQ(resolveCmd(players[0], zone(players[0], ZoneNames::STACK)->getCards().first()), Response::RespOk);
    EXPECT_EQ(counters(zone(players[0], ZoneNames::TABLE)->getCards().first()), 2);
}

TEST_F(StaticTriggerRunTest, QuestionInTheChainMeansNoRun)
{
    startGame();
    Server_Card *asker = enter(players[0], "Test Asker");
    ASSERT_NE(asker, nullptr);
    EXPECT_EQ(counters(asker), 0);
    EXPECT_EQ(offers(players[0]), 0); // an optional static line is never offered
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(StaticTriggerRunTest, NormalTriggerOfTheSameEventStillOffered)
{
    startGame();
    Server_Card *both = enter(players[0], "Test Both");
    ASSERT_NE(both, nullptr);
    EXPECT_EQ(counters(both), 1);     // the stackless one ran
    EXPECT_EQ(offers(players[0]), 1); // the ordinary one waits for its controller
    const int hand = size(players[0], ZoneNames::HAND);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(counters(both), 1); // the static line did not run twice
}

TEST_F(StaticTriggerRunTest, StopsAfterEightPasses)
{
    startGame();
    Server_Card *loop = enter(players[0], "Test Loop");
    ASSERT_NE(loop, nullptr);
    EXPECT_EQ(counters(loop), 8);     // one counter a pass
    EXPECT_EQ(offers(players[0]), 1); // the ninth is left as an ordinary offer
}

TEST_F(StaticTriggerRunTest, PhaseChainRunsAtItsPhase)
{
    startGame();
    Server_Card *upkeeper = put(players[0], "Test Upkeeper", ZoneNames::TABLE);
    ASSERT_NE(upkeeper, nullptr);
    game->setActivePlayer(0);
    game->setActivePhase(1); // Upkeep
    EXPECT_EQ(counters(upkeeper), 1);
    EXPECT_EQ(offers(players[0]), 0);
    // A phase offer is made outside any command: its undo record is its own.
    ASSERT_TRUE(game->hasResolveHistory());
    EXPECT_TRUE(game->lastResolveRecord().noSpell);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(counters(upkeeper), 0);
}

TEST_F(StaticTriggerRunTest, SpellCastChainRunsWithTheCast)
{
    startGame();
    Server_Card *caster = put(players[0], "Test Caster", ZoneNames::TABLE);
    ASSERT_NE(caster, nullptr);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(counters(caster), 1);
    EXPECT_EQ(offers(players[0]), 0);
    // Another player's cast is not "you".
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], other, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(counters(caster), 1);
}

TEST_F(StaticTriggerRunTest, ZoneChangeChainRunsWhenTheCardDies)
{
    startGame();
    Server_Card *dier = put(players[0], "Test Dier", ZoneNames::TABLE);
    ASSERT_NE(dier, nullptr);
    const int hand = size(players[0], ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], dier, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(offers(players[0]), 0);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
}

TEST_F(StaticTriggerRunTest, EffectHostedStaticRunsWithTheEvent)
{
    startGame();
    ASSERT_NE(enterAndSettle(players[0], "Test Watcher"), nullptr);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    const int hand = size(players[0], ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand); // one card cast, one drawn by the static
    EXPECT_EQ(offers(players[0]), 0);
    // The static body is its own undo unit: the draw comes back, the cast (a manual move) stays.
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand - 1);
}

TEST_F(StaticTriggerRunTest, EffectHostedStaticExilingItsEffectRetiresIt)
{
    startGame();
    ASSERT_NE(enterAndSettle(players[0], "Test Leaver"), nullptr);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    const int hand = size(players[0], ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand); // the body drew a card
    EXPECT_TRUE(game->getEffectStatics().isEmpty());    // and the Effect exiled itself
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1); // one undo brings the Effect and the draw back
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand - 1);
}

TEST_F(StaticTriggerRunTest, ExcludedDestinationSkipsTheRun)
{
    startGame();
    Server_Card *excluder = put(players[0], "Test Excluder", ZoneNames::TABLE);
    ASSERT_NE(excluder, nullptr);
    const int hand = size(players[0], ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], excluder, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(StaticTriggerRunTest, ExcludedDestinationRunsForAnotherDestination)
{
    startGame();
    Server_Card *excluder = put(players[0], "Test Excluder", ZoneNames::TABLE);
    ASSERT_NE(excluder, nullptr);
    const int hand = size(players[0], ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], excluder, ZoneNames::TABLE, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
}

TEST_F(StaticTriggerRunTest, StaticRunBelongsToTheMovedCardsController)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Warden", ZoneNames::TABLE), nullptr);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    const int handA = size(players[0], ZoneNames::HAND);
    const int handB = size(players[1], ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), handB + 1); // the card's controller, not the watcher's
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handA);
    // The run's undo record is that player's.
    ASSERT_EQ(undoCmd(players[1]), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), handB);
}

} // namespace
