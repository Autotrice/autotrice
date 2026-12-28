/** @file t8_477_removing_counters_of_any_kind_from_chosen_test.cpp
 *  @brief `RemoveCounter | Choices$ ...` with `CounterType$ Any`: the caster picks permanents and then the kind (and,
 *         for `CounterNum$ Any`, the amount per kind) of counter to take off each. `RememberRemoved$` /
 *         `RememberAmount$` remember the total taken and a computed `CounterNum$` is read. Made-up cards.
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
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"owl", "Name:Test Owl\nManaCost:1 U\nTypes:Creature Bird\nPT:1/1\n"},
    // Mister Hyde, Monster Within: one chosen creature, one kind of counter off it, the count remembered.
    {"hyde", "Name:Test Hyde\nManaCost:1 G\nTypes:Creature Human\nPT:2/2\n"
             "A:AB$ RemoveCounter | Cost$ 0 | Choices$ Creature.YouCtrl+HasCounters | CounterType$ Any | CounterNum$ 1 "
             "| RememberRemoved$ True | SubAbility$ DBDraw\n"
             "SVar:DBDraw:DB$ Draw | ConditionCheckSVar$ X | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
             "SVar:X:Count$RememberedSize\n"},
    // Eventide's Shadow: any number of permanents, any number of counters of each kind, the total remembered.
    {"shadow", "Name:Test Shadow\nManaCost:4 B\nTypes:Sorcery\n"
               "A:SP$ RemoveCounter | Choices$ Permanent | ChoiceOptional$ True | CounterType$ Any | CounterNum$ Any | "
               "RememberAmount$ True | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBLoseLife\n"
               "SVar:DBLoseLife:DB$ LoseLife | Defined$ You | LifeAmount$ X | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
               "SVar:X:Count$RememberedNumber\n"},
    {"fixedany", "Name:Test Fixed Any\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ RemoveCounter | Cost$ 0 | Choices$ Creature.YouCtrl | CounterType$ Any | CounterNum$ 2\n"},
    {"computed", "Name:Test Computed\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ RemoveCounter | Cost$ 0 | Choices$ Creature.YouCtrl | CounterType$ Any | CounterNum$ X\n"
                 "SVar:X:Count$Valid Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Hyde", "Test Shadow", "Test Fixed Any", "Test Computed", "Test Bear", "Test Owl"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QString refusalOf(const GameEventStorage &ges)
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

Event_PromptRequest requestOf(const GameEventStorage &ges)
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

class T8_477RemovingCountersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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

    /// Moves the first card called @p name from the library onto the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *table = zone(player, ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
            return table->getCards().last();
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves the first card called @p name from the library onto the stack and returns it.
    static Server_Card *putOnStack(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
            return stack->getCards().last();
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countersOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    Response::ResponseCode activate(Server_Card *card, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    Response::ResponseCode resolve(Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode answer(Command_PromptResponse reply, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(reply, rc, ges);
    }

    Response::ResponseCode undoResolve()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    static qsizetype handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

QStringList reasonsFor(const char *ability, const QMap<QString, QString> *svars = nullptr)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(ability)), false, svars);
}

TEST(T8_477Support, TheAnyKindChoicesFormsAreRead)
{
    // Mister Hyde: the kind comes from what the chosen permanent holds; the count is remembered.
    EXPECT_EQ(reasonsFor("DB$ RemoveCounter | Choices$ Creature.YouCtrl+HasCounters | CounterType$ Any | "
                         "CounterNum$ 1 | RememberRemoved$ True"),
              QStringList{});
    // Eventide's Shadow: any number of permanents, any number of counters of each kind, the total remembered.
    EXPECT_EQ(reasonsFor("SP$ RemoveCounter | Choices$ Permanent | ChoiceOptional$ True | CounterType$ Any | "
                         "CounterNum$ Any | RememberAmount$ True"),
              QStringList{});
    // A computed CounterNum is read like a fixed one.
    QMap<QString, QString> svars;
    svars.insert(QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl"));
    EXPECT_EQ(reasonsFor("DB$ RemoveCounter | Choices$ Creature.YouCtrl | CounterType$ Any | CounterNum$ X", &svars),
              QStringList{});
}

TEST(T8_477Support, TheChoicesFormsThatStayManualKeepTheirReason)
{
    // Every kind at once is not read by the pick (the kind has to be one at a time).
    EXPECT_TRUE(reasonsFor("DB$ RemoveCounter | Choices$ Creature.YouCtrl | CounterType$ All | CounterNum$ 1")
                    .contains(QStringLiteral("param:RemoveCounter.Choices")));
    // Taking all of a kind from every picked permanent is not read either.
    EXPECT_TRUE(reasonsFor("DB$ RemoveCounter | Choices$ Creature.YouCtrl | CounterType$ Any | CounterNum$ All")
                    .contains(QStringLiteral("param:RemoveCounter.Choices")));
    // A kind list is not one kind.
    EXPECT_TRUE(reasonsFor("DB$ RemoveCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1,CHARGE | CounterNum$ 1")
                    .contains(QStringLiteral("param:RemoveCounter.Choices")));
    // Amy Pond's pool is in exile: another zone stays with its own slice.
    EXPECT_TRUE(reasonsFor("DB$ RemoveCounter | Choices$ Card.suspended+YouOwn | ChoiceZone$ Exile | "
                           "CounterType$ TIME | CounterNum$ X")
                    .contains(QStringLiteral("param:RemoveCounter.ChoiceZone")));
    // An amount the server cannot compute stays manual.
    EXPECT_TRUE(reasonsFor("DB$ RemoveCounter | Choices$ Creature.YouCtrl | CounterType$ Any | CounterNum$ X")
                    .contains(QStringLiteral("expr:RemoveCounter.CounterNum")));
}

TEST_F(T8_477RemovingCountersTest, HydePicksOneKindFromTheChosenCreatureAndDraws)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *owl = put(players[0], QStringLiteral("Test Owl"));
    Server_Card *hyde = put(players[0], QStringLiteral("Test Hyde"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(owl, nullptr);
    ASSERT_NE(hyde, nullptr);
    setCounter(players[0], bear, "P1P1", 2);
    setCounter(players[0], bear, "OIL", 1);
    setCounter(players[0], owl, "OIL", 1);
    const qsizetype handBefore = handSize(players[0]);
    const auto hydeScript = server.library.find(QStringLiteral("Test Hyde")).script;
    ASSERT_NE(hydeScript, nullptr);
    for (const rules::AbilitySupport &ab : rules::checkSupport(hydeScript->faces.first()).abilities) {
        ASSERT_TRUE(ab.supported) << ab.reasons.join(", ").toStdString();
    }

    GameEventStorage activated;
    ASSERT_EQ(activate(hyde, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(stackTop(), asked), Response::RespOk);

    // The creature is picked first; both creatures hold counters.
    const Event_PromptRequest pick = requestOf(asked);
    ASSERT_EQ(pick.prompt().options_size(), 2) << refusalOf(asked).toStdString();
    Command_PromptResponse picked;
    picked.set_prompt_id(pick.prompt().prompt_id());
    picked.add_option(0); // the bear, put first
    GameEventStorage kindAsked;
    ASSERT_EQ(answer(picked, kindAsked), Response::RespOk);

    // Then the kind on it, in name order: +1/+1 (2), oil (1).
    const Event_PromptRequest kind = requestOf(kindAsked);
    ASSERT_EQ(kind.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(kind.prompt().options_size(), 2);
    EXPECT_EQ(kind.prompt().options(0).label(), "+1/+1 (2)");
    EXPECT_EQ(kind.prompt().options(1).label(), "oil (1)");
    Command_PromptResponse oil;
    oil.set_prompt_id(kind.prompt().prompt_id());
    oil.add_option(1);
    GameEventStorage done;
    ASSERT_EQ(answer(oil, done), Response::RespOk);

    EXPECT_EQ(countersOf(bear, "OIL"), 0);
    EXPECT_EQ(countersOf(bear, "P1P1"), 2);
    EXPECT_EQ(countersOf(owl, "OIL"), 1);
    EXPECT_EQ(handSize(players[0]), handBefore + 1); // one counter removed: draw one

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(bear, "OIL"), 1);
    EXPECT_EQ(handSize(players[0]), handBefore);
}

TEST_F(T8_477RemovingCountersTest, HydeSkipsTheKindQuestionWithOneKind)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *hyde = put(players[0], QStringLiteral("Test Hyde"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(hyde, nullptr);
    setCounter(players[0], bear, "P1P1", 3);
    const qsizetype handBefore = handSize(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(hyde, activated), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(resolve(stackTop(), done), Response::RespOk);

    // One permanent with one kind: neither question is asked.
    EXPECT_EQ(requestOf(done).prompt().prompt_id(), 0u);
    EXPECT_EQ(countersOf(bear, "P1P1"), 2);
    EXPECT_EQ(handSize(players[0]), handBefore + 1);
}

TEST_F(T8_477RemovingCountersTest, HydeWithNothingToRemoveDrawsNothing)
{
    startGame();
    Server_Card *hyde = put(players[0], QStringLiteral("Test Hyde"));
    ASSERT_NE(hyde, nullptr);
    const qsizetype handBefore = handSize(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(hyde, activated), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(resolve(stackTop(), done), Response::RespOk);

    EXPECT_EQ(requestOf(done).prompt().prompt_id(), 0u);
    EXPECT_EQ(handSize(players[0]), handBefore); // nothing removed: no draw
}

TEST_F(T8_477RemovingCountersTest, ShadowPicksAmountsPerPermanentAndKindAndRemembersTheTotal)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *owl = put(players[0], QStringLiteral("Test Owl"));
    Server_Card *shadow = putOnStack(players[0], QStringLiteral("Test Shadow"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(owl, nullptr);
    ASSERT_NE(shadow, nullptr);
    setCounter(players[0], bear, "P1P1", 2);
    setCounter(players[0], bear, "OIL", 1);
    setCounter(players[0], owl, "CHARGE", 1);
    const qsizetype handBefore = handSize(players[0]);
    const int lifeBefore = players[0]->getLifeTotal();

    GameEventStorage asked;
    ASSERT_EQ(resolve(shadow, asked), Response::RespOk);

    // Any number of permanents: both may be picked.
    const Event_PromptRequest pick = requestOf(asked);
    ASSERT_EQ(pick.prompt().options_size(), 2);
    EXPECT_EQ(pick.prompt().min(), 0u);
    EXPECT_EQ(pick.prompt().max(), 2u);
    Command_PromptResponse both;
    both.set_prompt_id(pick.prompt().prompt_id());
    both.add_option(0);
    both.add_option(1);
    GameEventStorage amountsAsked;
    ASSERT_EQ(answer(both, amountsAsked), Response::RespOk);

    // One row per picked permanent and kind: bear +1/+1 (2), bear oil (1), owl charge (1).
    const Event_PromptRequest amounts = requestOf(amountsAsked);
    ASSERT_EQ(amounts.prompt().kind(), ServerInfo_Prompt::PICK_AMOUNTS);
    ASSERT_EQ(amounts.prompt().options_size(), 3);
    EXPECT_EQ(amounts.prompt().options(0).max(), 2u);
    EXPECT_EQ(amounts.prompt().options(1).max(), 1u);
    EXPECT_EQ(amounts.prompt().options(2).max(), 1u);
    EXPECT_EQ(amounts.prompt().max(), 4u);
    Command_PromptResponse howMany;
    howMany.set_prompt_id(amounts.prompt().prompt_id());
    howMany.add_amount(1);
    howMany.add_amount(1);
    howMany.add_amount(1);
    GameEventStorage done;
    ASSERT_EQ(answer(howMany, done), Response::RespOk);

    EXPECT_EQ(countersOf(bear, "P1P1"), 1);
    EXPECT_EQ(countersOf(bear, "OIL"), 0);
    EXPECT_EQ(countersOf(owl, "CHARGE"), 0);
    EXPECT_EQ(handSize(players[0]), handBefore + 3); // three counters removed: draw three
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 3);

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(bear, "P1P1"), 2);
    EXPECT_EQ(countersOf(bear, "OIL"), 1);
    EXPECT_EQ(countersOf(owl, "CHARGE"), 1);
    EXPECT_EQ(handSize(players[0]), handBefore);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
}

TEST_F(T8_477RemovingCountersTest, ShadowWithAnEmptyPickDrawsAndLosesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *shadow = putOnStack(players[0], QStringLiteral("Test Shadow"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(shadow, nullptr);
    setCounter(players[0], bear, "P1P1", 2);
    const qsizetype handBefore = handSize(players[0]);
    const int lifeBefore = players[0]->getLifeTotal();

    GameEventStorage asked;
    ASSERT_EQ(resolve(shadow, asked), Response::RespOk);
    const Event_PromptRequest pick = requestOf(asked);
    ASSERT_EQ(pick.prompt().options_size(), 1);
    Command_PromptResponse none;
    none.set_prompt_id(pick.prompt().prompt_id());
    GameEventStorage done;
    ASSERT_EQ(answer(none, done), Response::RespOk);

    // Zero counters removed: draw zero and lose zero.
    EXPECT_EQ(requestOf(done).prompt().prompt_id(), 0u);
    EXPECT_EQ(handSize(players[0]), handBefore);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
    EXPECT_EQ(countersOf(bear, "P1P1"), 2);
}

TEST_F(T8_477RemovingCountersTest, AFixedCountTakesWhatThePickedPermanentHas)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *fixed = put(players[0], QStringLiteral("Test Fixed Any"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(fixed, nullptr);
    setCounter(players[0], bear, "OIL", 1); // fewer than the two asked for

    GameEventStorage activated;
    ASSERT_EQ(activate(fixed, activated), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(resolve(stackTop(), done), Response::RespOk);

    // One permanent, one kind: no question, and it loses what it has.
    EXPECT_EQ(requestOf(done).prompt().prompt_id(), 0u);
    EXPECT_EQ(countersOf(bear, "OIL"), 0);
}

TEST_F(T8_477RemovingCountersTest, AComputedCounterNumIsRead)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear")); // a creature, no counters
    Server_Card *owl = put(players[0], QStringLiteral("Test Owl"));
    Server_Card *computed = put(players[0], QStringLiteral("Test Computed"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(owl, nullptr);
    ASSERT_NE(computed, nullptr);
    setCounter(players[0], owl, "OIL", 3);
    // X is Count$Valid Creature.YouCtrl = 2 (the bear and the owl).

    GameEventStorage activated;
    ASSERT_EQ(activate(computed, activated), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(resolve(stackTop(), done), Response::RespOk);

    EXPECT_EQ(requestOf(done).prompt().prompt_id(), 0u);
    EXPECT_EQ(countersOf(owl, "OIL"), 1); // two taken
}

} // namespace
