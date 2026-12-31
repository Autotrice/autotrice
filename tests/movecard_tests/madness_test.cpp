/** @file madness_test.cpp
 *  @brief Tests for K:Madness (KW-MADNESS): a card discarded by an effect is exiled instead and its owner is asked
 *         whether to cast it for the madness cost; declining or an unanswered question puts it in the graveyard.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"madman", "Name:Test Madman\nManaCost:3 B\nTypes:Creature Imp\nPT:2/2\nK:Madness:B\n"},
    {"plainimp", "Name:Test Plain Imp\nManaCost:3 B\nTypes:Creature Imp\nPT:2/2\n"},
    {"rummage",
     "Name:Test Rummage\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ Random\n"},
    {"choice",
     "Name:Test Choice\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Madman", "Test Plain Imp", "Test Rummage", "Test Choice"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Mountain", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ActivateAbilityTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class MadnessTest : public ActivateAbilityTest
{
protected:
    Server_Card *take(const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move}, zone(players[0], to), 0, 0),
                              Response::RespOk);
                    return zone(players[0], to)->getCards().isEmpty() ? nullptr
                                                                      : zone(players[0], to)->getCards().first();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Leaves @p imp alone in the hand with a Rummage (discard one at random) on the stack and resolves it.
    Server_Card *discardWith(const QString &imp, bool resolveIt = true)
    {
        Server_Card *rummage = take(QStringLiteral("Test Rummage"), ZoneNames::STACK);
        take(imp, ZoneNames::HAND);
        for (Server_Card *c : zone(players[0], ZoneNames::HAND)->getCards()) {
            if (c->getName() != imp) {
                CardToMove move;
                move.set_card_id(c->getId());
                GameEventStorage ges;
                EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                               zone(players[0], ZoneNames::DECK), 0, 0),
                          Response::RespOk);
            }
        }
        EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
        if (resolveIt) {
            Command_ResolveCard cmd;
            cmd.set_card_id(rummage->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
            ges.sendToGame(game);
        }
        return rummage;
    }

    Response::ResponseCode answer(int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending ? pending->promptId : 0);
        cmd.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const auto code = players[0]->cmdPromptResponse(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    int count(const char *z, const QString &name)
    {
        int n = 0;
        for (const Server_Card *c : zone(players[0], z)->getCards()) {
            n += c->getName() == name;
        }
        return n;
    }
};

TEST_F(MadnessTest, ADiscardedMadnessCardIsExiledAndItsOwnerAsked)
{
    startGame();
    discardWith(QStringLiteral("Test Madman"));
    EXPECT_EQ(count(ZoneNames::EXILE, "Test Madman"), 1);
    EXPECT_EQ(count(ZoneNames::GRAVE, "Test Madman"), 0);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->madness);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().first()->getMadness(), Server_Card::MadnessPending);
}

// A madness card discarded through a pick prompt (a hand of 2+) is still exiled and asked about, not binned.
TEST_F(MadnessTest, AChosenDiscardOfAMadnessCardStillExilesIt)
{
    startGame();
    Server_Card *choice = take("Test Choice", ZoneNames::STACK);
    Server_Card *madman = take("Test Madman", ZoneNames::HAND);
    Server_Card *other = take("Test Plain Imp", ZoneNames::HAND);
    ASSERT_TRUE(choice && madman && other);
    for (Server_Card *c : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (c == madman || c == other) {
            continue;
        }
        CardToMove move;
        move.set_card_id(c->getId());
        GameEventStorage g;
        ASSERT_EQ(players[0]->moveCard(g, zone(players[0], ZoneNames::HAND), {&move}, zone(players[0], ZoneNames::DECK),
                                       0, 0),
                  Response::RespOk);
    }
    ResponseContainer rc(0);
    Command_ResolveCard cmd;
    cmd.set_card_id(choice->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    int madmanOption = -1;
    const QList<PromptOption> &options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].label == QLatin1String("Test Madman")) {
            madmanOption = i;
        }
    }
    ASSERT_GE(madmanOption, 0);
    ASSERT_EQ(answer(madmanOption), Response::RespOk);
    EXPECT_EQ(count(ZoneNames::EXILE, "Test Madman"), 1);
    EXPECT_EQ(count(ZoneNames::GRAVE, "Test Madman"), 0);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the madness question follows the resolve";
    EXPECT_TRUE(game->getPendingResolve()->madness);
}

TEST_F(MadnessTest, DecliningPutsTheCardInTheGraveyard)
{
    startGame();
    discardWith(QStringLiteral("Test Madman"));
    ASSERT_EQ(answer(1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(ZoneNames::GRAVE, "Test Madman"), 1);
    EXPECT_EQ(count(ZoneNames::EXILE, "Test Madman"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().last()->getMadness(), Server_Card::MadnessNone);
}

TEST_F(MadnessTest, PayingCastsItFromExileAtTheMadnessCost)
{
    startGame();
    discardWith(QStringLiteral("Test Madman"));
    ASSERT_EQ(answer(0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    Server_Card *spell = nullptr;
    for (Server_Card *c : stack->getCards()) {
        if (c->getName() == QLatin1String("Test Madman")) {
            spell = c;
        }
    }
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getCastFromZone(), QString(ZoneNames::EXILE));
    EXPECT_EQ(spell->getMadness(), Server_Card::MadnessCast);
    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    pay.set_preview(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPayCost(pay, rc, ges), Response::RespOk);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    EXPECT_EQ(re->cost(), "B");
    // Leaving the stack clears the state.
    CardToMove move;
    move.set_card_id(spell->getId());
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->moveCard(ges2, stack, {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getMadness(), Server_Card::MadnessNone);
}

TEST_F(MadnessTest, AnUnansweredQuestionPutsTheCardInTheGraveyard)
{
    startGame();
    discardWith(QStringLiteral("Test Madman"));
    GameEventStorage ges;
    game->closePrompt(Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"), ges);
    EXPECT_EQ(count(ZoneNames::GRAVE, "Test Madman"), 1);
    EXPECT_EQ(count(ZoneNames::EXILE, "Test Madman"), 0);
}

TEST_F(MadnessTest, UndoingTheDiscardWhileAskedReturnsTheCardToTheHand)
{
    startGame();
    discardWith(QStringLiteral("Test Madman"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(ZoneNames::HAND, "Test Madman"), 1);
    EXPECT_EQ(count(ZoneNames::EXILE, "Test Madman"), 0);
    EXPECT_EQ(count(ZoneNames::GRAVE, "Test Madman"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().first()->getMadness(), Server_Card::MadnessNone);
}

TEST_F(MadnessTest, ACardWithoutMadnessGoesToTheGraveyardAsBefore)
{
    startGame();
    discardWith(QStringLiteral("Test Plain Imp"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(ZoneNames::GRAVE, "Test Plain Imp"), 1);
}

TEST_F(MadnessTest, WithAutomationOffNothingIsExiled)
{
    startGame(false);
    Server_Card *imp = take(QStringLiteral("Test Madman"), ZoneNames::HAND);
    ASSERT_NE(imp, nullptr);
    CardToMove move;
    move.set_card_id(imp->getId());
    GameEventStorage ges;
    ASSERT_EQ(
        players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0),
        Response::RespOk);
    EXPECT_EQ(count(ZoneNames::GRAVE, "Test Madman"), 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace
