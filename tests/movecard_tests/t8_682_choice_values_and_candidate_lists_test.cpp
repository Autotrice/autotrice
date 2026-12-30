/** @file t8_682_choice_values_and_candidate_lists_test.cpp
 *  @brief `PutCounter | ValidTgts$ <player> | Choices$ ...`: the targeted player picks one of their permanents.
 *         Reads the real Forge scripts (skipped when FORGE_CARDSFOLDER is unset).
 *  @ingroup Tests
 */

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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// A standalone test links its own copy of the global the server_remote library reads.
RNG_Abstract *rng = nullptr;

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

/// The real script of @p file ("h/hunted_nightmare.txt"), or an empty string when FORGE_CARDSFOLDER is unset.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Hunted Nightmare", "main");
        deck.addCard("Mikey & Mona, Mutant Sitters", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_682ChoiceListTest : public ::testing::Test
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
        const QString nightmare = realScript("h/hunted_nightmare.txt");
        if (nightmare.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        server.library.addScript("bear", kBear);
        server.library.addScript("hunted_nightmare", nightmare);
        server.library.addScript("mikey_mona_mutant_sitters", realScript("m/mikey_mona_mutant_sitters.txt"));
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// An arrow from @p spell to the player @p to.
    static void aim(Server_Player *from, const Server_Card *spell, Server_Player *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(to->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(from->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static int deathtouch(const Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("Deathtouch")));
    }

    /// Player 0's Hunted Nightmare enters; returns its trigger on the stack.
    Server_Card *enterNightmare()
    {
        put(players[0], "Hunted Nightmare");
        GameEventStorage ges;
        game->offerTriggers(ges);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.first();
    }
};

TEST(T8_682Parser, TargetedPlayerChoosesFromTheirOwnPermanents)
{
    for (const char *file : {"h/hunted_nightmare.txt", "m/mikey_mona_mutant_sitters.txt"}) {
        const QString text = realScript(file);
        if (text.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        EXPECT_EQ(support.vetoReasons, QStringList{}) << file;
        QStringList reasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            reasons += ability.reasons;
        }
        EXPECT_EQ(reasons, QStringList{}) << file;
    }
}

TEST(T8_682Parser, OtherSubjectsBesideChoicesStayManual)
{
    const auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    // A card target beside Choices$.
    EXPECT_TRUE(reasons("SP$ PutCounter | ValidTgts$ Creature | Choices$ Creature.YouCtrl | CounterType$ P1P1 | "
                        "CounterNum$ 1")
                    .contains("param:PutCounter.Choices-with-subject"));
    // A targeted player the pick never reads: nothing says what the target is for.
    EXPECT_TRUE(reasons("SP$ PutCounter | ValidTgts$ Player | Choices$ Creature.YouCtrl | CounterType$ P1P1 | "
                        "CounterNum$ 1")
                    .contains("param:PutCounter.Choices-with-subject"));
    // A Defined$ subject beside the targeted pick.
    EXPECT_TRUE(reasons("SP$ PutCounter | ValidTgts$ Player | Defined$ Self | "
                        "Choices$ Creature.ControlledBy TargetedPlayer | Chooser$ TargetedPlayer | CounterType$ P1P1 | "
                        "CounterNum$ 1")
                    .contains("param:PutCounter.Choices-with-subject"));
}

TEST(T8_682Parser, ChoicesBesideAPlayerTargetMustBeExactlyTheTargetedPlayersPermanents)
{
    const auto reasons = [](const QString &choices) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(
            QStringLiteral("SP$ PutCounter | ValidTgts$ Opponent | Choices$ %1 | Chooser$ TargetedPlayer | "
                           "CounterType$ P1P1 | CounterNum$ 1")
                .arg(choices)));
    };
    EXPECT_EQ(reasons("Creature.ControlledBy TargetedPlayer"), QStringList{});
    EXPECT_EQ(reasons("Creature.ControlledBy ThisTargetedPlayer"), QStringList{});
    for (const char *extra :
         {"Creature.ControlledBy TargetedPlayer,Creature.YouCtrl",
          "Creature.YouCtrl,Creature.ControlledBy TargetedPlayer", "Creature.ControlledBy TargetedPlayer+nonToken",
          "Creature.nonToken+ControlledBy TargetedPlayer"}) {
        EXPECT_TRUE(reasons(extra).contains("param:PutCounter.Choices-with-subject")) << extra;
    }
}

TEST(T8_682Parser, ADefinedSubjectBesideATargetedPickStaysManual)
{
    for (const char *defined : {"ChosenCard", "ChosenPlayer"}) {
        const QStringList reasons = rules::checkAbilityLink(rules::ScriptAbility::parse(
            QStringLiteral("SP$ PutCounter | ValidTgts$ Player | Defined$ %1 | "
                           "Choices$ Creature.ControlledBy TargetedPlayer | Chooser$ TargetedPlayer | "
                           "CounterType$ P1P1 | CounterNum$ 1")
                .arg(defined)));
        EXPECT_TRUE(reasons.contains("param:PutCounter.Choices-with-subject")) << defined;
    }
}

/// The slice spec's priority cards that need nothing from this change: each one already reads as supported.
TEST(T8_682Parser, PriorityCardsReadAsSupported)
{
    for (const char *file :
         {"f/failure_comply.txt", "d/droning_bureaucrats.txt", "g/garth_one_eye.txt", "p/peer_pressure.txt",
          "p/prismatic_strands.txt", "r/rumbling_ruin.txt", "s/sudden_demise.txt", "t/taii_wakeen_perfect_shot.txt"}) {
        const QString text = realScript(file);
        if (text.isEmpty()) {
            GTEST_SKIP() << "no " << file << " (is FORGE_CARDSFOLDER set?)";
        }
        for (const rules::CardFace &face : rules::CardScript::parse(text).faces) {
            if (face.name == QLatin1String("Failure")) {
                continue; // the split card's other half is not one of the priority cards
            }
            const rules::FaceSupport support = rules::checkSupport(face);
            QStringList reasons = support.vetoReasons;
            for (const rules::AbilitySupport &ability : support.abilities) {
                reasons += ability.reasons;
            }
            EXPECT_EQ(reasons, QStringList{}) << file;
        }
    }
}

TEST_F(T8_682ChoiceListTest, HuntedNightmareTheTargetedOpponentChoosesAndUndoTakesTheCounterBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Bear");
    Server_Card *other = put(players[2], "Test Bear");
    Server_Card *trigger = enterNightmare();
    ASSERT_NE(trigger, nullptr);
    aim(players[0], trigger, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const Event_PromptRequest asked = requestOf(ges);
    // The targeted opponent answers, and only their creatures are offered.
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(asked.prompt().options_size(), 2);
    EXPECT_EQ(asked.prompt().options(0).card().id(), first->getId());
    EXPECT_EQ(asked.prompt().options(1).card().id(), second->getId());

    Command_PromptResponse cmd;
    cmd.set_prompt_id(asked.prompt().prompt_id());
    cmd.add_option(1);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[1]->cmdPromptResponse(cmd, rc, done), Response::RespOk);
    EXPECT_EQ(deathtouch(second), 1);
    EXPECT_EQ(deathtouch(first), 0);
    EXPECT_EQ(deathtouch(mine), 0);
    EXPECT_EQ(deathtouch(other), 0);

    Command_UndoResolve undo;
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    EXPECT_EQ(deathtouch(second), 0);
}

TEST_F(T8_682ChoiceListTest, HuntedNightmareWithNoCreatureToChooseDoesNothing)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *trigger = enterNightmare();
    ASSERT_NE(trigger, nullptr);
    aim(players[0], trigger, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(deathtouch(mine), 0);
}

TEST_F(T8_682ChoiceListTest, HuntedNightmareAimedAtItsControllerPutsNoCounter)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *trigger = enterNightmare();
    ASSERT_NE(trigger, nullptr);
    aim(players[0], trigger, players[0]);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], trigger, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(deathtouch(mine), 0);
    EXPECT_EQ(deathtouch(theirs), 0);
}

TEST_F(T8_682ChoiceListTest, HuntedNightmareWithOneCreatureTakesItWithoutAskingAndUndoes)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *only = put(players[1], "Test Bear");
    Server_Card *trigger = enterNightmare();
    ASSERT_NE(trigger, nullptr);
    aim(players[0], trigger, players[1]);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(deathtouch(only), 1);
    EXPECT_EQ(deathtouch(mine), 0);

    Command_UndoResolve undo;
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    EXPECT_EQ(deathtouch(only), 0);
}

TEST_F(T8_682ChoiceListTest, MikeyAndMonaTheTargetedPlayerChoosesAndUndoTakesTheCountersBack)
{
    startGame();
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Bear");
    put(players[0], "Mikey & Mona, Mutant Sitters");
    GameEventStorage offered;
    game->offerTriggers(offered);
    ASSERT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    Server_Card *trigger = zone(players[0], ZoneNames::STACK)->getCards().first();
    aim(players[0], trigger, players[1]);
    ResponseContainer rc(0);
    const auto answer = [&](Server_Player *who, const Event_PromptRequest &ask, int option, GameEventStorage &ges) {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(ask.prompt().prompt_id());
        cmd.add_option(option);
        return who->cmdPromptResponse(cmd, rc, ges);
    };
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk);
    const Event_PromptRequest modes = requestOf(ges);
    ASSERT_EQ(modes.prompt().options_size(), 2);
    GameEventStorage afterModes;
    ASSERT_EQ(answer(players[0], modes, 0, afterModes), Response::RespOk); // the counter mode only
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    const Event_PromptRequest pick = requestOf(afterModes);
    ASSERT_EQ(pick.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], pick, 1, done), Response::RespOk);
    const auto plusCounters = [](const Server_Card *card) {
        return card->getCounter(card->counterIdForType(QStringLiteral("+1/+1")));
    };
    EXPECT_EQ(plusCounters(second), 2);
    EXPECT_EQ(plusCounters(first), 0);

    Command_UndoResolve undo;
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    EXPECT_EQ(plusCounters(second), 0);
}

/// Both modes: each must target a different player (TargetUnique$), and the return mode may target the caster.
TEST_F(T8_682ChoiceListTest, MikeyAndMonaBothModesTargetDifferentPlayersAndUndo)
{
    startGame();
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Bear");
    Server_Card *dead = put(players[0], "Test Bear");
    ASSERT_NE(dead, nullptr);
    {
        CardToMove move;
        move.set_card_id(dead->getId());
        GameEventStorage moved;
        ASSERT_EQ(players[0]->moveCard(moved, zone(players[0], ZoneNames::TABLE), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    put(players[0], "Mikey & Mona, Mutant Sitters");
    GameEventStorage offered;
    game->offerTriggers(offered);
    ASSERT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    Server_Card *trigger = zone(players[0], ZoneNames::STACK)->getCards().first();

    ResponseContainer rc(0);
    const auto answer = [&](Server_Player *who, const Event_PromptRequest &ask, const QList<int> &options,
                            GameEventStorage &ges) {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(ask.prompt().prompt_id());
        for (const int option : options) {
            cmd.add_option(option);
        }
        return who->cmdPromptResponse(cmd, rc, ges);
    };
    const auto optionFor = [](const Event_PromptRequest &ask, const Server_Player *player) {
        for (int i = 0; i < ask.prompt().options_size(); ++i) {
            if (ask.prompt().options(i).player_id() == player->getPlayerId()) {
                return i;
            }
        }
        return -1;
    };
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk);
    const Event_PromptRequest modes = requestOf(ges);
    ASSERT_EQ(modes.prompt().options_size(), 2);
    GameEventStorage afterModes;
    ASSERT_EQ(answer(players[0], modes, {0, 1}, afterModes), Response::RespOk);

    const Event_PromptRequest counterTarget = requestOf(afterModes);
    ASSERT_EQ(counterTarget.prompt().options_size(), 3);
    GameEventStorage afterFirst;
    ASSERT_EQ(answer(players[0], counterTarget, {optionFor(counterTarget, players[1])}, afterFirst), Response::RespOk);

    const Event_PromptRequest returnTarget = requestOf(afterFirst);
    ASSERT_EQ(returnTarget.prompt().options_size(), 2);
    EXPECT_EQ(optionFor(returnTarget, players[1]), -1);
    ASSERT_GE(optionFor(returnTarget, players[0]), 0);
    GameEventStorage afterSecond;
    ASSERT_EQ(answer(players[0], returnTarget, {optionFor(returnTarget, players[0])}, afterSecond), Response::RespOk);

    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    const Event_PromptRequest pick = requestOf(afterSecond);
    ASSERT_EQ(pick.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], pick, {1}, done), Response::RespOk);

    const auto plusCounters = [](const Server_Card *card) {
        return card->getCounter(card->counterIdForType(QStringLiteral("+1/+1")));
    };
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(plusCounters(second), 2);
    EXPECT_EQ(plusCounters(first), 0);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());

    Command_UndoResolve undo;
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    EXPECT_EQ(plusCounters(second), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
}

} // namespace
