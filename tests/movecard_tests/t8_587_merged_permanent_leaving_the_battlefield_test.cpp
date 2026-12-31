/** @file t8_587_merged_permanent_leaving_the_battlefield_test.cpp
 *  @brief KW-MUTATE (CR 730.3): a merged permanent that leaves the battlefield puts every component into the
 *         same zone as its own card; undoing the leave merges them back. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_support_card_snapshot.h"
#include "game/game_config.h"
#include "game/server_abstract_player.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
    {"flicker", "Name:Test Flicker\nManaCost:U\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ Creature | "
                "Origin$ Battlefield | Destination$ Exile | RememberChanged$ True\n"},
    {"mutator",
     "Name:Test Mutator\nManaCost:3 G G\nTypes:Creature Beast\nPT:4/4\nK:Mutate:2 G\n"
     "T:Mode$ Mutates | ValidCard$ Card.Self | Execute$ TrigMut\nSVar:TrigMut:DB$ GainLife | LifeAmount$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Host", "Test Human", "Test Changeling", "Test Shroud", "Test Mutator", "Test Flicker"}) {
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

class T8587LeavingTest : public ::testing::Test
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

/// Merges a fresh "Test Mutator" over @p host through the resolver and returns it.
#define MERGE(host, p)                                                                                                 \
    Server_Card *host = put(p, "Test Host");                                                                           \
    ASSERT_NE(host, nullptr);                                                                                          \
    {                                                                                                                  \
        CAST_MUTATE(mutator, p, host);                                                                                 \
        GameEventStorage mergeGes;                                                                                     \
        ASSERT_EQ(resolve(p, mutator, mergeGes), Response::RespOk);                                                    \
        answer(p, 0);                                                                                                  \
        ASSERT_TRUE(host->isMerged());                                                                                 \
    }

static int countNamed(Server_CardZone *z, const char *name)
{
    int n = 0;
    for (const Server_Card *c : z->getCards()) {
        n += c->getName() == QLatin1String(name);
    }
    return n;
}

TEST_F(T8587LeavingTest, ADestroyedMergedPermanentPutsEveryComponentInTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);
    move(p, host, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(countNamed(zone(p, ZoneNames::GRAVE), "Test Host"), 1);
    EXPECT_EQ(countNamed(zone(p, ZoneNames::GRAVE), "Test Mutator"), 1);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 2);
    EXPECT_FALSE(host->isMerged());
}

TEST_F(T8587LeavingTest, ABouncedMergedPermanentReturnsEveryComponentToHand)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);
    const int before = handSize(p);
    move(p, host, ZoneNames::TABLE, ZoneNames::HAND);
    EXPECT_EQ(handSize(p), before + 2);
    EXPECT_EQ(countNamed(zone(p, ZoneNames::HAND), "Test Mutator") >= 1, true);
}

TEST_F(T8587LeavingTest, AnExiledMergedPermanentExilesEveryComponent)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);
    move(p, host, ZoneNames::TABLE, ZoneNames::EXILE);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 2);
}

TEST_F(T8587LeavingTest, AMergedPermanentSwitchingControllerStaysMerged)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);
    move(p, host, ZoneNames::TABLE, ZoneNames::TABLE);
    EXPECT_TRUE(host->isMerged());
}

TEST_F(T8587LeavingTest, UndoingTheLeaveMergesTheComponentsBack)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);
    const int top = host->getMergedTop();
    Server_Card *mutatorBefore = host->getMergedCards().first();
    const int mutatorId = mutatorBefore->getId();
    move(p, host, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 2);
    // The leave is undone the way every automated leave is: the card goes back and its snapshot is restored.
    GameEventStorage ges;
    CardToMove back;
    back.set_card_id(host->getId());
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::GRAVE), {&back}, zone(p, ZoneNames::TABLE), 0, 0), Response::RespOk);
    effectsupport::restoreCardState(p, ZoneNames::TABLE, host, effectsupport::snapshotCard(host, 0, 0), ges);
    EXPECT_TRUE(host->isMerged());
    EXPECT_EQ(host->getMergedTop(), top);
    EXPECT_EQ(host->getMergedCards().first()->getId(), mutatorId);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(T8587LeavingTest, ATuckedMergedPermanentKeepsTheHostAtTheBottomWithItsComponentsAbove)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);
    Server_CardZone *deck = zone(p, ZoneNames::DECK);
    const int before = deck->getCards().size();
    CardToMove tuck;
    tuck.set_card_id(host->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::TABLE), {&tuck}, deck, -1, 0), Response::RespOk);
    ASSERT_EQ(deck->getCards().size(), before + 2);
    EXPECT_EQ(deck->getCards().last(), host) << "undoing the leave looks for the host at the bottom";
    EXPECT_EQ(deck->getCards().at(before)->getName(), QLatin1String("Test Mutator"));
}

TEST_F(T8587LeavingTest, UndoingATuckToTheLibraryMergesTheComponentsBack)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);
    Server_CardZone *deck = zone(p, ZoneNames::DECK);
    const int before = deck->getCards().size();
    CardToMove tuck;
    tuck.set_card_id(host->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::TABLE), {&tuck}, deck, -1, 0), Response::RespOk);
    ASSERT_EQ(deck->getCards().size(), before + 2);
    CardToMove back;
    back.set_card_id(deck->getCards().indexOf(host)); // a hidden zone is addressed by position
    ASSERT_EQ(p->moveCard(ges, deck, {&back}, zone(p, ZoneNames::TABLE), 0, 0), Response::RespOk);
    effectsupport::restoreCardState(p, ZoneNames::TABLE, host, effectsupport::snapshotCard(host, 0, 0), ges);
    EXPECT_TRUE(host->isMerged());
    EXPECT_EQ(deck->getCards().size(), before);
}

TEST_F(T8587LeavingTest, AMergedPermanentOnAnEmptyLibraryKeepsTheHostOnTop)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);
    Server_CardZone *deck = zone(p, ZoneNames::DECK);
    while (!deck->getCards().isEmpty()) {
        CardToMove away;
        away.set_card_id(0);
        GameEventStorage ges;
        ASSERT_EQ(p->moveCard(ges, deck, {&away}, zone(p, ZoneNames::EXILE), 0, 0), Response::RespOk);
    }
    CardToMove put;
    put.set_card_id(host->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::TABLE), {&put}, deck, 0, 0), Response::RespOk);
    ASSERT_EQ(deck->getCards().size(), 2);
    EXPECT_EQ(deck->getCards().first(), host);
}

TEST_F(T8587LeavingTest, ACopyComponentCeasesToExistWhenTheMergedPermanentLeaves)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);
    host->getMergedCards().first()->setDestroyOnZoneChange(true);
    move(p, host, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(countNamed(zone(p, ZoneNames::GRAVE), "Test Host"), 1);
}

TEST_F(T8587LeavingTest, ReanimatingTheHostLaterDoesNotMergeAgain)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);
    move(p, host, ZoneNames::TABLE, ZoneNames::GRAVE);
    move(p, host, ZoneNames::GRAVE, ZoneNames::TABLE);
    GameEventStorage ges;
    effectsupport::restoreCardState(p, ZoneNames::TABLE, host, effectsupport::snapshotCard(host, 0, 0), ges);
    EXPECT_TRUE(host->isMerged()) << "restoring right after the leave is the undo";
    // A second, unrelated leave and return, then a restore: the record is gone.
    move(p, host, ZoneNames::TABLE, ZoneNames::GRAVE);
    move(p, host, ZoneNames::GRAVE, ZoneNames::TABLE);
    move(p, host, ZoneNames::TABLE, ZoneNames::HAND);
    move(p, host, ZoneNames::HAND, ZoneNames::TABLE);
    effectsupport::restoreCardState(p, ZoneNames::TABLE, host, effectsupport::snapshotCard(host, 0, 0), ges);
    EXPECT_FALSE(host->isMerged());
}

} // namespace

TEST_F(T8587LeavingTest, UndoingAHandMoveOfAMergedPermanentKeepsEveryComponent)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);

    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(p->getPlayerId());
    move->set_start_zone(ZoneNames::TABLE);
    move->set_target_player_id(p->getPlayerId());
    move->set_target_zone(ZoneNames::HAND);
    move->mutable_cards_to_move()->add_card()->set_card_id(host->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const int before = handSize(p);
    ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
    ASSERT_EQ(handSize(p), before + 2);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    EXPECT_EQ(handSize(p), before);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().first(), host);
    ASSERT_EQ(host->getMergedCards().size(), 1);
    EXPECT_EQ(host->getMergedCards().first()->getName(), QStringLiteral("Test Mutator"));
}

TEST_F(T8587LeavingTest, ACommanderMergedIntoAPermanentIsOfferedTheCommandZoneWhenItLeaves)
{
    startGame(true);
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Host");
    ASSERT_NE(host, nullptr);
    CAST_MUTATE(mutator, p, host);
    p->registerCommander(mutator, nullptr, false);
    GameEventStorage mergeGes;
    ASSERT_EQ(resolve(p, mutator, mergeGes), Response::RespOk);
    answer(p, 0);
    ASSERT_TRUE(host->isMerged());

    CardToMove cardToMove;
    cardToMove.set_card_id(host->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::TABLE), {&cardToMove}, zone(p, ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    QList<Event_GameLogNotice> notices;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::COMMANDER_ZONE_CHANGE) {
            notices.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices.first().card_name(), "Test Mutator");
    EXPECT_EQ(notices.first().card_id(), mutator->getId());
}

TEST_F(T8587LeavingTest, ARememberedMoveOfAMergedPermanentStaysManual)
{
    startGame();
    Server_Player *p = players[0];
    MERGE(host, p);
    CAST(flicker, "Test Flicker", p);
    p->addArrow(new Server_Arrow(game->generateArrowId(), flicker, host, color(), 3, 3));
    GameEventStorage ges;
    resolve(p, flicker, ges);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(host->isMerged());
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 0);
    bool refused = false;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        refused = refused || gap.detail.contains(QLatin1String("merged permanent this effect may bring back"));
    }
    EXPECT_TRUE(refused);
}
