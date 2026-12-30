/** @file t8_kw_chorus_extra_cost_counters_test.cpp
 *  @brief KW-CHORUS: a battlefield static "as an additional cost to cast creature spells, you may pay any amount of
 *         mana; that creature enters with that many +1/+1 counters". Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cast_number.h>
#include <libcockatrice/rules/keyword_automation.h>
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

// Made-up cards: a Chorus of the Conclave look-alike, a creature and a non-creature spell.
const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"chorus", "Name:Test Chorus\nManaCost:2\nTypes:Legendary Creature Dryad\nPT:3/8\n"
               "K:As an additional cost to cast creature spells, you may pay any amount of mana. If you do, that "
               "creature enters with that many additional +1/+1 counters on it.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"idol", "Name:Test Idol\nManaCost:2\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Chorus", "Test Bear", "Test Bear", "Test Idol"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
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
    int kicks = -1; ///< times kicked; negative sends none
    bool buyback = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class TChorusTest : public ::testing::Test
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
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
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
        if (p.kicks >= 0) {
            cmd.set_kicks(p.kicks);
        }
        if (p.buyback) {
            cmd.set_buyback(true);
        }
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
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static bool hasOfferedTrigger(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return true;
            }
        }
        return false;
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    /// Casts @p name (hand to stack) and runs the cast-time questions, as the command processor does after a move.
    Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_Card *held = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                held = card;
            }
        }
        if (!held) {
            held = put(player, name, ZoneNames::HAND);
        }
        if (!held) {
            return nullptr;
        }
        CardToMove toStack;
        toStack.set_card_id(held->getId());
        GameEventStorage ges;
        EXPECT_EQ(
            player->moveCard(ges, zone(player, ZoneNames::HAND), {&toStack}, zone(player, ZoneNames::STACK), 0, 0),
            Response::RespOk);
        game->openCastChoices(ges);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    /// Answers a pick-one question with option @p index.
    Response::ResponseCode pick(Server_Player *player, int index)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(game->getPendingResolve() ? game->getPendingResolve()->promptId : 0);
        cmd.add_option(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Answers a "how many" question with @p amount.
    Response::ResponseCode amount(Server_Player *player, int amount)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(game->getPendingResolve() ? game->getPendingResolve()->promptId : 0);
        cmd.add_amount(amount);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// The card called @p name on the stack other than @p except, or nullptr.
    static Server_Card *onStack(Server_Player *player, const QString &name, const Server_Card *except = nullptr)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card != except && card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static int countOf(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }
};

TEST_F(TChorusTest, ChorusKeywordIsReadByTheRules)
{
    rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[1][1]));
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    EXPECT_TRUE(rules::keywordGaps(script.faces[0], support).isEmpty());
}

TEST_F(TChorusTest, AskedHowMuchIsPaidChargedAndTheCreatureEntersWithThatManyCounters)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Chorus");
    Server_Card *spell = cast(p, "Test Bear");
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);
    ASSERT_EQ(amount(p, 2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    setPool(p, "g", 4);
    GameEventStorage paying;
    const Paid paid = pay(p, spell, paying);
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(pool(p, "g"), 0) << "{1}{G} plus two extra";

    GameEventStorage resolved;
    ASSERT_EQ(resolve(p, spell, resolved), Response::RespOk);
    Server_Card *bear = nullptr;
    for (Server_Card *card : zone(p, ZoneNames::TABLE)->getCards()) {
        bear = card->getName() == "Test Bear" ? card : bear;
    }
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("P1P1")), 2);
}

TEST_F(TChorusTest, PayingNothingAddsNoCounters)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Chorus");
    Server_Card *spell = cast(p, "Test Bear");
    ASSERT_EQ(amount(p, 0), Response::RespOk);
    setPool(p, "g", 4);
    GameEventStorage paying;
    ASSERT_TRUE(pay(p, spell, paying).response.paid());
    EXPECT_EQ(pool(p, "g"), 2);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(p, spell, resolved), Response::RespOk);
    for (Server_Card *card : zone(p, ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Bear") {
            EXPECT_EQ(card->getCounter(card->counterIdForType("P1P1")), 0);
        }
    }
}

TEST_F(TChorusTest, NothingIsAskedForANonCreatureSpellOrWithoutChorus)
{
    startGame();
    Server_Player *p = players[0];
    cast(p, "Test Bear");
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no Chorus on the battlefield";
    Server_Player *q = players[1];
    put(q, "Test Chorus");
    Server_Card *idol = cast(p, "Test Idol");
    ASSERT_NE(idol, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "an artifact spell";
}

TEST_F(TChorusTest, AnOpponentsChorusDoesNotLetYouPayTheExtraCost)
{
    startGame();
    put(players[1], "Test Chorus");
    Server_Card *spell = cast(players[0], "Test Bear");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "only the caster's own Chorus offers the extra cost";
}

} // namespace
