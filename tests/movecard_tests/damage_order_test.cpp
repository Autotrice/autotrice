/** @file damage_order_test.cpp
 *  @brief F2-2: the order replacement effects apply in (CR 616.1, the affected player chooses). A prevention shield
 *         comes off before any doubling, on effect and combat damage alike; -1/-1 counters take the fewest.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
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
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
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
    {"anybolt", "Name:Test Any Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"furnace", "Name:Test Furnace\nManaCost:2 R\nTypes:Enchantment\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card,Emblem | "
                "ValidTarget$ Permanent,Player | ReplaceWith$ DmgTwice | Description$ double\n"
                "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    {"tusk", "Name:Test Tusk\nManaCost:4 G\nTypes:Creature Dinosaur\nPT:4/4\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.Self | ValidTarget$ Player | "
             "IsCombat$ True | ReplaceWith$ DmgTwice | Description$ double\n"
             "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
             "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    {"doubler", "Name:Test Doubler\nManaCost:3 G\nTypes:Enchantment\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl | "
                "ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | Amount$ X\n"
                "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    {"lessener", "Name:Test Lessener\nManaCost:1 W\nTypes:Creature Human\nPT:2/1\n"
                 "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl | "
                 "ValidCounterType$ M1M1 | ReplaceWith$ AddOneLess | Description$ one less\n"
                 "SVar:AddOneLess:DB$ ReplaceCounter | ValidCounterType$ M1M1 | ChooseCounter$ True | Amount$ X\n"
                 "SVar:X:ReplaceCount$CounterNum/Minus.1\n"},
    {"wither1", "Name:Test Wither One\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ M1M1 | CounterNum$ 1\n"},
    {"wither2", "Name:Test Wither Two\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ M1M1 | CounterNum$ 2\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Permanent\n"},
    {"ripa", "Name:Test Rip A\nManaCost:1 W\nTypes:Enchantment\n"
             "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Card | "
             "ReplaceWith$ Exile | Description$ exile\n"
             "SVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"ripb", "Name:Test Rip B\nManaCost:W W\nTypes:Enchantment\n"
             "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Card.!token+OppOwn | "
             "ReplaceWith$ Exile | Description$ exile\n"
             "SVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"hander", "Name:Test Hander\nManaCost:2 U\nTypes:Enchantment\n"
               "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Card | "
               "ReplaceWith$ ToHand | Description$ hand\n"
               "SVar:ToHand:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Hand | Defined$ ReplacedCard\n"},
    {"constrictor", "Name:Test Constrictor\nManaCost:G G\nTypes:Creature Snake\nPT:2/2\n"
                    "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl | "
                    "ReplaceWith$ AddOneMore | Description$ one more\n"
                    "SVar:AddOneMore:DB$ ReplaceCounter | ChooseCounter$ True | Amount$ X\n"
                    "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"grow1", "Name:Test Grow One\nManaCost:G\nTypes:Sorcery\n"
              "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"lichshape", "Name:Test Lich Shape\nManaCost:3 G G\nTypes:Creature Plant Fungus\nPT:5/5\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
                  "Description$ counters instead\n"
                  "SVar:Counters:DB$ PutCounter | Defined$ Self | CounterType$ M1M1 | CounterNum$ X\n"
                  "SVar:X:ReplaceCount$DamageAmount\n"},
    {"venomshape", "Name:Test Venom Shape\nManaCost:W W W\nTypes:Creature Spirit\nPT:5/5\n"
                   "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
                   "PreventionEffect$ True | AlwaysReplace$ True | Description$ counters instead\n"
                   "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
                   "SVar:X:ReplaceCount$DamageAmount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name :
             {"Test Any Bolt", "Test Bear", "Test Furnace", "Test Tusk", "Test Doubler", "Test Lessener",
              "Test Wither One", "Test Wither Two", "Test Grow One", "Test Doom", "Test Rip A", "Test Rip B",
              "Test Hander", "Test Constrictor", "Test Lich Shape", "Test Venom Shape"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class DamageOrderTest : public ::testing::Test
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

    void addShield(int playerId, int cardId, int amount)
    {
        EndOfTurnBuff shield;
        shield.targetPlayerId = playerId;
        shield.targetCardId = cardId;
        shield.preventAmount = amount;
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
};

} // namespace

TEST_F(DamageOrderTest, ShieldComesOffBeforeTheDoublerOnAPlayer)
{
    startGame();
    put(players[2], "Test Furnace", ZoneNames::TABLE);
    addShield(1, -1, 3);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40); // 3 prevented first, nothing left to double
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->preventShieldOf(1, -1), 3);
}

TEST_F(DamageOrderTest, ABiggerShieldKeepsWhatTheDamageDoesNotUse)
{
    startGame();
    put(players[2], "Test Furnace", ZoneNames::TABLE);
    addShield(1, -1, 5);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->preventShieldOf(1, -1), 2); // only 3 used; doubling first would have used 5
}

TEST_F(DamageOrderTest, ASmallShieldStillPreventsBeforeTheDoubling)
{
    startGame();
    put(players[2], "Test Furnace", ZoneNames::TABLE);
    addShield(1, -1, 1);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 36); // (3 - 1) * 2
}

TEST_F(DamageOrderTest, ShieldOnACreatureComesOffBeforeTheDoubler)
{
    startGame();
    put(players[1], "Test Furnace", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setPT("9/9");
    addShield(1, bear->getId(), 3);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 3);
}

TEST_F(DamageOrderTest, ShieldIsOnlyForTheAffectedPlayer)
{
    startGame();
    put(players[2], "Test Furnace", ZoneNames::TABLE);
    addShield(1, -1, 3);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[2]), 34); // the third player has no shield: 3 doubled
    EXPECT_EQ(game->preventShieldOf(1, -1), 3);
}

TEST_F(DamageOrderTest, CombatMatchesSpellDamage)
{
    startGame();
    Server_Card *tusk = put(players[0], "Test Tusk", ZoneNames::TABLE);
    tusk->setPT("4/4");
    addShield(1, -1, 4);
    game->setActivePhase(5);
    Command_DeclareAttacker attack;
    attack.set_card_id(tusk->getId());
    attack.set_defender_player_id(1);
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
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    GameEventStorage dealt;
    {
        ResponseContainer rc(0);
        Command_DealCombatDamage deal;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, dealt), Response::RespOk);
    }
    EXPECT_EQ(life(players[1]), 40); // the 4 is prevented before it can be doubled
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->preventShieldOf(1, -1), 4);
}

TEST_F(DamageOrderTest, MinusOneCountersUseTheSmallest)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Doubler", ZoneNames::TABLE);
    put(players[1], "Test Lessener", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Wither One", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "-1/-1"), 0); // one minus one is none, and doubling none is none
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "-1/-1"), 0);
}

TEST_F(DamageOrderTest, MinusOneCountersOfTwoTakeOneLessFirst)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Doubler", ZoneNames::TABLE);
    put(players[1], "Test Lessener", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Wither Two", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "-1/-1"), 2); // (2 - 1) * 2, not 2 * 2 - 1
}

TEST_F(DamageOrderTest, PlusOneCountersStillTakeTheMost)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Doubler", ZoneNames::TABLE);
    put(players[1], "Test Lessener", ZoneNames::TABLE); // only reads -1/-1 counters
    Server_Card *spell = put(players[0], "Test Grow One", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
}

TEST_F(DamageOrderTest, TwoExileRedirectsExile)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Rip B", ZoneNames::TABLE);
    put(players[2], "Test Rip A", ZoneNames::TABLE);
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
}

// F2-5: the controller now picks between the lines (CR 616.1) instead of the server refusing; until they answer,
// nothing has moved.
TEST_F(DamageOrderTest, ExileAndHandAskTheControllerAndMoveNothingYet)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Hander", ZoneNames::TABLE);
    put(players[2], "Test Rip A", ZoneNames::TABLE);
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], doom, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), 0);
}

TEST_F(DamageOrderTest, NoCountersPlaceNoneEvenWithAPlusOneLine)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Constrictor", ZoneNames::TABLE);
    put(players[1], "Test Lessener", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Wither One", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "-1/-1"), 0); // one fewer first leaves none, and nothing more is added to none
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "-1/-1"), 0);
}

TEST_F(DamageOrderTest, PlusOneCounterIsNotReadByTheMinusOneCounterLine)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Constrictor", ZoneNames::TABLE);
    put(players[1], "Test Lessener", ZoneNames::TABLE); // reads only -1/-1 counters
    Server_Card *spell = put(players[0], "Test Grow One", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 2); // the constrictor line applies; the lessener line does not
}

TEST_F(DamageOrderTest, ShieldComesOffBeforeAMinusCounterLineForFewerCounters)
{
    startGame();
    Server_Card *hydra = put(players[1], "Test Lich Shape", ZoneNames::TABLE);
    addShield(1, hydra->getId(), 2);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, hydra), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(hydra->getDamage(), 0);
    EXPECT_EQ(countOf(hydra, "-1/-1"), 1); // 3 - 2 shield = 1 counter; counter line first would be 3
    EXPECT_EQ(game->preventShieldOf(1, hydra->getId()), 0);
}

TEST_F(DamageOrderTest, APositiveCounterLineLeavesTheShieldUnusedForMoreCounters)
{
    startGame();
    Server_Card *venom = put(players[1], "Test Venom Shape", ZoneNames::TABLE);
    addShield(1, venom->getId(), 2);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, venom), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(venom->getDamage(), 0);
    EXPECT_EQ(countOf(venom, "+1/+1"), 3); // the counter line first gives all 3 counters and keeps the shield
    EXPECT_EQ(game->preventShieldOf(1, venom->getId()), 2);
}
