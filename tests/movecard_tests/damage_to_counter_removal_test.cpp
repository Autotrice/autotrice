/** @file damage_to_counter_removal_test.cpp
 *  @brief F2-7: "if damage would be dealt to this, prevent that damage and remove a +1/+1 counter from it". Damage of
 *         one combat step is one event (CR 510.2), damage that can't be prevented still costs the counter (CR 615.12),
 *         and the creature's controller orders the line with a prevention shield before anything changes (CR 616.1).
 *         Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/resolve_pause.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QSet>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    {"torment", "Name:Test Torment\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage | Description$ No.\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
    {"duel", "Name:Test Duel\nManaCost:G\nTypes:Sorcery\n"
             "A:SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2\n"},
    // "If damage would be dealt to this, prevent that damage. Remove a +1/+1 counter."
    {"ghost", "Name:Test Ghost\nManaCost:3 G\nTypes:Creature Spirit\nPT:2/2\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Lose | "
              "PreventionEffect$ True | AlwaysReplace$ True | Description$ One.\n"
              "SVar:Lose:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    // the same, only while it has such a counter
    {"squire",
     "Name:Test Squire\nManaCost:3 G\nTypes:Creature Knight\nPT:2/2\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self+counters_GE1_P1P1 | ReplaceWith$ Lose | "
     "PreventionEffect$ True | AlwaysReplace$ True | Description$ One.\n"
     "SVar:Lose:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    // "... and remove that many +1/+1 counters"
    {"ooze", "Name:Test Ooze\nManaCost:3 G\nTypes:Creature Ooze\nPT:2/2\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Lose | "
             "PreventionEffect$ True | AlwaysReplace$ True | Description$ Many.\n"
             "SVar:Lose:DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
             "SVar:X:ReplaceCount$DamageAmount\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // The printed damage lines of two real cards.
    {"polukranos", "Name:Polukranos, Unchained\nManaCost:2 B G\nTypes:Legendary Creature Zombie Hydra\nPT:0/0\n"
                   "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self+counters_GE1_P1P1 | "
                   "ReplaceWith$ Counters | PreventionEffect$ True | AlwaysReplace$ True | Description$ Many.\n"
                   "SVar:Counters:DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ Y\n"
                   "SVar:Y:ReplaceCount$DamageAmount\n"},
    {"phytohydra", "Name:Phytohydra\nManaCost:2 G W W\nTypes:Creature Plant Hydra\nPT:1/1\n"
                   "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
                   "Description$ Counters instead.\n"
                   "SVar:Counters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
                   "SVar:X:ReplaceCount$DamageAmount\n"},
    {"swarm", "Name:Test Swarm\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | ValidTgts$ Player\n"},
    {"coast", "Name:Yavimaya Coast\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
              "A:AB$ Mana | Cost$ T | Produced$ Combo G U | SubAbility$ DBPain\n"
              "SVar:DBPain:DB$ DealDamage | NumDmg$ 1 | Defined$ You\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString name = QString(script[1]).section('\n', 0, 0).mid(5);
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class DamageToCounterRemovalTest : public ::testing::Test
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
                QSet<int> before;
                for (const Server_Card *there : to->getCards()) {
                    before.insert(there->getId());
                }
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved->getId())) {
                        return moved;
                    }
                }
                return nullptr;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
    }

    static QString refusalOf(const GameEventStorage &ges)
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// A prevention shield of @p amount on @p card, or on player @p playerId.
    void shield(int playerId, const Server_Card *card, int amount)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = playerId;
        buff.targetCardId = card ? card->getId() : -1;
        buff.preventAmount = amount;
        buff.sourceName = "Test Ward";
        game->addEotBuffs({buff});
    }

    /// Pay No Heed: prevents all damage @p source would deal this turn, to anyone.
    void shieldFrom(const Server_Card *source)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = 0;
        buff.targetCardId = -1;
        buff.preventAmount = EndOfTurnBuff::kPreventAll;
        buff.preventAnyVictim = true;
        buff.preventSourcePlayerId = source->getZone()->getPlayer()->getPlayerId();
        buff.preventSourceCardId = source->getId();
        buff.preventSourceZoneChanges = source->getZoneChanges();
        buff.sourceName = "Test Heed";
        game->addEotBuffs({buff});
    }

    /// A 2/2 with @p counters +1/+1 counters.
    Server_Card *creature(int player, const QString &name, int counters = 0)
    {
        Server_Card *card = put(players[player], name, ZoneNames::TABLE);
        EXPECT_TRUE(card->setCounterByType("+1/+1", counters) || counters == 0);
        card->setPT(QString("%1/%1").arg(2 + counters));
        return card;
    }

    static int plus(const Server_Card *card)
    {
        return card->getCounter(card->counterIdForType("+1/+1"));
    }

    Server_Card *onTable(int player, const QString &name)
    {
        for (Server_Card *card : players[player]->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Player 0 casts and resolves @p name, at @p targets.
    Response::ResponseCode
    cast(const QString &name, const QList<Server_ArrowTarget *> &targets, GameEventStorage *out = nullptr)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        for (Server_ArrowTarget *target : targets) {
            EXPECT_EQ(arrow(players[0], spell, target), Response::RespOk);
        }
        GameEventStorage local;
        return resolve(players[0], spell, out ? *out : local);
    }

    struct Attack
    {
        Server_Card *attacker;
        int defender;
        QList<Server_Card *> blockers;
    };

    /// Player 0 attacks; attackers and blockers are locked in, no damage yet.
    void declare(const QList<Attack> &attacks)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_ConfirmCombat confirm;
        game->setActivePhase(5);
        for (const Attack &attack : attacks) {
            Command_DeclareAttacker cmd;
            cmd.set_card_id(attack.attacker->getId());
            cmd.set_defender_player_id(attack.defender);
            cmd.set_defender_card_id(-1);
            ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        }
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6);
        QSet<int> defenders;
        for (const Attack &attack : attacks) {
            defenders.insert(attack.defender);
            for (Server_Card *blocker : attack.blockers) {
                Command_DeclareBlocker cmd;
                cmd.set_card_id(blocker->getId());
                cmd.set_attacker_player_id(0);
                cmd.set_attacker_card_id(attack.attacker->getId());
                ASSERT_EQ(players[attack.defender]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
            }
        }
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        for (int id : defenders) {
            ASSERT_EQ(players[id]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
    }

    Response::ResponseCode deal(GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, ges);
    }

    Response::ResponseCode deal()
    {
        GameEventStorage ges;
        return deal(ges);
    }

    /// #2347: a multi-blocker attack first asks the attacking player to divide its damage (CR 510.1c), which blocks
    /// the deal. Answers that question with the first division offered; the blockers' damage is what these tests read.
    Response::ResponseCode dealDividing()
    {
        GameEventStorage ges;
        const Response::ResponseCode first = deal(ges);
        const PendingResolve *pending = game->getPendingResolve();
        if (first != Response::RespContextError || !pending || pending->spec.options.isEmpty()) {
            return first;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        cmd.add_option(0);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Answers the open question with the option whose key starts with @p prefix.
    Response::ResponseCode answer(int player, const QString &prefix, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespInternalError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options.at(i).key.startsWith(prefix)) {
                cmd.add_option(i);
            }
        }
        ResponseContainer rc(0);
        return players[player]->cmdPromptResponse(cmd, rc, ges);
    }

    Response::ResponseCode answer(int player, const QString &prefix)
    {
        GameEventStorage ges;
        return answer(player, prefix, ges);
    }

    static Response::ResponseCode leave(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_LeaveGame::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    int shieldOn(const Server_Card *card)
    {
        return game->preventShieldOf(card->getZone()->getPlayer()->getPlayerId(), card->getId());
    }
};
} // namespace

TEST_F(DamageToCounterRemovalTest, PhantomLosesACounterInstead)
{
    startGame();
    Server_Card *ghost = creature(1, "Test Ghost", 2);
    ASSERT_EQ(cast("Test Zap", {ghost}), Response::RespOk);
    EXPECT_EQ(ghost->getDamage(), 0);
    EXPECT_EQ(plus(ghost), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plus(ghost), 2);

    Server_Card *bear = creature(0, "Test Bear");
    declare({{bear, 1, {ghost}}});
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(ghost->getDamage(), 0);
    EXPECT_EQ(plus(ghost), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plus(ghost), 2);
    EXPECT_NE(onTable(0, "Test Bear"), nullptr);
}

TEST_F(DamageToCounterRemovalTest, WithoutCounters)
{
    startGame();
    Server_Card *ghost = creature(1, "Test Ghost");
    Server_Card *squire = creature(2, "Test Squire");
    ASSERT_EQ(cast("Test Zap", {ghost}), Response::RespOk);
    EXPECT_EQ(ghost->getDamage(), 0); // prevented all the same
    EXPECT_EQ(plus(ghost), 0);
    ASSERT_EQ(cast("Test Zap", {squire}), Response::RespOk);
    EXPECT_EQ(onTable(2, "Test Squire"), nullptr); // "while it has a counter": the line does nothing
}

TEST_F(DamageToCounterRemovalTest, TwoBlockersAtOnce)
{
    startGame();
    Server_Card *squire = creature(0, "Test Squire", 1); // one event: the line applies to all of it
    declare({{squire, 1, {creature(1, "Test Bear"), creature(1, "Test Bear")}}});
    ASSERT_EQ(dealDividing(), Response::RespOk);
    EXPECT_EQ(squire->getDamage(), 0);
    EXPECT_EQ(plus(squire), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plus(squire), 1);
}

TEST_F(DamageToCounterRemovalTest, TwoBlockersCostOneCounterOfSeveral)
{
    startGame();
    Server_Card *ghost = creature(0, "Test Ghost", 3);
    declare({{ghost, 1, {creature(1, "Test Bear"), creature(1, "Test Bear")}}});
    ASSERT_EQ(dealDividing(), Response::RespOk);
    EXPECT_EQ(ghost->getDamage(), 0);
    EXPECT_EQ(plus(ghost), 2);
}

TEST_F(DamageToCounterRemovalTest, ThatManyCounters)
{
    startGame();
    Server_Card *ooze = creature(0, "Test Ooze", 3);
    ASSERT_EQ(cast("Test Zap", {ooze}), Response::RespOk);
    EXPECT_EQ(plus(ooze), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    declare({{ooze, 1, {creature(1, "Test Bear"), creature(1, "Test Bear")}}});
    ASSERT_EQ(dealDividing(), Response::RespOk);
    EXPECT_EQ(ooze->getDamage(), 0); // all 4 prevented with only 3 counters to remove
    EXPECT_EQ(plus(ooze), 0);
    EXPECT_NE(onTable(0, "Test Ooze"), nullptr);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plus(ooze), 3);
}

TEST_F(DamageToCounterRemovalTest, AShieldAgainstOneOfTwoSourcesStopsOnlyItsDamage)
{
    startGame();
    Server_Card *ooze = creature(0, "Test Ooze", 5);
    Server_Card *named = creature(1, "Test Bear");
    declare({{ooze, 1, {named, creature(1, "Test Bear")}}});
    shieldFrom(named);
    dealDividing();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the shield saves two of the four counters: ask";
    EXPECT_EQ(game->getPendingResolve()->responderId, 0);
    ASSERT_EQ(answer(0, "shield"), Response::RespOk);
    EXPECT_EQ(ooze->getDamage(), 0);
    EXPECT_EQ(plus(ooze), 3);
}

TEST_F(DamageToCounterRemovalTest, AShieldAgainstEachSourceSavesTheCounter)
{
    startGame();
    Server_Card *ghost = creature(0, "Test Ghost", 3);
    Server_Card *first = creature(1, "Test Bear");
    Server_Card *second = creature(1, "Test Bear");
    declare({{ghost, 1, {first, second}}});
    shieldFrom(first);
    shieldFrom(second);
    dealDividing();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(0, "shield"), Response::RespOk);
    EXPECT_EQ(ghost->getDamage(), 0);
    EXPECT_EQ(plus(ghost), 3);
}

TEST_F(DamageToCounterRemovalTest, CombatAsksBeforeDealing)
{
    startGame();
    Server_Card *bear = creature(0, "Test Bear");
    Server_Card *ghost = creature(1, "Test Ghost", 2);
    shield(1, ghost, 3);
    declare({{bear, 1, {ghost}}});
    const int before = life(players[1]);
    GameEventStorage asked;
    EXPECT_NE(deal(asked), Response::RespOk); // not dealt yet
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, 1);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
    EXPECT_EQ(plus(ghost), 2);
    EXPECT_EQ(shieldOn(ghost), 3);
    EXPECT_NE(onTable(0, "Test Bear"), nullptr);

    const int prompt = game->getPendingResolve()->promptId;
    EXPECT_EQ(deal(), Response::RespOk); // G14: asking again while the choice waits is no refusal
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->promptId, prompt);

    GameEventStorage done;
    ASSERT_EQ(answer(1, "shield", done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_TRUE(hasNotice(done, Event_GameLogNotice::COMBAT_DAMAGE_DEALT));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(plus(ghost), 2);
    EXPECT_EQ(shieldOn(ghost), 1);
    EXPECT_EQ(ghost->getDamage(), 0);
    EXPECT_EQ(life(players[1]), before);
    EXPECT_EQ(onTable(0, "Test Bear"), nullptr);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(shieldOn(ghost), 3);
    EXPECT_NE(onTable(0, "Test Bear"), nullptr);
}

TEST_F(DamageToCounterRemovalTest, CombatOnlyShieldStillAnswersTheQuestion)
{
    startGame();
    Server_Card *ghost = creature(1, "Test Ghost", 2);
    shield(1, ghost, 3);
    EndOfTurnBuff combatOnly = game->getEotBuffs().first();
    game->removeEotBuffs({combatOnly});
    combatOnly.preventCombatOnly = true; // a `CombatDamage$ True` shield counts only while combat damage is dealt
    game->addEotBuffs({combatOnly});
    declare({{creature(0, "Test Bear"), 1, {ghost}}});
    EXPECT_NE(deal(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr); // asked: the shield is in play during the combat damage step
    GameEventStorage done;
    ASSERT_EQ(answer(1, "shield", done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_TRUE(hasNotice(done, Event_GameLogNotice::COMBAT_DAMAGE_DEALT));
    EXPECT_EQ(plus(ghost), 2);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().preventAmount, 1);
}

TEST_F(DamageToCounterRemovalTest, CombatCounterInsteadOfTheShield)
{
    startGame();
    Server_Card *ghost = creature(1, "Test Ghost", 2);
    shield(1, ghost, 3);
    declare({{creature(0, "Test Bear"), 1, {ghost}}});
    EXPECT_NE(deal(), Response::RespOk);
    ASSERT_EQ(answer(1, "counter"), Response::RespOk);
    EXPECT_EQ(plus(ghost), 1);
    EXPECT_EQ(shieldOn(ghost), 3);
    EXPECT_EQ(ghost->getDamage(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plus(ghost), 2);
    EXPECT_EQ(shieldOn(ghost), 3);
}

TEST_F(DamageToCounterRemovalTest, ASmallShieldIsKeptWithoutAsking)
{
    startGame();
    Server_Card *ghost = creature(1, "Test Ghost", 2);
    shield(1, ghost, 1); // stops 1 of 2: the counter goes either way, so the shield is not spent for nothing
    declare({{creature(0, "Test Bear"), 1, {ghost}}});
    ASSERT_EQ(deal(), Response::RespOk);
    EXPECT_EQ(plus(ghost), 1);
    EXPECT_EQ(shieldOn(ghost), 1);
}

TEST_F(DamageToCounterRemovalTest, UndoWhileTheQuestionIsOpen)
{
    startGame();
    Server_Card *ghost = creature(1, "Test Ghost", 2);
    ASSERT_EQ(cast("Test Zap", {players[2]}), Response::RespOk);
    const int hurt = life(players[2]);
    shield(1, ghost, 3);
    declare({{creature(0, "Test Bear"), 1, {ghost}}});
    EXPECT_NE(deal(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk); // takes back the deal, not the spell before it
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(life(players[2]), hurt);
    EXPECT_EQ(plus(ghost), 2);
    EXPECT_EQ(shieldOn(ghost), 3);
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
    EXPECT_NE(deal(), Response::RespOk); // the question can be asked again
    ASSERT_EQ(answer(1, "counter"), Response::RespOk);
    EXPECT_EQ(plus(ghost), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[2]), hurt + 2);
}

TEST_F(DamageToCounterRemovalTest, ThreePlayersAnswerInTurnOrder)
{
    startGame();
    Server_Card *second = creature(2, "Test Ghost", 2);
    Server_Card *first = creature(1, "Test Ghost", 2);
    shield(1, first, 3);
    shield(2, second, 3);
    declare({{creature(0, "Test Bear"), 2, {second}}, {creature(0, "Test Bear"), 1, {first}}});
    EXPECT_NE(deal(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, 1); // CR 101.4: from the active player on
    EXPECT_NE(answer(2, "shield"), Response::RespOk);
    ASSERT_EQ(answer(1, "counter"), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, 2);
    EXPECT_EQ(plus(first), 2) << "nothing changes until every choice is made";
    ASSERT_EQ(answer(2, "shield"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(plus(first), 1);
    EXPECT_EQ(shieldOn(first), 3);
    EXPECT_EQ(plus(second), 2);
    EXPECT_EQ(shieldOn(second), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plus(first), 2);
    EXPECT_EQ(shieldOn(second), 3);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
}

TEST_F(DamageToCounterRemovalTest, TheChooserLeavesWhileTheQuestionIsOpen)
{
    startGame();
    Server_Card *ghost = creature(1, "Test Ghost", 2);
    Server_Card *bear = creature(0, "Test Bear");
    Server_Card *other = creature(0, "Test Bear");
    shield(1, ghost, 3);
    declare({{bear, 1, {ghost}}, {other, 2, {}}});
    const int before = life(players[2]);
    EXPECT_NE(deal(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(leave(players[1]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(life(players[2]), before); // nothing was dealt
    EXPECT_EQ(bear->getDamage(), 0);
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk); // what is left of the combat
    EXPECT_EQ(life(players[2]), before - 2);
}

TEST_F(DamageToCounterRemovalTest, ABystanderLeavesAndTheQuestionStays)
{
    startGame();
    Server_Card *ghost = creature(1, "Test Ghost", 2);
    shield(1, ghost, 3);
    declare({{creature(0, "Test Bear"), 1, {ghost}}});
    EXPECT_NE(deal(), Response::RespOk);
    ASSERT_EQ(leave(players[2]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(1, "counter"), Response::RespOk);
    EXPECT_EQ(plus(ghost), 1);
}

TEST_F(DamageToCounterRemovalTest, AnAnswerAfterTheBoardMovedOnChangesNothing)
{
    startGame();
    Server_Card *ghost = creature(1, "Test Ghost", 2);
    shield(1, ghost, 3);
    declare({{creature(0, "Test Bear"), 1, {ghost}}});
    EXPECT_NE(deal(), Response::RespOk);
    ASSERT_TRUE(ghost->setCounterByType("+1/+1", 0)); // now both orders end the same
    EXPECT_NE(answer(1, "counter"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(shieldOn(ghost), 3);
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(DamageToCounterRemovalTest, ASpellAsksToo)
{
    startGame();
    Server_Card *ghost = creature(1, "Test Ghost", 2);
    shield(1, ghost, 3);
    GameEventStorage asked;
    ASSERT_EQ(cast("Test Zap", {ghost}, &asked), Response::RespOk) << refusalOf(asked).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, 1);
    EXPECT_EQ(plus(ghost), 2);
    ASSERT_EQ(answer(1, "counter"), Response::RespOk);
    EXPECT_EQ(plus(ghost), 1);
    EXPECT_EQ(shieldOn(ghost), 3);
    EXPECT_EQ(ghost->getDamage(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plus(ghost), 2);
}

TEST_F(DamageToCounterRemovalTest, UnpreventableDamageStillRemovesTheCounter)
{
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    Server_Card *ghost = creature(1, "Test Ghost", 3);
    ASSERT_EQ(cast("Test Zap", {ghost}), Response::RespOk);
    EXPECT_EQ(ghost->getDamage(), 2);
    EXPECT_EQ(plus(ghost), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(ghost->getDamage(), 0);
    EXPECT_EQ(plus(ghost), 3);
}

TEST_F(DamageToCounterRemovalTest, UnpreventableDamageAppliesItOnce)
{
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    Server_Card *ghost = creature(0, "Test Ghost", 4);
    shield(0, ghost, 9); // does nothing to this damage, and is kept (CR 615.12)
    declare({{ghost, 1, {creature(1, "Test Bear"), creature(1, "Test Bear")}}});
    ASSERT_EQ(dealDividing(), Response::RespOk);
    EXPECT_EQ(ghost->getDamage(), 4);
    EXPECT_EQ(plus(ghost), 3);
    EXPECT_EQ(shieldOn(ghost), 9);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(ghost->getDamage(), 0);
    EXPECT_EQ(plus(ghost), 4);
}

TEST_F(DamageToCounterRemovalTest, TheCounterGoingMakesTheDamageLethal)
{
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    Server_Card *ghost = creature(1, "Test Ghost", 1); // 3/3: 2 damage and the counter gone is a dead 2/2
    ASSERT_EQ(cast("Test Zap", {ghost}), Response::RespOk);
    EXPECT_EQ(onTable(1, "Test Ghost"), nullptr);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ghost = onTable(1, "Test Ghost");
    ASSERT_NE(ghost, nullptr);
    EXPECT_EQ(plus(ghost), 1);
    EXPECT_EQ(ghost->getDamage(), 0);

    declare({{creature(0, "Test Bear"), 1, {ghost}}});
    ASSERT_EQ(deal(), Response::RespOk);
    EXPECT_EQ(onTable(1, "Test Ghost"), nullptr);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ghost = onTable(1, "Test Ghost");
    ASSERT_NE(ghost, nullptr);
    EXPECT_EQ(plus(ghost), 1);
    EXPECT_EQ(ghost->getDamage(), 0);
}

// A line about damage to its own card says nothing about damage to anything else (#4372).
TEST_F(DamageToCounterRemovalTest, ALineAboutItsOwnCardLeavesOtherDamageAlone)
{
    startGame();
    creature(1, "Polukranos, Unchained", 6);
    creature(1, "Phytohydra");
    creature(1, "Test Ghost", 2);
    creature(0, "Test Bear");
    GameEventStorage each;
    ASSERT_EQ(cast("Test Swarm", {players[2]}, &each), Response::RespOk) << refusalOf(each).toStdString();
    EXPECT_EQ(life(players[2]), 38);

    Command_TapForMana tap;
    tap.set_card_id(put(players[0], "Yavimaya Coast", ZoneNames::TABLE)->getId());
    tap.set_ability_index(1);
    tap.add_choice("G");
    ResponseContainer rc(0);
    GameEventStorage tapped;
    ASSERT_EQ(players[0]->cmdTapForMana(tap, rc, tapped), Response::RespOk) << refusalOf(tapped).toStdString();
    EXPECT_EQ(life(players[0]), 39);

    GameEventStorage fight;
    ASSERT_EQ(cast("Test Duel", {creature(0, "Test Bear"), creature(2, "Test Bear")}, &fight), Response::RespOk)
        << refusalOf(fight).toStdString();
    EXPECT_EQ(onTable(2, "Test Bear"), nullptr);
}

TEST_F(DamageToCounterRemovalTest, PolukranosFightsAndLosesCounters)
{
    startGame();
    Server_Card *hydra = creature(0, "Polukranos, Unchained", 6);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Duel", {hydra, creature(1, "Test Bear")}, &ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    EXPECT_EQ(plus(hydra), 4);
    EXPECT_EQ(onTable(1, "Test Bear"), nullptr);
}

TEST_F(DamageToCounterRemovalTest, AFightRemovesACounterInsteadOfDamage)
{
    startGame();
    Server_Card *ghost = creature(1, "Test Ghost", 2);
    Server_Card *bear = creature(0, "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Duel", {ghost, bear}, &ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(plus(ghost), 1); // the 2 damage was prevented and one counter came off
    EXPECT_EQ(ghost->getDamage(), 0);
    EXPECT_EQ(onTable(0, "Test Bear"), nullptr); // the ghost dealt 2 back
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plus(ghost), 2);
    EXPECT_NE(onTable(0, "Test Bear"), nullptr);
}
