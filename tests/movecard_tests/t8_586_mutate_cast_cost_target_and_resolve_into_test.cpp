/** @file t8_586_mutate_cast_cost_target_and_resolve_into_test.cpp
 *  @brief KW-MUTATE: `K:Mutate:<cost>` is an alternative cost; the spell's target is its arrow; on resolve it merges
 *         into a non-Human creature its caster owns (over or under) instead of entering, or enters when the target
 *         is illegal. One undo takes the whole resolve back. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abstract_player.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_arrow.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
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
    {"host", "Name:Test Host\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Flying\n"},
    {"human", "Name:Test Human\nManaCost:1 W\nTypes:Creature Human Soldier\nPT:2/2\n"},
    {"changeling", "Name:Test Changeling\nManaCost:1 G\nTypes:Creature Shapeshifter\nPT:2/2\nK:Changeling\n"},
    {"shroud", "Name:Test Shroud\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Shroud\n"},
    {"mutator",
     "Name:Test Mutator\nManaCost:3 G G\nTypes:Creature Beast\nPT:4/4\nK:Mutate:2 G\n"
     "T:Mode$ Mutates | ValidCard$ Card.Self | Execute$ TrigMut\nSVar:TrigMut:DB$ GainLife | LifeAmount$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Host", "Test Human", "Test Changeling", "Test Shroud", "Test Mutator"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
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
    bool alt = false;
    bool buyback = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class T8586MutateTest : public ::testing::Test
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
        serverrules::setMutateLeavingSupportedForTest(true);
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
        if (p.alt) {
            cmd.set_alt_cost(true);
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

    /// Moves every card called @p name out of the hand of @p player into the library.
    static void emptyHandOf(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                move(player, card, ZoneNames::HAND, ZoneNames::DECK);
            }
        }
    }

    /// Answers the open prompt with option @p index, or cancels it when negative.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd.set_cancel(true);
        } else {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

/// Casts @p name onto the stack and returns the spell.
#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

static QList<Server_Card *> offers(Server_Player *player)
{
    QList<Server_Card *> result;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            result.append(card);
        }
    }
    return result;
}

/// Puts "Test Mutator" on the stack marked as cast for its mutate cost (paying it is refused until a merged card can
/// leave with its host, see MutatePaymentIsRefusedUntilTheMergedCardCanLeaveWithItsHost), drawing an arrow from it to
/// @p target when one is given.
#define CAST_MUTATE(spell, p, target)                                                                                  \
    CAST(spell, "Test Mutator", p);                                                                                    \
    spell->setMutateCast(true);                                                                                        \
    if (Server_Card *aimed = (target)) {                                                                               \
        p->addArrow(new Server_Arrow(game->generateArrowId(), spell, aimed, color(), 3, 3));                           \
    }

/// Checks every arrow of every player: its start card has a zone, and the info the game state sends can be built.
/// Returns how many start at @p startedBy.
static int arrowsInGameState(Server_Game *game, const Server_Card *startedBy = nullptr)
{
    int startingAtIt = 0;
    for (Server_AbstractPlayer *player : game->getPlayers().values()) {
        for (Server_Arrow *arrow : player->getArrows()) {
            EXPECT_NE(arrow->getStartCard()->getZone(), nullptr) << "an arrow starts at a card in no zone";
            ServerInfo_Arrow info;
            arrow->getInfo(&info);
            if (arrow->getStartCard() == startedBy) {
                ++startingAtIt;
            }
        }
    }
    return startingAtIt;
}

TEST_F(T8586MutateTest, MutatePaymentIsRefusedWhileTheLeavingSplitIsTurnedOff)
{
    serverrules::setMutateLeavingSupportedForTest(false);
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Host");
    ASSERT_NE(host, nullptr);
    CAST(spell, "Test Mutator", p);
    setPool(p, "g", 4);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_FALSE(spell->isMutateCast());
    EXPECT_EQ(pool(p, "g"), 4) << "nothing was spent";
}

TEST_F(T8586MutateTest, PayingTheMutateCostMarksTheSpellAndUndoingThePaymentClearsIt)
{
    serverrules::setMutateLeavingSupportedForTest(true);
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Host");
    ASSERT_NE(host, nullptr);
    CAST(spell, "Test Mutator", p);
    setPool(p, "g", 4);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.alt = true});
    ASSERT_TRUE(paid.response.paid());
    EXPECT_TRUE(spell->isMutateCast());
    EXPECT_LT(pool(p, "g"), 4);
    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_FALSE(spell->isMutateCast());
    EXPECT_EQ(pool(p, "g"), 4);
}

TEST_F(T8586MutateTest, ATargetTheServerCannotMergeRefusesTheResolveInsteadOfEntering)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Host");
    ASSERT_NE(host, nullptr);
    host->setFaceDown(true);
    CAST_MUTATE(spell, p, host);
    GameEventStorage ges;
    EXPECT_NE(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_NE(zone(p, ZoneNames::STACK)->getCard(spell->getId()), nullptr);
}

TEST_F(T8586MutateTest, TheSpellsArrowIsGoneAfterTheMergeAndUndoDrawsItAgain)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Host");
    ASSERT_NE(host, nullptr);
    CAST_MUTATE(spell, p, host);
    const int spellId = spell->getId();
    EXPECT_EQ(arrowsInGameState(game, spell), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    answer(p, 0);
    ASSERT_TRUE(host->isMerged());
    EXPECT_TRUE(p->getArrows().isEmpty()) << "no arrow from or to the merged card is left";
    arrowsInGameState(game);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    Server_Card *back = zone(p, ZoneNames::STACK)->getCard(spellId);
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(arrowsInGameState(game, back), 1) << "the target arrow is drawn again";
}

TEST_F(T8586MutateTest, ResolvingOverMergesIntoTheTargetAndOffersTheMutatesTrigger)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Host");
    ASSERT_NE(host, nullptr);
    CAST_MUTATE(spell, p, host);
    const int spellId = spell->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "over or under is asked";
    answer(p, 0);
    EXPECT_TRUE(host->isMerged());
    EXPECT_EQ(host->getMergedTop(), 1);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCard(spellId), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1) << "the spell did not enter on its own";
    EXPECT_EQ(host->getAnnotation(), QStringLiteral("Mutated: Test Mutator over Test Host"));
    {
        GameEventStorage offerGes;
        game->offerTriggers(offerGes);
    }
    EXPECT_FALSE(offers(p).isEmpty()) << "the Mutates trigger is offered";
}

TEST_F(T8586MutateTest, ResolvingUnderKeepsTheHostOnTop)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Host");
    ASSERT_NE(host, nullptr);
    CAST_MUTATE(spell, p, host);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    answer(p, 1);
    EXPECT_TRUE(host->isMerged());
    EXPECT_EQ(host->getMergedTop(), 0);
}

TEST_F(T8586MutateTest, UndoOfTheResolveSeparatesTheCardsAndPutsTheSpellBackOnTheStack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Host");
    ASSERT_NE(host, nullptr);
    CAST_MUTATE(spell, p, host);
    const int spellId = spell->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    answer(p, 0);
    ASSERT_TRUE(host->isMerged());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    EXPECT_FALSE(host->isMerged());
    EXPECT_EQ(host->getMergedTop(), 0);
    EXPECT_TRUE(host->getAnnotation().isEmpty());
    Server_Card *back = zone(p, ZoneNames::STACK)->getCard(spellId);
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back->getName(), QStringLiteral("Test Mutator"));
    EXPECT_TRUE(back->isMutateCast()) << "the cast state comes back with the spell";
}

TEST_F(T8586MutateTest, AHumanTargetIsIllegalSoTheSpellEntersAsACreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *human = put(p, "Test Human");
    ASSERT_NE(human, nullptr);
    CAST_MUTATE(spell, p, human);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_FALSE(human->isMerged());
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 2) << "it entered on its own (CR 702.140b)";
}

TEST_F(T8586MutateTest, WithoutATargetTheSpellEntersAsACreature)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Host");
    CAST_MUTATE(spell, p, static_cast<Server_Card *>(nullptr));
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(T8586MutateTest, ACreatureTheCasterDoesNotOwnIsNotLegal)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *theirs = put(players[1], "Test Host");
    ASSERT_NE(theirs, nullptr);
    CAST_MUTATE(spell, p, theirs);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_FALSE(theirs->isMerged());
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(T8586MutateTest, AChangelingTargetIsHumanSoTheSpellEntersAsACreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *changeling = put(p, "Test Changeling");
    ASSERT_NE(changeling, nullptr);
    CAST_MUTATE(spell, p, changeling);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_FALSE(changeling->isMerged());
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 2) << "Changeling is every creature type, Human too";
}

TEST_F(T8586MutateTest, AShroudTargetIsIllegalSoTheSpellEntersAsACreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *shrouded = put(p, "Test Shroud");
    ASSERT_NE(shrouded, nullptr);
    CAST_MUTATE(spell, p, shrouded);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_FALSE(shrouded->isMerged());
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(T8586MutateTest, APhasedOutTargetIsIllegalSoTheSpellEntersAsACreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Host");
    ASSERT_NE(host, nullptr);
    CAST_MUTATE(spell, p, host);
    host->setPhasedOut(true);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_FALSE(host->isMerged());
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 2);
}

} // namespace
