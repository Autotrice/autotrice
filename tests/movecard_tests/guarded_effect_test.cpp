#include "game/effect_handler.h"
#include "game/effects/guarded_effect.h"
#include "game/game_config.h"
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
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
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
    {"hatchery",
     "Name:Test Hatchery\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
     "Execute$ TrigMint | TriggerDescription$ When this enters, make a snake; then if there are three or more "
     "creatures, transform it.\n"
     "SVar:TrigMint:DB$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | TokenOwner$ You | "
     "SubAbility$ DBTurn\n"
     "SVar:DBTurn:DB$ SetState | Defined$ Self | Mode$ Transform | ConditionCheckSVar$ X | "
     "ConditionSVarCompare$ GE3\nSVar:X:Count$Valid Creature\n"
     "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Hatched\nTypes:Creature Werewolf\nPT:3/3\n"},
    {"hatchery4",
     "Name:Test Hatchery Four\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
     "Execute$ TrigMint | TriggerDescription$ When this enters, make a snake; then if there are four or more "
     "creatures, transform it.\n"
     "SVar:TrigMint:DB$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | TokenOwner$ You | "
     "SubAbility$ DBTurn\n"
     "SVar:DBTurn:DB$ SetState | Defined$ Self | Mode$ Transform | ConditionCheckSVar$ X | "
     "ConditionSVarCompare$ GE4\nSVar:X:Count$Valid Creature\n"
     "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Hatched Four\nTypes:Creature Werewolf\nPT:3/3\n"},
    {"icebox",
     "Name:Test Icebox\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
     "Execute$ TrigIce | TriggerDescription$ When this enters, put an ice counter on it; then if it has an ice "
     "counter, transform it.\n"
     "SVar:TrigIce:DB$ PutCounter | Defined$ Self | CounterType$ ICE | CounterNum$ 1 | SubAbility$ DBTurn\n"
     "SVar:DBTurn:DB$ SetState | Defined$ Self | Mode$ Transform | ConditionCheckSVar$ X | "
     "ConditionSVarCompare$ GE1\nSVar:X:Count$CardCounters.ICE\n"
     "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Iced\nTypes:Creature Werewolf\nPT:3/3\n"},
    {"icebox2", "Name:Test Icebox Gate\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                "Execute$ TrigIce | TriggerDescription$ When this enters, put an ice counter on it; then if it has an "
                "ice counter, transform it.\n"
                "SVar:TrigIce:DB$ PutCounter | Defined$ Self | CounterType$ ICE | CounterNum$ 1 | SubAbility$ DBTurn\n"
                "SVar:DBTurn:DB$ SetState | ConditionPresent$ Card.Self+counters_GE1_ICE | Defined$ Self | "
                "Mode$ Transform\n"
                "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Iced Gate\nTypes:Creature Werewolf\nPT:3/3\n"},
    // Edgar Markov's Coffin: a gated RemoveCounter that remembers the removed counters, then a SetState gated on their
    // count. The guards read the live counters and remembered size when their steps run.
    {"coffin",
     "Name:Test Coffin\nManaCost:no cost\nTypes:Artifact\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken | "
     "TriggerDescription$ At the beginning of your upkeep, create a 1/1 white and black Vampire creature token with "
     "lifelink and put a bloodline counter on CARDNAME. Then if there are three or more bloodline counters on it, "
     "remove those counters and transform it.\n"
     "SVar:TrigToken:DB$ Token | TokenScript$ wb_1_1_vampire_lifelink | SubAbility$ DBPutCounter\n"
     "SVar:DBPutCounter:DB$ PutCounter | CounterType$ BLOODLINE | CounterNum$ 1 | SubAbility$ DBRemoveCounters\n"
     "SVar:DBRemoveCounters:DB$ RemoveCounter | ConditionPresent$ Card.Self+counters_GE3_BLOODLINE | "
     "CounterType$ BLOODLINE | CounterNum$ All | RememberRemoved$ True | SubAbility$ DBTransform\n"
     "SVar:DBTransform:DB$ SetState | Defined$ Self | Mode$ Transform | ConditionCheckSVar$ X | "
     "ConditionSVarCompare$ GE3 | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Count$RememberedSize\n"
     "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Coffin Back\nManaCost:no cost\nTypes:Artifact\n"},
    {"sleuth", "Name:Test Sleuth\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ TrigDraw | TriggerDescription$ When this enters, draw two cards; then if you have two cards "
               "in hand, investigate.\n"
               "SVar:TrigDraw:DB$ Draw | NumCards$ 2 | SubAbility$ DBClue\n"
               "SVar:DBClue:DB$ Investigate | ConditionCheckSVar$ X | ConditionSVarCompare$ GE2\n"
               "SVar:X:Count$ValidHand Card.YouOwn\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"trinket", "Name:Test Trinket\nManaCost:1\nTypes:Artifact\n"},
    // H6: a move that leaves the battlefield alone, then a step gated on the battlefield.
    {"recall", "Name:Test Recall\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature.YouOwn | "
               "SubAbility$ DBDraw | SpellDescription$ Return target creature card from your graveyard to your hand. "
               "If you control an artifact, draw a card.\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionPresent$ Artifact.YouCtrl | ConditionCompare$ GE1\n"},
    // The same shape, but the move puts the card onto the battlefield: the gate may read it, so it stays manual.
    {"raise", "Name:Test Raise\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature.YouOwn | "
              "SubAbility$ DBDraw | SpellDescription$ Return target creature card from your graveyard to the "
              "battlefield. If you control an artifact, you may draw a card.\n"
              "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Optional$ True | ConditionPresent$ Artifact.YouCtrl | "
              "ConditionCompare$ GE1\n"},
    // H6: the gate reads the cards the move remembered, where the move left them (on the battlefield).
    {"revive",
     "Name:Test Revive\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature.YouOwn | "
     "RememberChanged$ True | SubAbility$ DBDraw | SpellDescription$ Return target creature card from your "
     "graveyard to the battlefield. If you control it, draw a card.\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionDefined$ Remembered | ConditionPresent$ Creature.YouCtrl | "
     "ConditionCompare$ GE1\n"},
    {"revivebig", "Name:Test Revive Big\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature.YouOwn | "
                  "RememberChanged$ True | SubAbility$ DBDraw | SpellDescription$ Return target creature card from "
                  "your graveyard to the battlefield. If its mana value is three or more, draw a card.\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionDefined$ Remembered | ConditionPresent$ Card.cmcGE3 | "
                  "ConditionCompare$ GE1\n"},
    // Asking about the gated step stays manual, as before.
    {"reviveask", "Name:Test Revive Ask\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature.YouOwn | "
                  "RememberChanged$ True | SubAbility$ DBDraw | SpellDescription$ Return target creature card from "
                  "your graveyard to the battlefield. If you control it, you may draw a card.\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Optional$ True | ConditionDefined$ Remembered | "
                  "ConditionPresent$ Creature.YouCtrl | ConditionCompare$ GE1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Hatchery", "Test Hatchery Four", "Test Icebox", "Test Icebox Gate", "Test Coffin",
                             "Test Sleuth", "Test Bear", "Test Trinket", "Test Recall", "Test Raise", "Test Revive",
                             "Test Revive Big", "Test Revive Ask"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

int snakesOn(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getTokenScript() == QLatin1String("g_1_1_snake_test") ? 1 : 0;
    }
    return n;
}

int partialNotices(const GameEventStorage &ges)
{
    int n = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
            ++n;
        }
    }
    return n;
}

/// An effect that only counts how often it ran.
class CountingEffect : public PlannedEffect
{
public:
    explicit CountingEffect(int *_runs) : runs(_runs)
    {
    }
    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        ++*runs;
        undoSteps.append(ResolveUndoStep());
    }

private:
    int *runs;
};

class GuardedEffectTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n");
        server.library.addTokenScript(
            "g_1_1_snake_test", "Name:Snake Token\nManaCost:no cost\nTypes:Creature Snake\nPT:1/1\nColors:green\n");
        server.library.addTokenScript("wb_1_1_vampire_lifelink",
                                      "Name:Vampire Token\nManaCost:no cost\nTypes:Creature Vampire\nPT:1/1\n"
                                      "Colors:white,black\nK:Lifelink\n");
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

/// Enters @p name for @p player and resolves its offered trigger.
#define ENTER_AND_RESOLVE(player, name, out)                                                                           \
    Server_Card *out = enter(player, name);                                                                            \
    ASSERT_NE(out, nullptr);                                                                                           \
    {                                                                                                                  \
        Server_Card *offer = offerOn(player);                                                                          \
        ASSERT_NE(offer, nullptr);                                                                                     \
        ASSERT_EQ(resolve(player, offer), Response::RespOk);                                                           \
    }

/// A bear on another player's side, the hatchery, and the snake it makes: three creatures, the threshold, reached by
/// the step just before the transform.
TEST_F(GuardedEffectTest, TransformsWhenCounterJustReached)
{
    startGame(); // three players: the count spans the whole table
    put(players[2], "Test Bear", ZoneNames::TABLE);
    ENTER_AND_RESOLVE(players[0], "Test Hatchery", hatchery)
    EXPECT_EQ(snakesOn(players[0]), 1);
    EXPECT_EQ(hatchery->getActiveFace(), "Test Hatched");
}

TEST_F(GuardedEffectTest, StaysWhenOneShort)
{
    startGame();
    ENTER_AND_RESOLVE(players[0], "Test Hatchery", hatchery)
    EXPECT_EQ(snakesOn(players[0]), 1); // the earlier step still happened
    EXPECT_EQ(hatchery->getActiveFace(), QString());
}

/// The new snake is on the board once when the step runs. Counted twice (as planned and as real) it would make four.
TEST_F(GuardedEffectTest, NewTokenCountedOnce)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    ENTER_AND_RESOLVE(players[0], "Test Hatchery Four", hatchery)
    EXPECT_EQ(snakesOn(players[0]), 1);
    EXPECT_EQ(hatchery->getActiveFace(), QString()); // bear, hatchery and snake: three, not four
    put(players[2], "Test Bear", ZoneNames::TABLE);
    ENTER_AND_RESOLVE(players[0], "Test Hatchery Four", second)
    EXPECT_EQ(second->getActiveFace(), "Test Hatched Four"); // two bears, two hatcheries and two snakes
}

TEST_F(GuardedEffectTest, UndoRevertsBothSteps)
{
    startGame();
    put(players[2], "Test Bear", ZoneNames::TABLE);
    ENTER_AND_RESOLVE(players[0], "Test Hatchery", hatchery)
    ASSERT_EQ(hatchery->getActiveFace(), "Test Hatched");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(hatchery->getActiveFace(), QString());
    EXPECT_EQ(snakesOn(players[0]), 0);
}

TEST_F(GuardedEffectTest, UndoWhenSkipped)
{
    startGame();
    ENTER_AND_RESOLVE(players[0], "Test Hatchery", hatchery)
    ASSERT_EQ(snakesOn(players[0]), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk); // the skipped step left nothing to undo
    EXPECT_EQ(snakesOn(players[0]), 0);
    EXPECT_EQ(hatchery->getActiveFace(), QString());
}

/// A guard whose condition can't be read when its step runs does nothing, adds no undo entry and reports a partial
/// resolve; a failing condition is silent and a holding one runs the effects.
TEST_F(GuardedEffectTest, UnreadableAtRunTimeReportsPartial)
{
    using guardedeffect::Verdict;
    const auto run = [](Verdict verdict, int *runs, GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) {
        QList<std::shared_ptr<PlannedEffect>> inner{std::make_shared<CountingEffect>(runs)};
        GuardedEffect guard([verdict](GameEventStorage &) { return verdict; }, inner, 0, QStringLiteral("Test Card"),
                            QStringLiteral("the SetState step"));
        guard.execute(ges, undoSteps);
    };
    int runs = 0;
    GameEventStorage ges;
    QList<ResolveUndoStep> undoSteps;
    run(Verdict::Unreadable, &runs, ges, undoSteps);
    EXPECT_EQ(runs, 0);
    EXPECT_TRUE(undoSteps.isEmpty());
    EXPECT_EQ(partialNotices(ges), 1);
    run(Verdict::Skip, &runs, ges, undoSteps);
    EXPECT_EQ(runs, 0);
    EXPECT_TRUE(undoSteps.isEmpty());
    EXPECT_EQ(partialNotices(ges), 1);
    run(Verdict::Run, &runs, ges, undoSteps);
    EXPECT_EQ(runs, 1);
    EXPECT_EQ(undoSteps.size(), 1);
    EXPECT_EQ(partialNotices(ges), 1);
}

/// A counter put on by the step before: the count read when the step runs sees it, the count read at planning did not.
TEST_F(GuardedEffectTest, ACounterJustPutOnIsSeenByTheStepAfter)
{
    startGame();
    ENTER_AND_RESOLVE(players[0], "Test Icebox", icebox)
    EXPECT_EQ(icebox->getActiveFace(), "Test Iced");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(icebox->getActiveFace(), QString());
    int counters = 0;
    for (int amount : icebox->getCounters()) {
        counters += amount;
    }
    EXPECT_EQ(counters, 0); // the counter went with it
}

TEST_F(GuardedEffectTest, AConditionPresentGateIsMeasuredWhenTheStepRuns)
{
    startGame();
    ENTER_AND_RESOLVE(players[0], "Test Icebox Gate", icebox)
    EXPECT_EQ(icebox->getActiveFace(), "Test Iced Gate");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(icebox->getActiveFace(), QString());
}

/// Edgar Markov's Coffin: with two bloodline counters the upkeep puts the third on, removes all three (remembering
/// three), and transforms; the whole resolve undoes back to two counters on the front face.
TEST_F(GuardedEffectTest, RememberedSizeGateTransformsAtThreeAndUndoes)
{
    startGame();
    Server_Card *coffin = put(players[0], "Test Coffin", ZoneNames::TABLE);
    ASSERT_NE(coffin, nullptr);
    ASSERT_TRUE(coffin->setCounterByType(QStringLiteral("BLOODLINE"), 2));
    const int bloodline = coffin->counterIdForType(QStringLiteral("BLOODLINE"));
    game->setActivePlayer(0);
    game->setActivePhase(1); // Upkeep
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(coffin->getCounter(bloodline), 0);
    EXPECT_EQ(coffin->getActiveFace(), "Test Coffin Back");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(coffin->getCounter(bloodline), 2);
    EXPECT_EQ(coffin->getActiveFace(), QString());
}

/// The planning-time question of the design: a registered family's ConditionCheckSVar$ behind a draw. Read when the
/// chain is planned the hand is still empty and nothing would happen; read when the step runs it holds two.
TEST_F(GuardedEffectTest, ARegisteredFamilyConditionIsNotReadBeforeTheEarlierStepRuns)
{
    startGame();
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    const int before = int(hand->getCards().size());
    int clues = 0;
    Server_Card *sleuth = enter(players[0], "Test Sleuth");
    ASSERT_NE(sleuth, nullptr);
    ASSERT_EQ(int(hand->getCards().size()), 0) << "the script's threshold assumes an empty hand";
    ASSERT_EQ(before, 0);
    {
        Server_Card *offer = offerOn(players[0]);
        ASSERT_NE(offer, nullptr);
        ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    }
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        clues += card->getName() == QLatin1String("Clue Token") ? 1 : 0;
    }
    EXPECT_EQ(hand->getCards().size(), 2);
    EXPECT_EQ(clues, 1);
}

/// H6: the support check no longer calls the gate "after-changezone" when the earlier move stays off the battlefield.
TEST_F(GuardedEffectTest, AMoveOffTheBattlefieldDoesNotDisturbABattlefieldGate)
{
    const auto reasonsOf = [&](const char *key) {
        const auto found = server.library.find(QLatin1String(key));
        QStringList reasons;
        if (found.script) {
            for (const rules::CardFace &face : found.script->faces) {
                for (const auto &ability : rules::checkSupport(face).abilities) {
                    reasons += ability.reasons;
                }
            }
        } else {
            ADD_FAILURE() << key;
        }
        return reasons;
    };
    EXPECT_FALSE(reasonsOf("Test Recall").contains("condition:after-changezone"));
    EXPECT_TRUE(reasonsOf("Test Raise").contains("condition:after-changezone"));
}

TEST_F(GuardedEffectTest, AGraveyardReturnThenAGateOnTheBoardRunsBothSteps)
{
    startGame();
    put(players[0], "Test Trinket", ZoneNames::TABLE);
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    const int before = int(hand->getCards().size());
    ASSERT_EQ(castAt(players[0], "Test Recall", dead), Response::RespOk);
    EXPECT_EQ(int(hand->getCards().size()), before + 2);  // the creature, and the card the gate allowed
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk); // both steps undo as one unit
    EXPECT_EQ(int(hand->getCards().size()), before);
}

TEST_F(GuardedEffectTest, AGraveyardReturnThenAFailingBoardGateStillReturnsTheCard)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    const int before = int(hand->getCards().size());
    ASSERT_EQ(castAt(players[0], "Test Recall", dead), Response::RespOk);
    EXPECT_EQ(int(hand->getCards().size()), before + 1); // no artifact: no draw
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(int(hand->getCards().size()), before);
}

/// H6: a gate on the cards the earlier move remembered onto the battlefield is no longer refused as "after-changezone".
TEST_F(GuardedEffectTest, AGateOnCardsTheMoveRememberedOntoTheBattlefieldIsSupported)
{
    const auto reasonsOf = [&](const char *key) {
        const auto found = server.library.find(QLatin1String(key));
        QStringList reasons;
        if (found.script) {
            for (const rules::CardFace &face : found.script->faces) {
                for (const auto &ability : rules::checkSupport(face).abilities) {
                    reasons += ability.reasons;
                }
            }
        } else {
            ADD_FAILURE() << key;
        }
        return reasons;
    };
    EXPECT_TRUE(reasonsOf("Test Revive").isEmpty()) << reasonsOf("Test Revive").join(' ').toStdString();
    EXPECT_TRUE(reasonsOf("Test Revive Big").isEmpty());
    EXPECT_TRUE(reasonsOf("Test Revive Ask").contains("condition:after-changezone"));
}

TEST_F(GuardedEffectTest, ARememberedGateIsReadAfterTheCardEnteredAndRunsTheStep)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    const int before = int(hand->getCards().size());
    ASSERT_EQ(castAt(players[0], "Test Revive", dead), Response::RespOk);
    EXPECT_EQ(dead->getZone(), table);                    // the card came back
    EXPECT_EQ(int(hand->getCards().size()), before + 1);  // and, controlled on the battlefield, the gate let it draw
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk); // both steps undo as one unit
    EXPECT_EQ(int(hand->getCards().size()), before);
    EXPECT_NE(dead->getZone(), table);
}

TEST_F(GuardedEffectTest, ARememberedGateThatFailsAfterTheMoveSkipsOnlyTheGatedStep)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE); // mana value 2
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    const int before = int(hand->getCards().size());
    ASSERT_EQ(castAt(players[0], "Test Revive Big", dead), Response::RespOk);
    EXPECT_EQ(dead->getZone(), table);               // the move still happened
    EXPECT_EQ(int(hand->getCards().size()), before); // the gate failed: no draw
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_NE(dead->getZone(), table);
}

rules::ScriptAbility linkOf(const QString &api, const QList<QPair<QString, QString>> &params)
{
    rules::ScriptAbility link;
    link.api = api;
    link.params = params;
    return link;
}

const QList<QPair<QString, QString>> kSacSelfRemembering = {{"SacValid", "Self"},
                                                            {"ConditionPresent", "Card.Self+counters_GE3_DOOM"},
                                                            {"RememberSacrificed", "True"},
                                                            {"SubAbility", "DBTrigger"}};
const QList<QPair<QString, QString>> kReflexive = {{"ConditionDefined", "Remembered"},
                                                   {"ConditionPresent", "Card"},
                                                   {"Execute", "TrigDamage"}};

const QMap<QString, QString> kReflexSvars = {{"TrigDamage", "DB$ DamageAll | ValidCards$ Creature | NumDmg$ 6"},
                                             {"TrigCount", "DB$ DamageAll | ValidCards$ Creature | NumDmg$ X"},
                                             {"X", "Remembered$Amount"}};

/// A Sacrifice carrying a ConditionCheckSVar$ gate is guardable only as a Branch arm (where the arm gate is part of
/// the shared Branch verdict). An ordinary gated Sacrifice is still planned with its gate read once, so adding a
/// guard for it would turn links that used to work into link-after refusals.
TEST(GuardedBranchArm, ASacrificeConditionGateIsGuardableOnlyAsABranchArm)
{
    const QMap<QString, QString> svars = {{"X", "TriggeredCard$CastTotalManaSpent"}};
    const QList<QPair<QString, QString>> gate = {{"ConditionCheckSVar", "X"}, {"ConditionSVarCompare", "GE8"}};
    const rules::ScriptAbility sacrifice = linkOf("Sacrifice", gate);
    EXPECT_FALSE(guardedeffect::canGuardBuiltIn(sacrifice, &svars));
    EXPECT_FALSE(guardedeffect::canGuard(sacrifice, &svars));
    EXPECT_TRUE(guardedeffect::canGuardArm(sacrifice, &svars));
}

/// REFLEX-BOUND: a guarded "sacrifice this, remembering it" may be followed by a reflexive "when you do" trigger gated
/// only on the memory having a card: the trigger is bound to the step's verdict, so it fires exactly when the step ran.
TEST(GuardedReflexiveTrigger, AReflexiveTriggerAfterAGuardedRememberingSacrificeIsBound)
{
    const QList<rules::ScriptAbility> links = {linkOf("Sacrifice", kSacSelfRemembering),
                                               linkOf("ImmediateTrigger", kReflexive),
                                               linkOf("Cleanup", {{"ClearRemembered", "True"}})};
    EXPECT_TRUE(guardedeffect::canGuard(links.at(0), &kReflexSvars, true, true));
    EXPECT_TRUE(guardedeffect::reflexiveRememberedGate(links.at(1), &kReflexSvars));
    EXPECT_TRUE(guardedeffect::laterLinksAgree(links, 0, &kReflexSvars, true));
}

/// The bound forms stay narrow: a remembering sacrifice is not guardable outside that path, and any other reader of
/// the memory (a Draw gated on it, a trigger on the memory being empty, a trigger whose effect counts the memory, a
/// second writer) still refuses.
TEST(GuardedReflexiveTrigger, OtherReadersOfAGuardedStepsMemoryStillRefuse)
{
    EXPECT_FALSE(guardedeffect::canGuardBuiltIn(linkOf("Sacrifice", kSacSelfRemembering), &kReflexSvars, true, false));

    const QList<rules::ScriptAbility> draw = {
        linkOf("Sacrifice", kSacSelfRemembering),
        linkOf("Draw", {{"NumCards", "1"}, {"ConditionDefined", "Remembered"}, {"ConditionPresent", "Card"}})};
    EXPECT_FALSE(guardedeffect::laterLinksAgree(draw, 0, &kReflexSvars, true));

    QList<QPair<QString, QString>> empty = kReflexive;
    empty.append(qMakePair(QStringLiteral("ConditionCompare"), QStringLiteral("EQ0")));
    EXPECT_FALSE(guardedeffect::reflexiveRememberedGate(linkOf("ImmediateTrigger", empty), &kReflexSvars));
    const QList<rules::ScriptAbility> eq0 = {linkOf("Sacrifice", kSacSelfRemembering),
                                             linkOf("ImmediateTrigger", empty)};
    EXPECT_FALSE(guardedeffect::laterLinksAgree(eq0, 0, &kReflexSvars, true));

    // The trigger's effect deals X damage, X = Remembered$Amount: a number planned from the memory, so not bound.
    const QList<QPair<QString, QString>> counting = {
        {"ConditionDefined", "Remembered"}, {"ConditionPresent", "Card"}, {"Execute", "TrigCount"}};
    EXPECT_FALSE(guardedeffect::reflexiveRememberedGate(linkOf("ImmediateTrigger", counting), &kReflexSvars));
    const QList<rules::ScriptAbility> amount = {linkOf("Sacrifice", kSacSelfRemembering),
                                                linkOf("ImmediateTrigger", counting)};
    EXPECT_FALSE(guardedeffect::laterLinksAgree(amount, 0, &kReflexSvars, true));
    // Without the SVars the Execute$ chain can't be read, so it is refused too.
    EXPECT_FALSE(guardedeffect::reflexiveRememberedGate(linkOf("ImmediateTrigger", kReflexive)));

    // A second writer of the memory, before or after the step: a skipped step would not leave the memory empty.
    const rules::ScriptAbility destroy = linkOf("Destroy", {{"Defined", "Targeted"}, {"RememberDestroyed", "True"}});
    const QList<rules::ScriptAbility> writerBefore = {destroy, linkOf("Sacrifice", kSacSelfRemembering),
                                                      linkOf("ImmediateTrigger", kReflexive)};
    EXPECT_FALSE(guardedeffect::laterLinksAgree(writerBefore, 1, &kReflexSvars, true));
    const QList<rules::ScriptAbility> writerAfter = {linkOf("Sacrifice", kSacSelfRemembering), destroy,
                                                     linkOf("ImmediateTrigger", kReflexive)};
    EXPECT_FALSE(guardedeffect::laterLinksAgree(writerAfter, 0, &kReflexSvars, true));
}

/// REMEMBERED-SIZE-GATE: a guarded remembering step may be followed by a link gated on the remembered size when the
/// step is the only writer: a skipped step leaves the set empty and the gate then reads 0. Other memory reads and
/// second writers still refuse.
TEST(GuardedRememberedSizeGate, ASizeGatedStepAfterTheOnlyRememberingStepIsAllowed)
{
    const QList<QPair<QString, QString>> removeCounters = {{"ConditionPresent", "Card.Self+counters_GE3_BLOODLINE"},
                                                           {"CounterType", "BLOODLINE"},
                                                           {"CounterNum", "All"},
                                                           {"RememberRemoved", "True"},
                                                           {"SubAbility", "DBTransform"}};
    const QList<QPair<QString, QString>> transform = {{"Defined", "Self"},
                                                      {"Mode", "Transform"},
                                                      {"ConditionCheckSVar", "X"},
                                                      {"ConditionSVarCompare", "GE3"},
                                                      {"SubAbility", "DBCleanup"}};
    const QMap<QString, QString> svars = {{"X", "Count$RememberedSize"}};
    const QList<rules::ScriptAbility> links = {linkOf("RemoveCounter", removeCounters), linkOf("SetState", transform),
                                               linkOf("Cleanup", {{"ClearRemembered", "True"}})};
    EXPECT_TRUE(guardedeffect::canGuard(links.at(0), &svars, true, true));
    EXPECT_TRUE(guardedeffect::rememberedSizeGate(links.at(1), &svars));
    EXPECT_TRUE(guardedeffect::laterLinksAgree(links, 0, &svars, true));

    // An earlier writer of the memory means a skipped step would not leave the set empty.
    const rules::ScriptAbility putCounters =
        linkOf("PutCounter",
               {{"Defined", "Self"}, {"CounterType", "BLOODLINE"}, {"CounterNum", "1"}, {"RememberPut", "True"}});
    EXPECT_FALSE(guardedeffect::laterLinksAgree(
        {putCounters, linkOf("RemoveCounter", removeCounters), linkOf("SetState", transform)}, 1, &svars, true));
    // A second writer after the size-gated step refuses too.
    EXPECT_FALSE(guardedeffect::laterLinksAgree(
        {linkOf("RemoveCounter", removeCounters), linkOf("SetState", transform), putCounters}, 0, &svars, true));
    // Only the size is read: a remembered-card gate or another remembered read stays refused.
    EXPECT_FALSE(guardedeffect::rememberedSizeGate(
        linkOf(
            "SetState",
            {{"Defined", "Self"}, {"Mode", "Transform"}, {"ConditionCheckSVar", "Y"}, {"ConditionSVarCompare", "GE3"}}),
        &svars));
    EXPECT_FALSE(guardedeffect::rememberedSizeGate(linkOf("SetState", {{"Defined", "Remembered"},
                                                                       {"Mode", "Transform"},
                                                                       {"ConditionCheckSVar", "X"},
                                                                       {"ConditionSVarCompare", "GE3"}}),
                                                   &svars));
    EXPECT_FALSE(guardedeffect::laterLinksAgree(
        {linkOf("RemoveCounter", removeCounters),
         linkOf("Draw", {{"NumCards", "1"}, {"ConditionDefined", "Remembered"}, {"ConditionPresent", "Card"}})},
        0, &svars, true));
}

/// REFLEX-BOUND: when the guarded step could not be checked (the empty "do it by hand" guard, or a step never
/// reached), the bound trigger is not put on the stack either: it is reported, never run or skipped silently. A
/// skipped step skips it quietly, and a step that ran lets it through.
TEST_F(GuardedEffectTest, ABoundTriggerFollowsTheStepsVerdictAndIsReportedWhenTheStepWasUnreadable)
{
    using guardedeffect::Verdict;
    const auto resolve = [](std::optional<Verdict> stepVerdict, int *runs, GameEventStorage &ges) {
        QList<ResolveUndoStep> undoSteps;
        const guardedeffect::VerdictCell cell = std::make_shared<std::optional<Verdict>>();
        if (stepVerdict) {
            // the step's guard, as the resolver builds it: empty inside for the expected-to-fail plan, the RanMarker
            // last inside otherwise
            QList<std::shared_ptr<PlannedEffect>> inner;
            if (*stepVerdict == Verdict::Run) {
                inner.append(std::make_shared<guardedeffect::RanMarker>(cell));
            }
            GuardedEffect step(guardedeffect::noting([v = *stepVerdict](GameEventStorage &) { return v; }, cell), inner,
                               0, QStringLiteral("Test Card"), QStringLiteral("the Sacrifice step"));
            step.execute(ges, undoSteps);
        }
        QList<std::shared_ptr<PlannedEffect>> trigger{std::make_shared<CountingEffect>(runs)};
        GuardedEffect bound(guardedeffect::boundReader(cell), trigger, 0, QStringLiteral("Test Card"),
                            QStringLiteral("the ImmediateTrigger step"));
        bound.execute(ges, undoSteps);
    };
    int runs = 0;
    GameEventStorage unreadable;
    resolve(Verdict::Unreadable, &runs, unreadable);
    EXPECT_EQ(runs, 0);
    EXPECT_EQ(partialNotices(unreadable), 2); // the step and the trigger are both left to be done by hand

    GameEventStorage unreached;
    resolve(std::nullopt, &runs, unreached);
    EXPECT_EQ(runs, 0);
    EXPECT_EQ(partialNotices(unreached), 1);

    GameEventStorage skipped;
    resolve(Verdict::Skip, &runs, skipped);
    EXPECT_EQ(runs, 0);
    EXPECT_EQ(partialNotices(skipped), 0);

    GameEventStorage ran;
    resolve(Verdict::Run, &runs, ran);
    EXPECT_EQ(runs, 1);
    EXPECT_EQ(partialNotices(ran), 0);
}

} // namespace
