/** @file proliferate_test.cpp
 *  @brief Tests for Proliferate (MASS-S3): the support check, the pick prompt over permanents and players,
 *         one more of each counter kind, who gets asked, and undo. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// `RNG_Abstract *rng` is defined by the linked server library; the fixture points it at LowestRng and clears it.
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
    {"prolif", "Name:Test Proliferate\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Proliferate\n"},
    {"many", "Name:Test Many\nManaCost:U\nTypes:Sorcery\nA:SP$ Proliferate | Amount$ X\n"
             "SVar:X:Count$Valid Planeswalker.YouCtrl$PlaneswalkerType\n"},
    {"jace", "Name:Test Jace\nManaCost:U\nTypes:Legendary Planeswalker Jace\nLoyalty:3\n"},
    {"gideon",
     "Name:Test Gideon\nManaCost:W\nTypes:Legendary Planeswalker Creature Gideon Soldier\nPT:2/2\nLoyalty:3\n"},
    {"fade", "Name:Test Fade\nManaCost:U\nTypes:Instant\n"
             "A:SP$ Proliferate | SubAbility$ DBPhase | RememberPut$ True\n"
             "SVar:DBPhase:DB$ Phases | Defined$ Valid Permanent.IsRemembered+YouCtrl | AnyNumber$ True | "
             "SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"fade2", "Name:Test Fade Twice\nManaCost:U\nTypes:Instant\n"
              "A:SP$ Proliferate | Amount$ 2 | SubAbility$ DBPhase | RememberPut$ True\n"
              "SVar:DBPhase:DB$ Phases | Defined$ Valid Permanent.IsRemembered+YouCtrl | AnyNumber$ True | "
              "SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"rot", "Name:Test Rot Ward\nManaCost:2\nTypes:Artifact\n"
            "S:Mode$ CantPutCounter | AffectedZone$ Battlefield | ValidCard$ Permanent | CounterType$ CHARGE\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Proliferate", "main");
    deck.addCard("Test Many", "main");
    deck.addCard("Test Fade", "main");
    deck.addCard("Test Fade Twice", "main");
    deck.addCard("Test Rot Ward", "main");
    deck.addCard("Test Jace", "main");
    deck.addCard("Test Jace", "main");
    deck.addCard("Test Gideon", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ProliferateTest : public ::testing::Test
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

    static void counters(Server_Card *card, const QString &type, int value)
    {
        EXPECT_TRUE(card->setCounterByType(type, value));
    }

    static Server_Counter *makeCounter(Server_Player *player, const char *name, int value)
    {
        Command_CreateCounter cmd;
        cmd.set_counter_name(name);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateCounter(cmd, rc, ges), Response::RespOk);
        return player->getCounters().last();
    }

    static Response::ResponseCode answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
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
};


TEST_F(ProliferateTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Proliferate")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Proliferate")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Proliferate | Amount$ 2")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Proliferate | Amount$ X")).isEmpty()); // no SVar to read
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Proliferate | Bogus$ 1")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Proliferate")), nullptr);
    // A whole "proliferate once per planeswalker type" activated ability is automated.
    const rules::CardScript types = rules::CardScript::parse(
        "Name:Test Types\nManaCost:1 G U\nTypes:Creature Wizard\nPT:2/4\n"
        "A:AB$ Proliferate | Cost$ W U B R G T | Amount$ X\n"
        "SVar:X:Count$Valid Planeswalker.YouCtrl$PlaneswalkerType\n");
    const rules::FaceSupport support = rules::checkSupport(types.faces.at(0));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_EQ(support.abilities.first().reasons, QStringList{});
}

TEST_F(ProliferateTest, GivesOneMoreOfEachKindToPickedPermanentsAndPlayersAndUndoes)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *skipped = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE); // no counters: not an option
    counters(mine, "+1/+1", 2);
    counters(mine, "charge", 1);
    counters(theirs, "-1/-1", 1);
    counters(skipped, "+1/+1", 4);
    Server_Counter *energy = makeCounter(players[0], "energy", 3);
    makeCounter(players[1], "Notes", 5); // not a proliferating counter: that player is not an option

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().min(), 0u);
    ASSERT_EQ(full.prompt().options_size(), 4); // three permanents and the energy player
    EXPECT_EQ(full.prompt().max(), 4u);
    EXPECT_EQ(full.prompt().options(0).card_id(), mine->getId());
    EXPECT_EQ(full.prompt().options(3).player_id(), players[0]->getPlayerId());
    EXPECT_EQ(full.prompt().options(3).card_id(), -1);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // others only see that a question is open
    EXPECT_EQ(mine->getCounter(mine->counterIdForType("+1/+1")), 2); // nothing changes until answered

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0, 1, 3}, done), Response::RespOk);
    EXPECT_EQ(mine->getCounter(mine->counterIdForType("+1/+1")), 3);
    EXPECT_EQ(mine->getCounter(mine->counterIdForType("charge")), 2);
    EXPECT_EQ(theirs->getCounter(theirs->counterIdForType("-1/-1")), 2);
    EXPECT_EQ(skipped->getCounter(skipped->counterIdForType("+1/+1")), 4); // not picked
    EXPECT_EQ(energy->getCount(), 4);

    // A counter changed by hand since the resolve makes undo refuse.
    EXPECT_TRUE(mine->setCounterByType("charge", 5));
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
    EXPECT_TRUE(mine->setCounterByType("charge", 2));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(mine->getCounter(mine->counterIdForType("+1/+1")), 2);
    EXPECT_EQ(mine->getCounter(mine->counterIdForType("charge")), 1);
    EXPECT_EQ(theirs->getCounter(theirs->counterIdForType("-1/-1")), 1);
    EXPECT_EQ(energy->getCount(), 3);
}

TEST_F(ProliferateTest, PickingNothingChangesNothing)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    counters(mine, "+1/+1", 2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK), ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {}, done), Response::RespOk);
    EXPECT_EQ(mine->getCounter(mine->counterIdForType("+1/+1")), 2);
}

TEST_F(ProliferateTest, NothingWithCountersAsksNothing)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace

TEST_F(ProliferateTest, AsksOncePerPlaneswalkerTypeAndUndoesTheTotal)
{
    startGame();
    // Two Jaces are one type; the creature planeswalker adds Gideon, and its Soldier is not a planeswalker type.
    put(players[0], "Test Jace", ZoneNames::TABLE);
    put(players[0], "Test Jace", ZoneNames::TABLE);
    put(players[0], "Test Gideon", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    counters(bear, "charge", 1);
    Server_Counter *energy = makeCounter(players[0], "energy", 3);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Many", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    const int n = first.prompt().options_size();
    ASSERT_GE(n, 2);
    const unsigned last = n - 1; // the energy player
    unsigned bearOption = 0;
    for (int i = 0; i < n; ++i) {
        if (first.prompt().options(i).card_id() == bear->getId()) {
            bearOption = i;
        }
    }

    GameEventStorage second;
    ASSERT_EQ(answer(players[0], first.prompt().prompt_id(), {bearOption, last}, second), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("charge")), 1); // nothing changes until every round is answered
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(second).prompt().prompt_id(), {bearOption}, done), Response::RespOk);
    EXPECT_EQ(requestOf(done).prompt().options_size(), 0); // two types, so two questions
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("charge")), 3);
    EXPECT_EQ(energy->getCount(), 4);

    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("charge")), 1);
    EXPECT_EQ(energy->getCount(), 3);
}

TEST_F(ProliferateTest, RememberPutAndAnyNumberSupport)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Proliferate | RememberPut$ True")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Proliferate | RememberPut$ Maybe")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Phases | Defined$ Valid Creature.YouCtrl | AnyNumber$ True")),
              QStringList{});
    // The choice is among Defined$ cards; "any number of target permanents" is TargetMax$.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Phases | AnyNumber$ True")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Phases | ValidTgts$ Creature | AnyNumber$ True")).isEmpty());

    const auto reasonsOf = [](const QString &script) {
        const rules::CardScript card = rules::CardScript::parse(script);
        return rules::checkSupport(card.faces.at(0)).abilities.first().reasons;
    };
    EXPECT_EQ(reasonsOf(kScripts[4][1]), QStringList{});
    // Nothing in the chain remembers a card.
    EXPECT_FALSE(reasonsOf("Name:Test Blank\nManaCost:U\nTypes:Instant\n"
                           "A:SP$ Phases | Defined$ Valid Permanent.IsRemembered+YouCtrl | AnyNumber$ True\n")
                     .isEmpty());
}

TEST_F(ProliferateTest, PermanentsThatGotACounterMayPhaseOut)
{
    startGame();
    Server_Card *leaves = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *stays = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *notPicked = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    for (Server_Card *card : {leaves, stays, notPicked, theirs}) {
        counters(card, "+1/+1", 1);
    }

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Fade", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_EQ(first.prompt().options_size(), 4);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], first.prompt().prompt_id(), {0, 1, 3}, second), Response::RespOk);

    // Only the caster's own permanents that were proliferated are offered, and none has to go.
    const Event_PromptRequest phase = requestOf(second);
    ASSERT_EQ(phase.prompt().options_size(), 2);
    EXPECT_EQ(phase.prompt().min(), 0u);
    EXPECT_EQ(phase.prompt().max(), 2u);
    EXPECT_EQ(phase.prompt().options(0).card_id(), leaves->getId());
    EXPECT_EQ(phase.prompt().options(1).card_id(), stays->getId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], phase.prompt().prompt_id(), {0}, done), Response::RespOk);

    EXPECT_TRUE(leaves->getPhasedOut());
    EXPECT_FALSE(stays->getPhasedOut());
    EXPECT_EQ(leaves->getCounter(leaves->counterIdForType("+1/+1")), 2);
    EXPECT_EQ(stays->getCounter(stays->counterIdForType("+1/+1")), 2);
    EXPECT_EQ(theirs->getCounter(theirs->counterIdForType("+1/+1")), 2);
    EXPECT_EQ(notPicked->getCounter(notPicked->counterIdForType("+1/+1")), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(leaves->getPhasedOut());
    EXPECT_EQ(leaves->getCounter(leaves->counterIdForType("+1/+1")), 1);
    EXPECT_EQ(theirs->getCounter(theirs->counterIdForType("+1/+1")), 1);
}

TEST_F(ProliferateTest, EveryRoundThatGaveACounterIsRemembered)
{
    startGame();
    Server_Card *first = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::TABLE);
    counters(first, "+1/+1", 1);
    counters(second, "+1/+1", 1);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Fade Twice", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest round1 = requestOf(ges);
    ASSERT_EQ(round1.prompt().options_size(), 2);
    GameEventStorage secondRound;
    ASSERT_EQ(answer(players[0], round1.prompt().prompt_id(), {0}, secondRound), Response::RespOk);
    const Event_PromptRequest round2 = requestOf(secondRound);
    ASSERT_EQ(round2.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], round2.prompt().prompt_id(), {1}, done), Response::RespOk);
    const Event_PromptRequest phase = requestOf(done);
    ASSERT_EQ(phase.prompt().options_size(), 2); // one remembered per round
    EXPECT_EQ(phase.prompt().options(0).card_id(), first->getId());
    EXPECT_EQ(phase.prompt().options(1).card_id(), second->getId());
    // The whole chain is planned before it runs, so the counters land once the last question is answered.
    GameEventStorage finished;
    ASSERT_EQ(answer(players[0], phase.prompt().prompt_id(), {}, finished), Response::RespOk);
    EXPECT_EQ(first->getCounter(first->counterIdForType("+1/+1")), 2);
    EXPECT_EQ(second->getCounter(second->counterIdForType("+1/+1")), 2);
}

TEST_F(ProliferateTest, UndoClearsTheRememberedSet)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    counters(mine, "+1/+1", 1);
    Server_Card *fade = put(players[0], "Test Fade", ZoneNames::STACK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], fade, ges), Response::RespOk);
    GameEventStorage phased;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, phased), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(phased).prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_TRUE(mine->getPhasedOut());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(mine->getPhasedOut());
    EXPECT_EQ(mine->getCounter(mine->counterIdForType("+1/+1")), 1);

    // Resolving the same card again with nothing picked finds no remembered permanent from the undone resolve.
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], fade, again), Response::RespOk);
    GameEventStorage empty;
    ASSERT_EQ(answer(players[0], requestOf(again).prompt().prompt_id(), {}, empty), Response::RespOk);
    EXPECT_EQ(requestOf(empty).prompt().options_size(), 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(mine->getPhasedOut());
}

TEST_F(ProliferateTest, NothingProliferatedLeavesNothingToPhaseOut)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    counters(mine, "+1/+1", 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Fade", ZoneNames::STACK), ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {}, done), Response::RespOk);
    EXPECT_EQ(requestOf(done).prompt().options_size(), 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(mine->getPhasedOut());
}

TEST_F(ProliferateTest, APermanentWhoseCounterWasPreventedIsNotOffered)
{
    startGame();
    put(players[0], "Test Rot Ward", ZoneNames::TABLE);
    Server_Card *charged = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *grown = put(players[0], "Test Bear", ZoneNames::TABLE);
    counters(charged, "charge", 1);
    counters(grown, "+1/+1", 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Fade", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_EQ(first.prompt().options_size(), 2);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], first.prompt().prompt_id(), {0, 1}, second), Response::RespOk);
    const Event_PromptRequest phase = requestOf(second);
    ASSERT_EQ(phase.prompt().options_size(), 1);
    EXPECT_EQ(phase.prompt().options(0).card_id(), grown->getId());
}
