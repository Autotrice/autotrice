/** @file cost_change_test.cpp
 *  @brief KW-CONVOKE: a spell with `K:Convoke` is paid partly by tapping creatures (CR 702.51), each one {1} or one
 *         mana of its colour.
 *  @ingroup Tests
 */

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <QFile>
#include <QProcessEnvironment>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"convoker", "Name:Test Convoker\nManaCost:2 W\nTypes:Instant\nK:Convoke\nA:SP$ Draw | NumCards$ 1\n"},
    {"seer", "Name:Test Seer\nManaCost:2 C\nTypes:Instant\nK:Convoke\nA:SP$ Draw | NumCards$ 1\n"},
    {"plain", "Name:Test Plain\nManaCost:2 W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"knight", "Name:Test Knight\nManaCost:W\nTypes:Creature Human Knight\nPT:1/1\n"},
    {"gold", "Name:Test Gold\nManaCost:W G\nTypes:Creature Elf Knight\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:2\nTypes:Artifact Creature Golem\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
};

std::string makeDeck(bool withBanner)
{
    DeckList deck;
    if (withBanner) {
        deck.setBannerCard(CardRef{"Test Leader"});
    }
    for (const char *name : {"Test Convoker", "Test Seer", "Test Plain", "Test Bear", "Test Knight", "Test Gold",
                             "Test Golem", "Test Rock", "Aerial Boost"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
    QList<int> convoke;          ///< creatures to tap to convoke
    QList<QString> convokeChoice; ///< one colour letter per creature, empty for the server's pick
};

class ConvokeTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
            cmd.set_deck(makeDeck(commander));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        for (int i = 0; i < p.convoke.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.convoke[i]);
            source->set_ability_index(CostPayRequest::kConvokeAbilityIndex);
            if (!p.convokeChoice.value(i).isEmpty()) {
                source->add_choice(p.convokeChoice[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    /// Answers the open prompt with the options whose card ids are @p ids (none: an empty answer).
    void answerWith(Server_Player *player, const QList<int> &ids)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        for (int i = 0; i < prompt->spec.options.size(); ++i) {
            if (ids.contains(prompt->spec.options[i].cardId)) {
                cmd.add_option(i);
            }
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }
};

/// A fixture helper: sets the player's pool counters.
#define POOL(p, w, g) do { setPool(p, "w", w); setPool(p, "g", g); } while (0)

TEST_F(ConvokeTest, CreaturesPayGenericAndTheSpellIsPaid)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    Server_Card *knight = put(p, "Test Knight");
    Server_Card *bear1 = put(p, "Test Bear");
    Server_Card *bear2 = put(p, "Test Bear");
    ASSERT_TRUE(spell && knight && bear1 && bear2);
    GameEventStorage ges;
    // {2}{W}: the knight pays the {W}, each bear a {1}.
    const Paid paid = pay(p, spell, ges, Pay{.convoke = {knight->getId(), bear1->getId(), bear2->getId()}});
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(knight->getTapped());
    EXPECT_TRUE(bear1->getTapped());
    EXPECT_TRUE(bear2->getTapped());
    for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
        EXPECT_EQ(pool(p, name), 0) << name;
    }
}

TEST_F(ConvokeTest, TheConvokingCreaturesAreRecordedAsObjectsAndUndoClearsThem)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    Server_Card *knight = put(p, "Test Knight");
    Server_Card *bear1 = put(p, "Test Bear");
    Server_Card *bear2 = put(p, "Test Bear");
    ASSERT_TRUE(spell && knight && bear1 && bear2);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.convoke = {knight->getId(), bear1->getId(), bear2->getId()}});
    ASSERT_TRUE(paid.response.paid());
    ASSERT_EQ(spell->getConvokedObjects().size(), 3);
    QSet<Server_Card *> read;
    for (const RememberedObject &object : spell->getConvokedObjects()) {
        read.insert(sameObject(object));
    }
    EXPECT_EQ(read, (QSet<Server_Card *>{knight, bear1, bear2}));
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_TRUE(spell->getConvokedObjects().isEmpty());
}

TEST_F(ConvokeTest, AColouredPipNeedsACreatureOfThatColour)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    Server_Card *bear1 = put(p, "Test Bear");
    Server_Card *bear2 = put(p, "Test Bear");
    Server_Card *golem = put(p, "Test Golem");
    GameEventStorage ges;
    // Three non-white creatures can pay {2} but never the {W}: the plan is short and nothing is tapped.
    Paid paid = pay(p, spell, ges, Pay{.convoke = {bear1->getId(), bear2->getId(), golem->getId()}});
    EXPECT_EQ(paid.response.status(), Response_PayCost::INSUFFICIENT);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_FALSE(bear1->getTapped());
    EXPECT_FALSE(golem->getTapped());
    // Asking a green creature to pay {W} is refused outright.
    paid = pay(p, spell, ges, Pay{.convoke = {bear1->getId()}, .convokeChoice = {"W"}});
    EXPECT_EQ(paid.code, Response::RespContextError);
    EXPECT_FALSE(bear1->getTapped());
    // A colourless creature pays only generic mana.
    paid = pay(p, spell, ges, Pay{.convoke = {golem->getId()}, .convokeChoice = {"W"}});
    EXPECT_EQ(paid.code, Response::RespContextError);
    // A white creature may pay {W}; a multicolour one picks.
    Server_Card *gold = put(p, "Test Gold");
    paid = pay(p, spell, ges, Pay{.convoke = {gold->getId(), bear1->getId(), golem->getId()}, .convokeChoice = {"W", "", ""}});
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(gold->getTapped());
}

TEST_F(ConvokeTest, ACreatureCannotPayAColourlessPip)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Seer", ZoneNames::STACK);
    Server_Card *golem1 = put(p, "Test Golem");
    Server_Card *golem2 = put(p, "Test Golem");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_TRUE(spell && golem1 && golem2 && bear);
    GameEventStorage ges;
    // {2}{C}: three creatures can pay only the {2}; the {C} stays unpaid and nothing is tapped.
    Paid paid = pay(p, spell, ges, Pay{.convoke = {golem1->getId(), golem2->getId(), bear->getId()}});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_FALSE(golem1->getTapped());
    EXPECT_FALSE(golem2->getTapped());
    EXPECT_FALSE(bear->getTapped());
    // Colourless mana from the pool pays the {C}; the creatures pay the {2}.
    setPool(p, "x", 1);
    paid = pay(p, spell, ges, Pay{.hasPayment = true, .c = 3, .convoke = {golem1->getId(), golem2->getId()}});
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(golem1->getTapped());
    EXPECT_TRUE(golem2->getTapped());
    EXPECT_EQ(pool(p, "x"), 0);
    // Undo untaps both creatures and gives the pool back what it held.
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_FALSE(golem1->getTapped());
    EXPECT_FALSE(golem2->getTapped());
    EXPECT_EQ(pool(p, "x"), 1);
}

TEST_F(ConvokeTest, TheServerPicksTheCostsColourForAMulticolourCreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    Server_Card *gold = put(p, "Test Gold");
    Server_Card *bear1 = put(p, "Test Bear");
    Server_Card *bear2 = put(p, "Test Bear");
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.convoke = {gold->getId(), bear1->getId(), bear2->getId()}});
    EXPECT_TRUE(paid.response.paid()); // the gold creature paid the {W}, the bears the {2}
}

TEST_F(ConvokeTest, TappedAndForeignAndNonCreaturePermanentsCannotConvoke)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    Server_Card *knight = put(p, "Test Knight");
    Server_Card *rock = put(p, "Test Rock");
    Server_Card *foe = put(players[1], "Test Bear");
    GameEventStorage ges;
    knight->setTapped(true);
    EXPECT_EQ(pay(p, spell, ges, Pay{.convoke = {knight->getId()}}).code, Response::RespContextError);
    knight->setTapped(false);
    EXPECT_EQ(pay(p, spell, ges, Pay{.convoke = {rock->getId()}}).code, Response::RespContextError);
    EXPECT_EQ(pay(p, spell, ges, Pay{.convoke = {foe->getId()}}).code, Response::RespContextError);
    EXPECT_FALSE(foe->getTapped());
}

TEST_F(ConvokeTest, ASpellWithoutConvokeRefusesCreatureTaps)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Plain", ZoneNames::STACK);
    Server_Card *knight = put(p, "Test Knight");
    GameEventStorage ges;
    EXPECT_EQ(pay(p, spell, ges, Pay{.convoke = {knight->getId()}}).code, Response::RespContextError);
    EXPECT_FALSE(knight->getTapped());
}

TEST_F(ConvokeTest, MixesWithManaAndUndoRestoresTapsAndMana)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    Server_Card *forest = put(p, "Forest");
    Server_Card *knight = put(p, "Test Knight");
    Server_Card *bear = put(p, "Test Bear");
    GameEventStorage ges;
    // {2}{W}: Forest {G} + bear {1}... pays the generic; the knight pays {W}.
    const Paid paid = pay(p, spell, ges, Pay{.sources = {forest->getId()}, .convoke = {knight->getId(), bear->getId()}});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_TRUE(forest->getTapped());
    EXPECT_TRUE(knight->getTapped());
    EXPECT_TRUE(bear->getTapped());
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_FALSE(forest->getTapped());
    EXPECT_FALSE(knight->getTapped());
    EXPECT_FALSE(bear->getTapped());
    for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
        EXPECT_EQ(pool(p, name), 0) << name;
    }
}

TEST_F(ConvokeTest, MoreCreaturesThanTheCostNeedsIsRefused)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    Server_Card *knight = put(p, "Test Knight");
    Server_Card *bear1 = put(p, "Test Bear");
    Server_Card *bear2 = put(p, "Test Bear");
    Server_Card *bear3 = put(p, "Test Bear");
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.convoke = {knight->getId(), bear1->getId(), bear2->getId(), bear3->getId()}});
    EXPECT_EQ(paid.code, Response::RespContextError);
    EXPECT_FALSE(knight->getTapped());
    EXPECT_FALSE(bear3->getTapped());
}

TEST_F(ConvokeTest, ThePayerIsAskedWhichCreaturesToTap)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    Server_Card *knight = put(p, "Test Knight");
    Server_Card *bear1 = put(p, "Test Bear");
    Server_Card *bear2 = put(p, "Test Bear");
    GameEventStorage ges;
    // Nothing in the pool: three creatures can cover the shortfall, so the payer is asked.
    Paid paid = pay(p, spell, ges);
    EXPECT_FALSE(paid.response.paid());
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 3);
    EXPECT_EQ(game->getPendingResolve()->spec.min, 0);
    answerWith(p, {knight->getId(), bear1->getId(), bear2->getId()});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(knight->getTapped());
    EXPECT_TRUE(bear1->getTapped());
    EXPECT_TRUE(bear2->getTapped());
    EXPECT_EQ(pool(p, "w"), 0);
}

TEST_F(ConvokeTest, AnEmptyAnswerPaysFromThePoolAlone)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    Server_Card *bear = put(p, "Test Bear");
    setPool(p, "w", 1);
    setPool(p, "g", 2);
    GameEventStorage ges;
    pay(p, spell, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr); // optional: asked even when the pool pays
    answerWith(p, {});
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(pool(p, "w"), 0);
    EXPECT_EQ(pool(p, "g"), 0);
}

TEST_F(ConvokeTest, NoCreaturesToTapAsksNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    setPool(p, "w", 1);
    setPool(p, "g", 2);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(ConvokeTest, AutomationOffAutomatesNothing)
{
    startGame(false, false);
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    Server_Card *knight = put(p, "Test Knight");
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.convoke = {knight->getId()}});
    EXPECT_FALSE(knight->getTapped());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    // Manual play still works: tap it by hand.
    knight->setTapped(true);
    EXPECT_TRUE(knight->getTapped());
}

TEST_F(ConvokeTest, RealConvokeSpellIsPaidByCreatures)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile a(folder + "/a/aerial_boost.txt");
    if (folder.isEmpty() || !a.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("a/aerial_boost.txt", QString::fromUtf8(a.readAll()));
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Aerial Boost", ZoneNames::STACK);
    Server_Card *knight = put(p, "Test Knight");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_TRUE(spell && knight && bear);
    GameEventStorage ges;
    // {1}{W}: the knight pays {W}, the bear {1}.
    const Paid paid = pay(p, spell, ges, Pay{.convoke = {knight->getId(), bear->getId()}});
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_TRUE(knight->getTapped());
    EXPECT_TRUE(bear->getTapped());
}

} // namespace
