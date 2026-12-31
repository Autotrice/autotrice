/** @file t8_485_damage_becomes_counters_test.cpp
 *  @brief t8-485 DAMAGE-COUNTERS: "prevent that damage and put that many counters instead" for the victim forms the
 *         cards use (self, another creature you control, a creature an opponent controls, the equipped creature), a
 *         held Effect's line, a fixed counter count, the monarch gate, damage that can't be prevented, and the
 *         refusal when two lines change one damage event.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_damage.h"
#include "game/game_config.h"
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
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

// The replacement lines below are the shapes of Vigor, Soul-Scar Mage, Panther Habit, Ironscale Hydra, Jared
// Carthalion, Brace for Impact and Gatta and Luzzu, with the card names replaced.
const char *kScripts[][2] = {
    {"anybolt", "Name:Test Any Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"vigor",
     "Name:Test Vigor\nManaCost:3 G G G\nTypes:Creature Elemental\nPT:6/6\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Creature.YouCtrl+Other | ReplaceWith$ Counters | "
     "PreventionEffect$ True | ExecuteMode$ PerTarget | Description$ x\n"
     "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
     "SVar:X:ReplaceCount$DamageAmount\n"},
    {"soulscar", "Name:Test Soul-Scar\nManaCost:R\nTypes:Creature Human Wizard\nPT:1/2\n"
                 "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl,Emblem.YouCtrl | "
                 "ValidTarget$ Creature.OppCtrl | ReplaceWith$ Counters | IsCombat$ False | ExecuteMode$ PerTarget | "
                 "Description$ x\n"
                 "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ M1M1 | CounterNum$ X\n"
                 "SVar:X:ReplaceCount$DamageAmount\n"},
    {"habit",
     "Name:Test Habit\nManaCost:4\nTypes:Artifact Equipment\nK:Equip:2\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.EquippedBy | ReplaceWith$ DBPutCounter | "
     "PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
     "SVar:DBPutCounter:DB$ PutCounter | Defined$ Equipped | CounterType$ P1P1 | CounterNum$ X\n"
     "SVar:X:ReplaceCount$DamageAmount\n"},
    {"ironscale", "Name:Test Ironscale\nManaCost:3 G G\nTypes:Creature Hydra\nPT:5/5\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ValidSource$ Creature | "
                  "IsCombat$ True | ReplaceWith$ Counters | PreventionEffect$ True | AlwaysReplace$ True | "
                  "ExecuteMode$ PerSource | Description$ x\n"
                  "SVar:Counters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"jared",
     "Name:Test Jared\nManaCost:R G W\nTypes:Creature Human Warrior\nPT:3/3\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | CheckDefinedPlayer$ You.isMonarch "
     "| ReplaceWith$ Counters | PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
     "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ Y\n"
     "SVar:Y:ReplaceCount$DamageAmount\n"},
    {"brace", "Name:Test Brace\nManaCost:1 W\nTypes:Instant\n"
              "A:SP$ Effect | ValidTgts$ Creature | ReplacementEffects$ BraceReplace | RememberObjects$ Targeted | "
              "ExileOnMoved$ Battlefield\n"
              "SVar:BraceReplace:Event$ DamageDone | ValidTarget$ Card.IsRemembered | ReplaceWith$ ImpactCounters | "
              "PreventionEffect$ True | Description$ x\n"
              "SVar:ImpactCounters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
              "SVar:X:ReplaceCount$DamageAmount\n"},
    {"gatta", "Name:Test Gatta\nManaCost:2 W\nTypes:Instant\n"
              "A:SP$ Effect | ValidTgts$ Creature | ReplacementEffects$ GattaReplace | RememberObjects$ Targeted | "
              "ExileOnMoved$ Battlefield\n"
              "SVar:GattaReplace:Event$ DamageDone | Prevent$ True | ActiveZones$ Command | "
              "ValidTarget$ Card.IsRemembered | ReplaceWith$ GattaCounters | Description$ x\n"
              "SVar:GattaCounters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
              "SVar:X:ReplaceCount$DamageAmount\n"},
    {"torment", "Name:Test Torment\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage | Description$ No.\n"},
    {"twolines", "Name:Test Two Lines\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\n"
                 "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ CountersA | "
                 "PreventionEffect$ True | Description$ x\n"
                 "SVar:CountersA:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
                 "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ CountersB | "
                 "PreventionEffect$ True | Description$ x\n"
                 "SVar:CountersB:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
                 "SVar:X:ReplaceCount$DamageAmount\n"},
    {"phytohydra", "Name:Test Phytohydra\nManaCost:2 G W W\nTypes:Creature Plant Hydra\nPT:1/1\n"
                   "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
                   "Description$ x\n"
                   "SVar:Counters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
                   "SVar:X:ReplaceCount$DamageAmount\n"},
    {"furnace", "Name:Test Furnace\nManaCost:1 R R R\nTypes:Enchantment\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Permanent,Player | ReplaceWith$ Dbl | "
                "Description$ x\n"
                "SVar:Dbl:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ ReplaceCount$DamageAmount/Twice\n"},
    {"doubling", "Name:Test Doubling\nManaCost:1 G\nTypes:Creature Beast\nPT:4/4\n"
                 "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
                 "PreventionEffect$ True | Description$ x\n"
                 "SVar:Counters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
                 "SVar:X:ReplaceCount$DamageAmount\n"
                 "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Dbl | "
                 "Description$ x\n"
                 "SVar:Dbl:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ ReplaceCount$DamageAmount/Twice\n"},
    {"antivenom", "Name:Test Anti-Venom\nManaCost:W W W\nTypes:Creature Spirit\nPT:5/5\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
                  "PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
                  "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
                  "SVar:X:ReplaceCount$DamageAmount\n"},
    {"shrinkhydra", "Name:Test Shrink Hydra\nManaCost:2 G\nTypes:Creature Hydra\nPT:3/3\n"
                    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
                    "Description$ x\n"
                    "SVar:Counters:DB$ PutCounter | Defined$ Self | CounterType$ M1M1 | CounterNum$ X\n"
                    "SVar:X:ReplaceCount$DamageAmount\n"},
    {"phantom", "Name:Test Phantom\nManaCost:2 G\nTypes:Creature Insect Spirit\nPT:0/0\nK:Trample\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Lose | "
                "PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
                "SVar:Lose:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"barrier", "Name:Test Barrier\nManaCost:2\nTypes:Artifact\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Permanent,Player | ReplaceWith$ Minus | "
                "Description$ x\n"
                "SVar:Minus:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ ReplaceCount$DamageAmount/Minus.1\n"},
    {"bigbolt", "Name:Test Big Bolt\nManaCost:1 R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Any Bolt", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Vigor", "main");
        deck.addCard("Test Soul-Scar", "main");
        deck.addCard("Test Habit", "main");
        deck.addCard("Test Ironscale", "main");
        deck.addCard("Test Jared", "main");
        deck.addCard("Test Brace", "main");
        deck.addCard("Test Gatta", "main");
        deck.addCard("Test Torment", "main");
        deck.addCard("Test Two Lines", "main");
        deck.addCard("Test Doubling", "main");
        deck.addCard("Test Phytohydra", "main");
        deck.addCard("Test Furnace", "main");
        deck.addCard("Test Anti-Venom", "main");
        deck.addCard("Test Shrink Hydra", "main");
        deck.addCard("Test Phantom", "main");
        deck.addCard("Test Barrier", "main");
        deck.addCard("Test Big Bolt", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageBecomesCountersTest : public ::testing::Test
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
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone = ZoneNames::TABLE)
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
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

    static QString combatRefusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::COMBAT_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// @p attacker (player 0's, made 2/2) attacks player 1 and @p blocker (made 5/5) blocks it; then the combat damage.
    Response::ResponseCode fight(Server_Card *attacker, Server_Card *blocker, GameEventStorage &dealt)
    {
        attacker->setPT("2/2");
        blocker->setPT("5/5");
        ResponseContainer rc(0);
        GameEventStorage ges;
        game->setActivePhase(5);
        Command_DeclareAttacker attack;
        attack.set_card_id(attacker->getId());
        attack.set_defender_player_id(1);
        attack.set_defender_card_id(-1);
        EXPECT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6);
        Command_DeclareBlocker block;
        block.set_card_id(blocker->getId());
        block.set_attacker_player_id(0);
        block.set_attacker_card_id(attacker->getId());
        EXPECT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        return players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, dealt);
    }

    static int counters(const Server_Card *card, const QString &type)
    {
        const int id = card->counterIdForType(type);
        return id < 0 ? 0 : card->getCounter(id);
    }

    static Server_Card *onTable(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Puts @p spell on the stack, aims it at @p target and resolves it.
    void castAt(Server_Player *caster, const QString &spellName, Server_ArrowTarget *target)
    {
        Server_Card *spell = put(caster, spellName, ZoneNames::STACK);
        ASSERT_EQ(arrow(caster, spell, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }

    /// Puts @p spell on the stack, aims it at @p target and resolves it, expecting the server to refuse it.
    QString castAtRefused(Server_Player *caster, const QString &spellName, Server_ArrowTarget *target)
    {
        Server_Card *spell = put(caster, spellName, ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        GameEventStorage ges;
        EXPECT_NE(resolve(caster, spell, ges), Response::RespOk);
        return refusalOf(ges);
    }

    /// Bolts @p target (1 damage) from @p caster.
    void bolt(Server_Player *caster, Server_ArrowTarget *target)
    {
        castAt(caster, "Test Any Bolt", target);
    }

    void attachTo(Server_Card *equipment, Server_Card *host)
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(equipment->getId());
        attach.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(equipment->getZone()->getPlayer()->cmdAttachCard(attach, rc, ges), Response::RespOk);
        ASSERT_EQ(equipment->getParentCard(), host);
    }
};

TEST_F(DamageBecomesCountersTest, VigorTurnsDamageToAnotherCreatureIntoCounters)
{
    startGame();
    Server_Card *vigor = put(players[0], "Test Vigor");
    Server_Card *bear = put(players[0], "Test Bear");
    bolt(players[1], bear);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(counters(bear, "+1/+1"), 1);
    EXPECT_EQ(counters(vigor, "+1/+1"), 0);
}

TEST_F(DamageBecomesCountersTest, VigorLetsUnpreventableDamageThrough)
{
    startGame();
    put(players[0], "Test Torment");
    put(players[0], "Test Vigor");
    Server_Card *bear = put(players[0], "Test Bear");
    bolt(players[1], bear);
    EXPECT_EQ(bear->getDamage(), 1);
    EXPECT_EQ(counters(bear, "+1/+1"), 0);
}

TEST_F(DamageBecomesCountersTest, SoulScarMageTurnsNoncombatDamageIntoMinusCounters)
{
    startGame();
    put(players[0], "Test Soul-Scar");
    Server_Card *victim = put(players[1], "Test Bear");
    Server_Card *boltCard = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], boltCard, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], boltCard, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(victim->getDamage(), 0);
    EXPECT_EQ(counters(victim, "-1/-1"), 1);
}

TEST_F(DamageBecomesCountersTest, SoulScarMageAppliesToDamageThatCantBePrevented)
{
    startGame();
    put(players[0], "Test Torment");
    put(players[0], "Test Soul-Scar");
    Server_Card *victim = put(players[1], "Test Bear");
    bolt(players[0], victim);
    EXPECT_EQ(victim->getDamage(), 0);
    EXPECT_EQ(counters(victim, "-1/-1"), 1);
}

TEST_F(DamageBecomesCountersTest, PantherHabitTurnsDamageToEquippedCreatureIntoCounters)
{
    startGame();
    Server_Card *habit = put(players[0], "Test Habit");
    Server_Card *bear = put(players[0], "Test Bear");
    attachTo(habit, bear);
    bolt(players[1], bear);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(counters(bear, "+1/+1"), 1);
}

TEST_F(DamageBecomesCountersTest, PantherHabitStaysManualWhenDamageCantBePrevented)
{
    startGame();
    put(players[0], "Test Torment");
    Server_Card *habit = put(players[0], "Test Habit");
    Server_Card *bear = put(players[0], "Test Bear");
    attachTo(habit, bear);
    // A prevention-into-counters line does not apply to damage that can't be prevented here: the spell path's
    // lethal-damage pass reads the displayed toughness without those counters, so the damage stays manual.
    EXPECT_FALSE(castAtRefused(players[1], "Test Any Bolt", bear).isEmpty());
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(counters(bear, "+1/+1"), 0);
}

TEST_F(DamageBecomesCountersTest, IronscaleHydraPutsOneFixedCounterFromCombatDamage)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *hydra = put(players[1], "Test Ironscale");
    attacker->setPT("2/2");
    hydra->setPT("5/5");
    game->setActivePhase(5);
    {
        Command_DeclareAttacker attack;
        attack.set_card_id(attacker->getId());
        attack.set_defender_player_id(1);
        attack.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    {
        Command_DeclareBlocker block;
        block.set_card_id(hydra->getId());
        block.set_attacker_player_id(0);
        block.set_attacker_card_id(attacker->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    {
        ResponseContainer rc(0);
        GameEventStorage dealt;
        Command_DealCombatDamage deal;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, dealt), Response::RespOk);
    }
    EXPECT_EQ(hydra->getDamage(), 0);
    EXPECT_EQ(counters(hydra, "+1/+1"), 1); // CounterNum$ 1, not the 2 damage
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(counters(hydra, "+1/+1"), 0);
}

TEST_F(DamageBecomesCountersTest, IronscaleHydraIgnoresNonCombatDamage)
{
    startGame();
    Server_Card *hydra = put(players[1], "Test Ironscale");
    bolt(players[0], hydra);
    EXPECT_EQ(hydra->getDamage(), 1);
    EXPECT_EQ(counters(hydra, "+1/+1"), 0);
}

TEST_F(DamageBecomesCountersTest, JaredCarthalionGetsCountersWhileItsControllerIsMonarch)
{
    startGame();
    Server_Card *jared = put(players[0], "Test Jared");
    GameEventStorage designation;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, players[0]->getPlayerId(), designation);
    bolt(players[1], jared);
    EXPECT_EQ(jared->getDamage(), 0);
    EXPECT_EQ(counters(jared, "+1/+1"), 1);
}

TEST_F(DamageBecomesCountersTest, JaredCarthalionTakesDamageWhenItsControllerIsNotMonarch)
{
    startGame();
    Server_Card *jared = put(players[0], "Test Jared");
    bolt(players[1], jared);
    EXPECT_EQ(jared->getDamage(), 1);
    EXPECT_EQ(counters(jared, "+1/+1"), 0);
}

TEST_F(DamageBecomesCountersTest, HeldEffectLineStaysManualForRememberedCreature)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    castAt(players[0], "Test Brace", bear);
    // The per-damage scan applies an Effect's "damage becomes counters" line, but the damage gate still refuses it.
    EXPECT_FALSE(castAtRefused(players[0], "Test Any Bolt", bear).isEmpty());
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(counters(bear, "+1/+1"), 0);
}

TEST_F(DamageBecomesCountersTest, HeldEffectLineWithPreventKeyStaysManual)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    castAt(players[0], "Test Gatta", bear);
    EXPECT_FALSE(castAtRefused(players[0], "Test Any Bolt", bear).isEmpty());
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(counters(bear, "+1/+1"), 0);
}

TEST_F(DamageBecomesCountersTest, TwoLinesWithTheSameCountersPutThemOnce)
{
    startGame();
    Server_Card *beast = put(players[0], "Test Two Lines");
    bolt(players[1], beast);
    EXPECT_EQ(beast->getDamage(), 0);
    EXPECT_EQ(counters(beast, "+1/+1"), 1);
}

TEST_F(DamageBecomesCountersTest, ACardsOwnLineTakesTheDoubledDamage)
{
    startGame();
    Server_Card *beast = put(players[0], "Test Doubling");
    bolt(players[1], beast);
    EXPECT_EQ(beast->getDamage(), 0);
    EXPECT_EQ(counters(beast, "+1/+1"), 2);
}

// #2837: Phytohydra with Furnace of Rath.
TEST_F(DamageBecomesCountersTest, PhytohydraWithADoublerGetsCountersAndNoDamage)
{
    startGame();
    put(players[2], "Test Furnace");
    Server_Card *hydra = put(players[0], "Test Phytohydra");
    bolt(players[1], hydra);
    EXPECT_EQ(hydra->getDamage(), 0);
    EXPECT_EQ(counters(hydra, "+1/+1"), 2);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(hydra->getDamage(), 0);
    EXPECT_EQ(counters(hydra, "+1/+1"), 0);
}

// #2837: either Vigor prevents the damage, and the other then has nothing left to replace.
TEST_F(DamageBecomesCountersTest, TwoVigorsPutTheCountersOnce)
{
    startGame();
    put(players[0], "Test Vigor");
    put(players[0], "Test Vigor");
    Server_Card *bear = put(players[0], "Test Bear");
    bolt(players[1], bear);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(counters(bear, "+1/+1"), 1);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(counters(bear, "+1/+1"), 0);
}

TEST_F(DamageBecomesCountersTest, TwoVigorsPutTheCountersOnceForCombatDamage)
{
    startGame();
    put(players[1], "Test Vigor");
    put(players[1], "Test Vigor");
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(fight(attacker, blocker, ges), Response::RespOk) << combatRefusalOf(ges).toStdString();
    EXPECT_EQ(blocker->getDamage(), 0);
    EXPECT_EQ(counters(blocker, "+1/+1"), 2);
}

// Vigor first gives one counter, the doubling first gives two: the creature's controller wants more +1/+1 counters.
TEST_F(DamageBecomesCountersTest, VigorWithADoublerTakesTheDoubledCounters)
{
    startGame();
    put(players[2], "Test Furnace");
    put(players[0], "Test Vigor");
    Server_Card *bear = put(players[0], "Test Bear");
    bolt(players[1], bear);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(counters(bear, "+1/+1"), 2);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(counters(bear, "+1/+1"), 0);
}

TEST_F(DamageBecomesCountersTest, VigorWithADoublerTakesTheDoubledCountersForCombatDamage)
{
    startGame();
    put(players[2], "Test Furnace");
    put(players[1], "Test Vigor");
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(fight(attacker, blocker, ges), Response::RespOk) << combatRefusalOf(ges).toStdString();
    EXPECT_EQ(blocker->getDamage(), 0);
    EXPECT_EQ(counters(blocker, "+1/+1"), 4); // the 2 damage doubles to 4 before Vigor prevents it
    EXPECT_EQ(attacker->getZone()->getName(), QString(ZoneNames::GRAVE));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(counters(blocker, "+1/+1"), 0);
    EXPECT_NE(onTable(players[0], "Test Bear"), nullptr);
}

// Vigor's +1/+1 counters or Soul-Scar Mage's -1/-1 counters: the creature's controller prefers the helpful ones.
TEST_F(DamageBecomesCountersTest, TwoLinesWithDifferentCountersPickTheHelpfulOrder)
{
    startGame();
    put(players[0], "Test Soul-Scar");
    put(players[1], "Test Vigor");
    Server_Card *bear = put(players[1], "Test Bear");
    bolt(players[0], bear);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(counters(bear, "+1/+1"), 1);
    EXPECT_EQ(counters(bear, "-1/-1"), 0);
}

// One counter whatever the amount is, so the doubling changes nothing.
TEST_F(DamageBecomesCountersTest, IronscaleHydraWithADoublerStillGetsOneCounter)
{
    startGame();
    put(players[2], "Test Furnace");
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *hydra = put(players[1], "Test Ironscale");
    GameEventStorage ges;
    ASSERT_EQ(fight(attacker, hydra, ges), Response::RespOk) << combatRefusalOf(ges).toStdString();
    EXPECT_EQ(hydra->getDamage(), 0);
    EXPECT_EQ(counters(hydra, "+1/+1"), 1);
}

// Anti-Venom with a damage doubler: doubling before the counter line gives the controller more +1/+1 counters.
TEST_F(DamageBecomesCountersTest, AntiVenomWithADoublerGetsTheLargerNumberOfCounters)
{
    startGame();
    put(players[2], "Test Furnace");
    Server_Card *venom = put(players[0], "Test Anti-Venom");
    bolt(players[1], venom);
    EXPECT_EQ(venom->getDamage(), 0);
    EXPECT_EQ(counters(venom, "+1/+1"), 2);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(counters(venom, "+1/+1"), 0);
}

// A -1/-1 counter line with a doubler: its controller applies its own line first and takes fewer counters.
TEST_F(DamageBecomesCountersTest, MinusCounterLineWithADoublerTakesTheFewerCounters)
{
    startGame();
    put(players[2], "Test Furnace");
    Server_Card *hydra = put(players[0], "Test Shrink Hydra");
    bolt(players[1], hydra);
    EXPECT_EQ(hydra->getDamage(), 0);
    EXPECT_EQ(counters(hydra, "-1/-1"), 1);
}

// The lethal check counts the -1/-1 counters the replacement put and removes the 0-toughness creature in the same
// resolve, so undo brings it back.
TEST_F(DamageBecomesCountersTest, MinusCountersThatReachZeroToughnessKillInsideTheResolve)
{
    startGame();
    Server_Card *hydra = put(players[0], "Test Shrink Hydra"); // 3/3
    castAt(players[1], "Test Big Bolt", hydra);                // 3 damage becomes three -1/-1 counters
    EXPECT_EQ(onTable(players[0], "Test Shrink Hydra"), nullptr);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    Server_Card *restored = onTable(players[0], "Test Shrink Hydra");
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(counters(restored, "-1/-1"), 0);
    EXPECT_EQ(restored->getDamage(), 0);
}

// Two wishes that point different ways: more +1/+1 counters needs the doubler first, less damage the minus first.
TEST_F(DamageBecomesCountersTest, ConflictingWishesRefuseWithANotice)
{
    startGame();
    Server_Card *venom = put(players[0], "Test Anti-Venom");
    put(players[0], "Test Barrier");
    put(players[2], "Test Furnace");
    Server_Card *source = put(players[2], "Test Any Bolt", ZoneNames::STACK);
    int countersOut = -1;
    QString counterType;
    QString refusal;
    const int left =
        effectsupport::replacedDamageAmount(game, server.library, source, 2, players[0], venom, 1, false, nullptr,
                                            nullptr, &countersOut, &counterType, 0, nullptr, true, &refusal);
    EXPECT_EQ(left, 1);
    EXPECT_EQ(countersOut, 0);
    EXPECT_TRUE(refusal.contains("resolve it by hand")) << refusal.toStdString();
}

// Phantom Nantuko (prevent the damage and remove a +1/+1 counter) and Vigor (prevent it and put that many +1/+1
// counters): the server asks the players to resolve the order by hand instead of applying both fixed orders.
TEST_F(DamageBecomesCountersTest, PhantomNantukoWithVigorRefusesWithANotice)
{
    startGame();
    put(players[1], "Test Vigor");
    Server_Card *phantom = put(players[1], "Test Phantom");
    ASSERT_TRUE(phantom->setCounterByType("+1/+1", 2));
    const QString reason = castAtRefused(players[0], "Test Any Bolt", phantom);
    EXPECT_TRUE(reason.contains("Test Phantom") && reason.contains("Test Vigor") &&
                reason.contains("resolve it by hand"))
        << reason.toStdString();
    EXPECT_EQ(counters(phantom, "+1/+1"), 2);
    EXPECT_EQ(phantom->getDamage(), 0);
}

} // namespace
