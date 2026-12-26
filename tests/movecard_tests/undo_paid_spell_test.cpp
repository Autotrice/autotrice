/** @file undo_paid_spell_test.cpp
 *  @brief #3746: the undo of a cast takes its payment back too, or changes nothing. Made-up cards.
 */

#include "game/game_config.h"
#include "game/rewind_vote.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/undo_entries.h"
#include "game_state_dump.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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

const std::pair<const char *, const char *> kScripts[] = {
    {"grove", "Name:Test Grove\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"sprout", "Name:Test Sprout\nManaCost:G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"bloom", "Name:Test Bloom\nManaCost:X G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ X\nSVar:X:Count$xPaid\n"},
    {"growth", "Name:Test Growth\nManaCost:1 G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"reducer", "Name:Test Reducer\nManaCost:1\nTypes:Artifact\n"
                "S:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"gem", "Name:Test Gem\nTypes:Artifact Treasure\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ G\n"},
    {"engine", "Name:Test Engine\nManaCost:2\nTypes:Artifact\nA:AB$ GainLife | Cost$ G | LifeAmount$ 1\n"},
    {"leader", "Name:Test Leader\nManaCost:G\nTypes:Legendary Creature Human\nPT:2/2\n"},
};

std::string makeDeck(bool commander)
{
    DeckList deck;
    if (commander) {
        deck.setBannerCard(CardRef{"Test Leader"});
    }
    for (const char *name :
         {"Test Sprout", "Test Bloom", "Test Growth", "Test Reducer", "Test Gem", "Test Engine", "Test Leader"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 60; ++i) {
        deck.addCard("Test Grove", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UndoPaidSpellTest : public ::testing::Test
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

    static Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode
    cast(Server_Player *player, const Server_Card *card, const char *from = ZoneNames::HAND)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(from);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return run(player, command);
    }

    static Response::ResponseCode tap(Server_Player *player, const Server_Card *land)
    {
        GameCommand command;
        auto *tapped = command.MutableExtension(Command_TapForMana::ext);
        tapped->set_card_id(land->getId());
        tapped->set_ability_index(0);
        return run(player, command);
    }

    static Response::ResponseCode
    pay(Server_Player *player, const Server_Card *spell, const QList<const Server_Card *> &sources = {}, int x = -1)
    {
        GameCommand command;
        auto *payment = command.MutableExtension(Command_PayCost::ext);
        payment->set_card_id(spell->getId());
        for (const Server_Card *source : sources) {
            payment->add_sources()->set_card_id(source->getId());
        }
        if (x >= 0) {
            payment->set_x(x);
        }
        return run(player, command);
    }

    static Response::ResponseCode activate(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *activated = command.MutableExtension(Command_ActivateAbility::ext);
        activated->set_card_id(card->getId());
        activated->set_ability_index(0);
        activated->set_pay_cost(true);
        return run(player, command);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return run(player, command);
    }

    static Response::ResponseCode undo(Server_Player *player, int toId = -1)
    {
        GameCommand command;
        auto *undone = command.MutableExtension(Command_UndoResolve::ext);
        if (toId >= 0) {
            undone->set_to_record_id(toId);
        }
        return run(player, command);
    }

    static Response::ResponseCode undoMana(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return run(player, command);
    }

    static int green(const Server_Player *player)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == QLatin1String("g")) {
                return counter->getCount();
            }
        }
        return -1;
    }

    static bool isIn(Server_Player *player, const char *name, Server_Card *card)
    {
        return zone(player, name)->getCards().contains(card);
    }

    QStringList dump() const
    {
        return gamedump::dumpState(game);
    }

    void expectSame(const QStringList &want) const
    {
        EXPECT_TRUE(dump() == want) << gamedump::firstDifference(want, dump()).toStdString();
    }

    Server_Player *active() const
    {
        return players[game->getActivePlayer()];
    }
};

/// #3746: the mana was tapped before the cast, so it is back in the pool, and Undo mana goes on from there.
TEST_F(UndoPaidSpellTest, UndoOfACastGivesTheManaBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout), Response::RespOk);
    ASSERT_EQ(green(p), 0);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, sprout));
    EXPECT_EQ(green(p), 1);
    expectSame(tapped);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    expectSame(start);
}

/// The payment tapped the lands itself.
TEST_F(UndoPaidSpellTest, UndoOfACastUntapsTheSourcesOfItsPayment)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    ASSERT_TRUE(grove->getTapped());

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_FALSE(grove->getTapped());
    expectSame(start);
}

/// Paid by hand: the change of the pool is an action with an entry of its own.
TEST_F(UndoPaidSpellTest, ManaTakenOutOfThePoolByHandComesBackWithItsOwnUndo)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    int id = -1;
    for (const Server_Counter *counter : p->getCounters()) {
        id = counter->getName() == QLatin1String("g") ? counter->getId() : id;
    }
    GameCommand command;
    command.MutableExtension(Command_IncCounter::ext)->set_counter_id(id);
    command.MutableExtension(Command_IncCounter::ext)->set_delta(-1);
    ASSERT_EQ(run(p, command), Response::RespOk);
    ASSERT_EQ(green(p), 0);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(green(p), 1);
    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(tapped);
}

TEST_F(UndoPaidSpellTest, UndoOfACastWithXGivesAllOfItsManaBack)
{
    startGame();
    Server_Player *p = active();
    const QList<const Server_Card *> groves{put(p, "Test Grove"), put(p, "Test Grove"), put(p, "Test Grove")};
    Server_Card *bloom = put(p, "Test Bloom", ZoneNames::HAND);
    for (const Server_Card *grove : groves) {
        ASSERT_EQ(tap(p, grove), Response::RespOk);
    }
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, bloom), Response::RespOk);
    ASSERT_EQ(pay(p, bloom, {}, 2), Response::RespOk);
    ASSERT_EQ(green(p), 0);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(green(p), 3);
    expectSame(tapped);
}

/// Only what was paid comes back, not the printed cost.
TEST_F(UndoPaidSpellTest, UndoOfACastWithAReducedCostGivesBackWhatWasPaid)
{
    startGame();
    Server_Player *p = active();
    put(p, "Test Reducer");
    const QList<const Server_Card *> groves{put(p, "Test Grove"), put(p, "Test Grove")};
    Server_Card *growth = put(p, "Test Growth", ZoneNames::HAND);
    for (const Server_Card *grove : groves) {
        ASSERT_EQ(tap(p, grove), Response::RespOk);
    }
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, growth), Response::RespOk);
    ASSERT_EQ(pay(p, growth), Response::RespOk);
    ASSERT_EQ(green(p), 1);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(green(p), 2);
    expectSame(tapped);
}

TEST_F(UndoPaidSpellTest, UndoOfACastPaidWithATreasureGivesTheTreasureBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *first = put(p, "Test Gem");
    Server_Card *second = put(p, "Test Gem");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    // Sacrificed before the cast: the mana comes back, then Undo mana brings the Treasure back.
    ASSERT_EQ(tap(p, first), Response::RespOk);
    ASSERT_TRUE(isIn(p, ZoneNames::GRAVE, first));
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(green(p), 1);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::TABLE, first));
    EXPECT_EQ(green(p), 0);

    // Sacrificed after the cast, so the entry of the cast is older than the sacrifice.
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(tap(p, second), Response::RespOk);
    ASSERT_EQ(pay(p, sprout), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, sprout));
    EXPECT_EQ(green(p), 1);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::TABLE, second));
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(start.size(), dump().size());
}

TEST_F(UndoPaidSpellTest, UndoOfACommanderCastGivesTheTaxBack)
{
    startGame(true);
    Server_Player *p = active();
    const QList<const Server_Card *> groves{put(p, "Test Grove"), put(p, "Test Grove"), put(p, "Test Grove")};
    Server_Card *leader = zone(p, ZoneNames::COMMAND)->getCards().first();
    const QStringList start = dump();
    // The first cast costs G, the second G and two more.
    ASSERT_EQ(cast(p, leader, ZoneNames::COMMAND), Response::RespOk);
    ASSERT_EQ(pay(p, leader, {groves[0]}), Response::RespOk);
    const QStringList firstPaid = dump();
    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(start);

    ASSERT_EQ(cast(p, leader, ZoneNames::COMMAND), Response::RespOk);
    EXPECT_EQ(leader->getCastTaxOwed(), 0) << "the undone cast doesn't count";
    ASSERT_EQ(pay(p, leader, {groves[0]}), Response::RespOk);
    EXPECT_EQ(firstPaid.size(), dump().size());
    CardToMove back;
    back.set_card_id(leader->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::STACK), {&back}, zone(p, ZoneNames::COMMAND), 0, 0),
              Response::RespOk);
    const_cast<Server_Card *>(groves[0])->setTapped(false);
    const QStringList again = dump();
    ASSERT_EQ(cast(p, leader, ZoneNames::COMMAND), Response::RespOk);
    ASSERT_EQ(leader->getCastTaxOwed(), 2);
    ASSERT_EQ(pay(p, leader, groves), Response::RespOk);
    ASSERT_TRUE(groves[2]->getTapped());
    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(again);
}

/// Mana made after the payment comes first; the refusal changes nothing.
TEST_F(UndoPaidSpellTest, UndoOfACastIsRefusedWhileNewerManaIsInTheWay)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *other = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    ASSERT_EQ(tap(p, other), Response::RespOk);
    const QStringList now = dump();

    EXPECT_NE(undo(p), Response::RespOk);
    expectSame(now);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(start);
}

/// A payment of another spell is never taken: the undone one was not paid for.
TEST_F(UndoPaidSpellTest, UndoOfAnUnpaidCastLeavesThePaymentOfAnotherSpell)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *first = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *second = put(p, "Test Growth", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(cast(p, first), Response::RespOk);
    ASSERT_EQ(cast(p, second), Response::RespOk);
    ASSERT_EQ(pay(p, first, {grove}), Response::RespOk);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, second));
    EXPECT_TRUE(grove->getTapped()) << "the first spell is still paid for";
    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(start);
}

/// The entry is refused after the payment was taken back: the payment has to be there again.
TEST_F(UndoPaidSpellTest, ARefusedUndoPutsThePaymentBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    put(p, "Test Growth", ZoneNames::HAND); // outside any command, so the entry doesn't know of it
    const QStringList now = dump();

    EXPECT_NE(undo(p), Response::RespOk);
    expectSame(now);
    EXPECT_TRUE(grove->getTapped());
    EXPECT_EQ(undoMana(p), Response::RespOk) << "the payment is still in the history";
    EXPECT_FALSE(grove->getTapped());
}

/// Another player's undo has to be approved first, and touches the payment only then.
TEST_F(UndoPaidSpellTest, AnotherPlayersUndoTakesThePaymentBackOnceApproved)
{
    startGame();
    Server_Player *p = active();
    Server_Player *other = players[1 - game->getActivePlayer()];
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    const QStringList paid = dump();

    ASSERT_EQ(undo(other), Response::RespOk);
    ASSERT_TRUE(rewindvote::isPending(game));
    expectSame(paid);
    GameCommand refuse;
    refuse.MutableExtension(Command_RewindVote::ext)->set_vote(Command_RewindVote::DENY);
    ASSERT_EQ(run(p, refuse), Response::RespOk);
    expectSame(paid);

    ASSERT_EQ(undo(other), Response::RespOk);
    GameCommand approve;
    approve.MutableExtension(Command_RewindVote::ext)->set_vote(Command_RewindVote::APPROVE);
    ASSERT_EQ(run(p, approve), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    expectSame(start);
}

/// Two paid spells that have resolved, and a paid ability that has: the rewind takes back all three payments.
TEST_F(UndoPaidSpellTest, ARewindPastResolvedSpellsAndAbilitiesGivesTheirManaBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *engine = put(p, "Test Engine");
    const QList<const Server_Card *> groves{put(p, "Test Grove"), put(p, "Test Grove"), put(p, "Test Grove")};
    Server_Card *first = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *second = put(p, "Test Sprout", ZoneNames::HAND);
    for (const Server_Card *grove : groves) {
        ASSERT_EQ(tap(p, grove), Response::RespOk);
    }
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, first), Response::RespOk);
    const int target = game->lastUndoEntry().id;
    ASSERT_EQ(pay(p, first), Response::RespOk);
    ASSERT_EQ(activate(p, engine), Response::RespOk);
    ASSERT_EQ(green(p), 1);
    ASSERT_EQ(resolve(p, zone(p, ZoneNames::STACK)->getCards().last()), Response::RespOk);
    ASSERT_EQ(resolve(p, first), Response::RespOk);
    ASSERT_EQ(cast(p, second), Response::RespOk);
    ASSERT_EQ(pay(p, second), Response::RespOk);
    ASSERT_EQ(resolve(p, second), Response::RespOk);
    ASSERT_EQ(green(p), 0);
    ASSERT_TRUE(zone(p, ZoneNames::STACK)->getCards().isEmpty());

    ASSERT_EQ(undo(p, target), Response::RespOk);
    EXPECT_EQ(green(p), 3);
    expectSame(tapped);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(undoMana(p), Response::RespOk);
    }
    EXPECT_FALSE(groves[0]->getTapped());
}

/// The same one undo at a time.
TEST_F(UndoPaidSpellTest, UndoOfAResolvedSpellAndThenOfItsCastGivesTheManaBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    const QStringList paid = dump();
    ASSERT_EQ(resolve(p, sprout), Response::RespOk);

    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(paid);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_FALSE(grove->getTapped());
    expectSame(start);
}

} // namespace
