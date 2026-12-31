/** @file damage_amount_forms_test.cpp
 *  @brief DAMAGE-AMOUNTS (F2-3): tripling, "minus N", "prevent half, rounded up" and "prevent all but N" lines, and
 *         the order they apply in (CR 616.1: the damaged side picks, the server takes the order that deals least).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_damage.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "player_edit_helpers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    {"bolt3", "Name:Test Bolt Three\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bolt5", "Name:Test Bolt Five\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 5\n"},
    {"bolt1", "Name:Test Bolt One\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"},
    {"bolt7", "Name:Test Bolt Seven\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 7\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"city", "Name:Test City\nManaCost:3 R\nTypes:Enchantment\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl,Emblem.YouCtrl | "
             "ValidTarget$ Player,Permanent | ReplaceWith$ DmgTriple | Description$ triple\n"
             "SVar:DmgTriple:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ Z\n"
             "SVar:Z:ReplaceCount$DamageAmount/Thrice\n"},
    {"barrier", "Name:Test Barrier\nManaCost:1 W\nTypes:Enchantment\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player,Permanent | "
                "ReplaceWith$ DmgMinus1 | Description$ minus one\n"
                "SVar:DmgMinus1:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                "SVar:X:ReplaceCount$DamageAmount/Minus.1\n"},
    {"furnace", "Name:Test Furnace\nManaCost:2 R\nTypes:Enchantment\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card,Emblem | "
                "ValidTarget$ Permanent,Player | ReplaceWith$ DmgTwice | Description$ double\n"
                "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    {"halver", "Name:Test Halver\nManaCost:2 W\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You,Permanent.YouCtrl | "
               "ReplaceWith$ DBReplace | PreventionEffect$ True | Description$ half\n"
               "SVar:DBReplace:DB$ ReplaceDamage | Amount$ ShieldAmount\n"
               "SVar:ShieldAmount:ReplaceCount$DamageAmount/HalfUp\n"},
    {"halfdown", "Name:Test Half Down\nManaCost:2 W\nTypes:Enchantment\n"
                 "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You,Permanent.YouCtrl | "
                 "ReplaceWith$ DBReplace | PreventionEffect$ True | Description$ half down\n"
                 "SVar:DBReplace:DB$ ReplaceDamage | Amount$ ShieldAmount\n"
                 "SVar:ShieldAmount:ReplaceCount$DamageAmount/HalfDown\n"},
    {"allbut", "Name:Test All But One\nManaCost:2 W\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You,Permanent.YouCtrl | "
               "ReplaceWith$ DBReplace | PreventionEffect$ True | Description$ all but one\n"
               "SVar:DBReplace:DB$ ReplaceDamage | Amount$ ShieldAmount\n"
               "SVar:ShieldAmount:ReplaceCount$DamageAmount/Minus.1\n"},
    {"gisela",
     "Name:Test Gisela\nManaCost:4 R W W\nTypes:Legendary Creature Angel\nPT:5/5\nK:Flying\nK:First Strike\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card,Emblem | ValidTarget$ "
     "Opponent,Permanent.OppCtrl | ReplaceWith$ DmgTwice | Description$ double\n"
     "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
     "SVar:X:ReplaceCount$DamageAmount/Twice\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You,Permanent.YouCtrl | ReplaceWith$ DBReplace | "
     "PreventionEffect$ True | Description$ half\n"
     "SVar:DBReplace:DB$ ReplaceDamage | Amount$ ShieldAmount\n"
     "SVar:ShieldAmount:ReplaceCount$DamageAmount/HalfUp\n"},
    {"noprevent", "Name:Test Torment\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage | Description$ No.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Bolt Three", "Test Bolt Five", "Test Bolt One", "Test Bolt Seven", "Test Bear",
                                 "Test City", "Test Barrier", "Test Furnace", "Test Halver", "Test Half Down",
                                 "Test All But One", "Test Torment", "Test Gisela"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class DamageAmountFormsTest : public ::testing::Test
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

    void addShield(int playerId, int cardId, int amount, bool combatOnly = false)
    {
        EndOfTurnBuff shield;
        shield.targetPlayerId = playerId;
        shield.targetCardId = cardId;
        shield.preventAmount = amount;
        shield.preventCombatOnly = combatOnly;
        shield.sourceName = "Test Ward";
        game->addEotBuffs({shield});
    }
    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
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
    /// Casts the card called @p name from @p caster at @p target and resolves it.
    Response::ResponseCode boltTo(Server_Player *caster, const QString &name, Server_ArrowTarget *target)
    {
        Server_Card *bolt = put(caster, name, ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, bolt, target), Response::RespOk);
        GameEventStorage ges;
        const Response::ResponseCode code = resolve(caster, bolt, ges);
        EXPECT_EQ(code, Response::RespOk) << refusalOf(ges).toStdString();
        return code;
    }

    /// @p attacker (player 0's) attacks player @p defender; nobody blocks; combat damage is dealt.
    void combatHit(Server_Card *attacker, int defender)
    {
        ASSERT_NO_FATAL_FAILURE(attackUnblocked(attacker, defender));
        ResponseContainer rc(0);
        GameEventStorage dealt;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, dealt), Response::RespOk);
    }

    static QString summaryOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::COMBAT_DAMAGE_DEALT) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// What the "Deal damage" preview says happens to @p victim's life; the first assignment's amount in @p assigned.
    int previewedLife(int victim, int *assigned = nullptr)
    {
        Command_DealCombatDamage cmd;
        cmd.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDealCombatDamage(cmd, rc, ges), Response::RespOk);
        const auto *plan = dynamic_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
        if (!plan || !plan->can_deal() || plan->assignment_size() == 0) {
            ADD_FAILURE() << "no plan to deal";
            return 0;
        }
        if (assigned) {
            *assigned = plan->assignment(0).amount();
        }
        for (const auto &total : plan->total()) {
            if (total.player_id() == victim) {
                return total.life_delta();
            }
        }
        return 0;
    }

    /// @p attacker (player 0's) attacks player @p defender and nobody blocks; the damage is not dealt yet.
    void attackUnblocked(Server_Card *attacker, int defender)
    {
        attackBlockedBy(attacker, defender, nullptr);
    }

    /// The same, blocked by @p defender's @p blocker when there is one.
    void attackBlockedBy(Server_Card *attacker, int defender, Server_Card *blocker)
    {
        game->setActivePhase(5);
        Command_DeclareAttacker attack;
        attack.set_card_id(attacker->getId());
        attack.set_defender_player_id(defender);
        attack.set_defender_card_id(-1);
        {
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
            Command_ConfirmCombat confirm;
            confirm.set_step(Command_ConfirmCombat::ATTACKERS);
            ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
        game->setActivePhase(6);
        {
            ResponseContainer rc(0);
            GameEventStorage ges;
            if (blocker) {
                Command_DeclareBlocker block;
                block.set_card_id(blocker->getId());
                block.set_attacker_player_id(0);
                block.set_attacker_card_id(attacker->getId());
                ASSERT_EQ(players[defender]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
            }
            Command_ConfirmCombat confirm;
            confirm.set_step(Command_ConfirmCombat::BLOCKERS);
            ASSERT_EQ(players[defender]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
    }
};

} // namespace

/// Every order of the lines gives the same or a worse result than the one the server takes: the minimum over all
/// orders is the best for the damaged player, computed here with an independent model of each line.
static int bestOverOrders(int amount, const std::vector<int> &lines)
{
    std::vector<int> order = lines; // 0 half (prevention), 1 minus one, 2 double
    std::sort(order.begin(), order.end());
    int best = amount * 100;
    do {
        int dealt = amount;
        for (const int line : order) {
            dealt = line == 0 ? dealt / 2 : (line == 1 ? std::max(0, dealt - 1) : dealt * 2);
        }
        best = std::min(best, dealt);
    } while (std::next_permutation(order.begin(), order.end()));
    return best;
}

TEST_F(DamageAmountFormsTest, TripleDamage)
{
    startGame();
    put(players[0], "Test City", ZoneNames::TABLE);
    ASSERT_EQ(boltTo(players[0], "Test Bolt Three", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 31); // 3 * 3
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    // Not the holder's damage: the other players' sources are not tripled.
    ASSERT_EQ(boltTo(players[2], "Test Bolt Three", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
}

TEST_F(DamageAmountFormsTest, GiselaHalvesRoundedUp)
{
    startGame();
    put(players[1], "Test Halver", ZoneNames::TABLE);
    ASSERT_EQ(boltTo(players[0], "Test Bolt Three", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 39); // 2 of 3 prevented, 1 dealt
    ASSERT_EQ(boltTo(players[0], "Test Bolt Five", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37); // 3 of 5 prevented, 2 dealt
    ASSERT_EQ(boltTo(players[0], "Test Bolt One", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37); // 1 of 1 prevented
    // The third player is not the holder: full damage.
    ASSERT_EQ(boltTo(players[0], "Test Bolt Three", players[2]), Response::RespOk);
    EXPECT_EQ(life(players[2]), 37);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(DamageAmountFormsTest, HalfDownPreventsHalfRoundedDownSoTheRestRoundsUp)
{
    startGame();
    put(players[1], "Test Half Down", ZoneNames::TABLE);
    // A real bolt: 2 of 3 is dealt, not 1.
    ASSERT_EQ(boltTo(players[0], "Test Bolt Three", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 38);
    const rules::CardScriptLibrary &library = server.library;
    Server_Card *source = put(players[0], "Test Bolt One", ZoneNames::STACK);
    int prevented = -1;
    const auto left = [&](int amount) {
        prevented = -1;
        return effectsupport::replacedDamageAmount(game, library, source, 0, players[1], nullptr, amount, false,
                                                   &prevented);
    };
    EXPECT_EQ(left(1), 1); // half of 1 rounded down is 0 prevented
    EXPECT_EQ(prevented, 0);
    EXPECT_EQ(left(2), 1);
    EXPECT_EQ(prevented, 1);
    EXPECT_EQ(left(3), 2); // 1 prevented, 2 left (it used to leave 1, like HalfUp)
    EXPECT_EQ(prevented, 1);
    EXPECT_EQ(left(4), 2);
    EXPECT_EQ(left(5), 3);
    EXPECT_EQ(prevented, 2);
    EXPECT_EQ(left(6), 3);
    EXPECT_EQ(left(7), 4);
}

TEST_F(DamageAmountFormsTest, HalfDownOrdersWithMinusOne)
{
    startGame();
    put(players[1], "Test Half Down", ZoneNames::TABLE);
    put(players[1], "Test Barrier", ZoneNames::TABLE);
    const rules::CardScriptLibrary &library = server.library;
    Server_Card *source = put(players[0], "Test Bolt One", ZoneNames::STACK);
    const auto half = [](int n) { return n - n / 2; };
    const auto minus = [](int n) { return std::max(0, n - 1); };
    for (int amount = 1; amount <= 7; ++amount) {
        // The damaged player orders the lines (CR 616.1): the server takes the order that deals least.
        EXPECT_EQ(effectsupport::replacedDamageAmount(game, library, source, 0, players[1], nullptr, amount, false),
                  std::min(half(minus(amount)), minus(half(amount))))
            << "amount " << amount;
    }
    // The orders differ: for 4 halving first leaves 1, minus first leaves 2.
    EXPECT_EQ(minus(half(4)), 1);
    EXPECT_EQ(half(minus(4)), 2);
}

TEST_F(DamageAmountFormsTest, HalfDownOrdersWithTwice)
{
    startGame();
    put(players[1], "Test Half Down", ZoneNames::TABLE);
    put(players[1], "Test Furnace", ZoneNames::TABLE);
    const rules::CardScriptLibrary &library = server.library;
    Server_Card *source = put(players[0], "Test Bolt One", ZoneNames::STACK);
    const auto half = [](int n) { return n - n / 2; };
    const auto twice = [](int n) { return n * 2; };
    for (int amount = 1; amount <= 7; ++amount) {
        EXPECT_EQ(effectsupport::replacedDamageAmount(game, library, source, 0, players[1], nullptr, amount, false),
                  std::min(half(twice(amount)), twice(half(amount))))
            << "amount " << amount;
    }
    // The orders differ: for 3 doubling first leaves 3, halving first leaves 4.
    EXPECT_EQ(half(twice(3)), 3);
    EXPECT_EQ(twice(half(3)), 4);
}

TEST_F(DamageAmountFormsTest, CantBePreventedStopsHalfDownToo)
{
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    put(players[1], "Test Half Down", ZoneNames::TABLE);
    ASSERT_EQ(boltTo(players[0], "Test Bolt Five", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 35); // halving is prevention: all 5 land
}

TEST_F(DamageAmountFormsTest, GiselaHalvesDamageToHerControllersCreatureOnly)
{
    startGame();
    put(players[1], "Test Halver", ZoneNames::TABLE);
    Server_Card *mine = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[2], "Test Bear", ZoneNames::TABLE);
    typePt(mine, "9/9");
    typePt(theirs, "9/9");
    ASSERT_EQ(boltTo(players[0], "Test Bolt Five", mine), Response::RespOk);
    EXPECT_EQ(mine->getDamage(), 2);
    ASSERT_EQ(boltTo(players[0], "Test Bolt Five", theirs), Response::RespOk);
    EXPECT_EQ(theirs->getDamage(), 5);
}

TEST_F(DamageAmountFormsTest, AllButOne)
{
    startGame();
    put(players[1], "Test All But One", ZoneNames::TABLE);
    ASSERT_EQ(boltTo(players[0], "Test Bolt Seven", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 39); // all but 1 prevented
    ASSERT_EQ(boltTo(players[0], "Test Bolt One", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 38); // 1 is not more than 1
    ASSERT_EQ(boltTo(players[0], "Test Bolt Three", players[2]), Response::RespOk);
    EXPECT_EQ(life(players[2]), 37);
}

TEST_F(DamageAmountFormsTest, MinusOneThenDouble)
{
    startGame();
    put(players[2], "Test Barrier", ZoneNames::TABLE);
    put(players[2], "Test Furnace", ZoneNames::TABLE);
    ASSERT_EQ(boltTo(players[0], "Test Bolt Three", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 36); // (3 - 1) * 2 = 4, not 3 * 2 - 1 = 5
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DamageAmountFormsTest, MinusNeverGoesBelowZero)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[2], "Test Barrier", ZoneNames::TABLE);
    }
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(boltTo(players[0], "Test Bolt Three", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40); // 3 - 3 = 0, and a fourth minus would not heal
    ASSERT_EQ(boltTo(players[0], "Test Bolt One", bear), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0); // 1 - 3 stays 0: nothing is dealt
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(DamageAmountFormsTest, CantBePreventedStopsHalvingButNotMinus)
{
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    put(players[1], "Test Halver", ZoneNames::TABLE);
    ASSERT_EQ(boltTo(players[0], "Test Bolt Five", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 35); // halving is prevention: all 5 land
    put(players[1], "Test All But One", ZoneNames::TABLE);
    ASSERT_EQ(boltTo(players[0], "Test Bolt Five", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 30); // all-but-one is prevention too
    put(players[1], "Test Barrier", ZoneNames::TABLE);
    ASSERT_EQ(boltTo(players[0], "Test Bolt Five", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 26); // minus one is not prevention: 5 - 1 = 4
}

TEST_F(DamageAmountFormsTest, BestOrderForSmallAmounts)
{
    startGame();
    put(players[1], "Test Halver", ZoneNames::TABLE);
    put(players[1], "Test Barrier", ZoneNames::TABLE);
    put(players[1], "Test Furnace", ZoneNames::TABLE);
    const rules::CardScriptLibrary &library = server.library;
    Server_Card *source = put(players[0], "Test Bolt One", ZoneNames::STACK);
    for (int amount = 1; amount <= 7; ++amount) {
        const int got =
            effectsupport::replacedDamageAmount(game, library, source, 0, players[1], nullptr, amount, false);
        EXPECT_EQ(got, bestOverOrders(amount, {0, 1, 2})) << "amount " << amount;
    }
    // The orders really differ: for 4, halving then doubling then minus one leaves 3, but the best order leaves 2.
    EXPECT_EQ(bestOverOrders(4, {0, 1, 2}), 2);
    EXPECT_EQ(((4 / 2) * 2) - 1, 3);
}

TEST_F(DamageAmountFormsTest, CombatDamageIsTripled)
{
    startGame();
    put(players[0], "Test City", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    typePt(attacker, "4/4");
    combatHit(attacker, 1);
    EXPECT_EQ(life(players[1]), 28); // 4 * 3
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DamageAmountFormsTest, CombatDamageIsHalvedForTheHolderOnly)
{
    startGame();
    put(players[1], "Test Halver", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    typePt(attacker, "5/5");
    combatHit(attacker, 1);
    EXPECT_EQ(life(players[1]), 38); // 3 of 5 prevented
}

TEST_F(DamageAmountFormsTest, CombatDamageToTheOtherOpponentIsNotHalved)
{
    startGame();
    put(players[1], "Test Halver", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    typePt(attacker, "5/5");
    combatHit(attacker, 2);
    EXPECT_EQ(life(players[2]), 35);
    EXPECT_EQ(life(players[1]), 40);
}

// #4188, #4189: Gisela, Blade of Goldnight, with both of her lines on one card.
TEST_F(DamageAmountFormsTest, GiselaDoublesASpellsDamageToOpponentsAndTheirPermanents)
{
    startGame();
    put(players[0], "Test Gisela", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    typePt(theirs, "9/9");
    ASSERT_EQ(boltTo(players[0], "Test Bolt Three", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 34);
    ASSERT_EQ(boltTo(players[0], "Test Bolt Three", theirs), Response::RespOk);
    EXPECT_EQ(theirs->getDamage(), 6);
    // "If a source would deal damage": another player's source counts too.
    ASSERT_EQ(boltTo(players[1], "Test Bolt Three", players[2]), Response::RespOk);
    EXPECT_EQ(life(players[2]), 34);
}

TEST_F(DamageAmountFormsTest, GiselaHalvesASpellsDamageToYouAndYourPermanents)
{
    startGame();
    put(players[0], "Test Gisela", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    typePt(mine, "9/9");
    ASSERT_EQ(boltTo(players[1], "Test Bolt Five", players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 38); // 3 of 5 prevented
    ASSERT_EQ(boltTo(players[1], "Test Bolt Five", mine), Response::RespOk);
    EXPECT_EQ(mine->getDamage(), 2);
}

TEST_F(DamageAmountFormsTest, TheCombatPreviewAndTheLogShowGiselasDoubling)
{
    startGame();
    put(players[0], "Test Gisela", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    typePt(attacker, "3/3");
    ASSERT_NO_FATAL_FAILURE(attackUnblocked(attacker, 1));
    int assigned = 0;
    EXPECT_EQ(previewedLife(1, &assigned), -6);
    EXPECT_EQ(assigned, 3); // what a deal is sent stays the creature's own damage
    EXPECT_EQ(life(players[1]), 40);
    ResponseContainer rc(0);
    GameEventStorage dealt;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, dealt), Response::RespOk);
    EXPECT_EQ(life(players[1]), 34);
    EXPECT_TRUE(summaryOf(dealt).contains("other effects change Test Bear's 3 damage to B to 6"))
        << summaryOf(dealt).toStdString();
}

TEST_F(DamageAmountFormsTest, TheCombatPreviewShowsGiselasHalving)
{
    startGame();
    put(players[1], "Test Gisela", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    typePt(attacker, "5/5");
    ASSERT_NO_FATAL_FAILURE(attackUnblocked(attacker, 1));
    EXPECT_EQ(previewedLife(1), -2); // 3 of 5 prevented
    ResponseContainer rc(0);
    GameEventStorage dealt;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, dealt), Response::RespOk);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_TRUE(summaryOf(dealt).contains("3 damage prevented")) << summaryOf(dealt).toStdString();
}

TEST_F(DamageAmountFormsTest, TheCombatPreviewCountsAShieldOnceAndUsesNothingUp)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    typePt(attacker, "5/5");
    addShield(1, -1, 2);
    ASSERT_NO_FATAL_FAILURE(attackUnblocked(attacker, 1));
    EXPECT_EQ(previewedLife(1), -3);
    EXPECT_EQ(previewedLife(1), -3); // asking twice gives the same answer
    ResponseContainer rc(0);
    GameEventStorage dealt;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, dealt), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
}

TEST_F(DamageAmountFormsTest, TheCombatPreviewCountsAShieldThatStopsOnlyCombatDamage)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    typePt(attacker, "5/5");
    addShield(1, -1, 2, true);
    ASSERT_NO_FATAL_FAILURE(attackUnblocked(attacker, 1));
    EXPECT_EQ(previewedLife(1), -3);
    EXPECT_FALSE(game->inCombatDamageStep()); // looking doesn't leave the game in the damage step
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
    // A spell isn't stopped by it, also after a preview.
    ASSERT_EQ(boltTo(players[0], "Test Bolt One", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(previewedLife(1), -3); // nothing was used up
    ResponseContainer rc(0);
    GameEventStorage dealt;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, dealt), Response::RespOk);
    EXPECT_EQ(life(players[1]), 36);
}

TEST_F(DamageAmountFormsTest, TheCombatPreviewShowsFog)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    typePt(attacker, "5/5");
    EndOfTurnBuff fog;
    fog.targetPlayerId = 1;
    fog.combatFog = true;
    fog.sourceName = "Test Fog";
    game->addEotBuffs({fog});
    ASSERT_NO_FATAL_FAILURE(attackUnblocked(attacker, 1));
    EXPECT_EQ(previewedLife(1), 0);
    ResponseContainer rc(0);
    GameEventStorage dealt;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, dealt), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

// The reported case: a 5/5 attacks Gisela's controller, whose 4/7 blocks it. 2 of the 5 damage lands on the 4/7, and
// its 4 damage to the attacker is doubled.
TEST_F(DamageAmountFormsTest, GiselaHalvesAndDoublesDamageBetweenABlockerAndItsAttacker)
{
    startGame();
    put(players[1], "Test Gisela", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    typePt(attacker, "5/9");
    typePt(blocker, "4/7");
    ASSERT_NO_FATAL_FAILURE(attackBlockedBy(attacker, 1, blocker));
    ResponseContainer rc(0);
    GameEventStorage dealt;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, dealt), Response::RespOk);
    EXPECT_EQ(blocker->getZone()->getName(), QString(ZoneNames::TABLE)) << summaryOf(dealt).toStdString();
    EXPECT_EQ(blocker->getDamage(), 2) << summaryOf(dealt).toStdString();
    EXPECT_EQ(attacker->getDamage(), 8) << summaryOf(dealt).toStdString();
}
