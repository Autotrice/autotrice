/** @file combat_pt_in_play_test.cpp
 *  @brief Power, toughness and damage in a combat played with the commands a client sends (processGameCommand), read
 *         after every command, after undo and once combat is over. Uses made-up scripts only.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"redbear", "Name:Test Red Bear\nManaCost:1 R\nTypes:Creature Bear\nPT:2/2\n"},
    {"redox", "Name:Test Red Ox\nManaCost:1 R\nTypes:Creature Ox\nPT:2/6\n"},
    {"whiteox", "Name:Test White Ox\nManaCost:1 W\nTypes:Creature Ox\nPT:2/6\n"},
    {"proox", "Name:Test Pro Red Ox\nManaCost:1 W\nTypes:Creature Ox\nPT:2/6\nK:Protection from red\n"},
    {"probear", "Name:Test Pro Red Bear\nManaCost:1 W\nTypes:Creature Bear\nPT:2/2\nK:Protection from red\n"},
    {"redguard", "Name:Test Red Guard\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Protection from red | "
                 "Description$ Creatures you control have protection from red.\n"},
    {"exalted", "Name:Test Exalted Squire\nManaCost:W\nTypes:Creature Human Soldier\nPT:1/1\nK:Exalted\n"},
    {"bushido", "Name:Test Bushido Warrior\nManaCost:1 W\nTypes:Creature Human Warrior\nPT:2/4\nK:Bushido:1\n"},
    {"melee", "Name:Test Melee\nManaCost:1 R\nTypes:Creature Human Warrior\nPT:1/1\nK:Melee\n"},
    {"growth", "Name:Test Growth\nManaCost:G\nTypes:Instant\n"
               "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n"},
    {"banner", "Name:Test Banner\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ Continuous | Affected$ Creature.attacking+YouCtrl | AddPower$ 1 | AddToughness$ 1 | "
               "Description$ Attacking creatures you control get +1/+1.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString text = QString::fromLatin1(script[1]);
        for (int i = 0; i < 4; ++i) {
            deck.addCard(text.section(QLatin1Char('\n'), 0, 0).mid(5), "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CombatPtInPlayTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;
    static constexpr int kCombatDamage = 7;
    static constexpr int kMainTwo = 9;

    /// Sends @p command the way a client does, with everything the server does after a command.
    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Moves the game to @p phase, unless the server's own step advance already did.
    void goTo(int phase)
    {
        if (game->getActivePhase() != phase) {
            GameCommand command;
            command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
            ASSERT_EQ(send(players[0], command), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePhase(), phase);
    }

    Response::ResponseCode attack(const Server_Card *card, int defender = 1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_DeclareAttacker::ext);
        cmd->set_card_id(card->getId());
        cmd->set_defender_player_id(players[defender]->getPlayerId());
        cmd->set_defender_card_id(-1);
        return send(players[0], command);
    }

    Response::ResponseCode takeBack(const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_DeclareAttacker::ext);
        cmd->set_card_id(card->getId());
        cmd->set_remove(true);
        return send(players[0], command);
    }

    Response::ResponseCode block(const Server_Card *blocker, const Server_Card *attacker)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_DeclareBlocker::ext);
        cmd->set_card_id(blocker->getId());
        cmd->set_attacker_player_id(players[0]->getPlayerId());
        cmd->set_attacker_card_id(attacker->getId());
        return send(players[1], command);
    }

    Response::ResponseCode confirm(Server_Player *player, bool blockers)
    {
        GameCommand command;
        command.MutableExtension(Command_ConfirmCombat::ext)
            ->set_step(blockers ? Command_ConfirmCombat::BLOCKERS : Command_ConfirmCombat::ATTACKERS);
        return send(player, command);
    }

    Response::ResponseCode dealDamage()
    {
        GameCommand command;
        command.MutableExtension(Command_DealCombatDamage::ext)->set_preview(false);
        return send(players[0], command);
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode nextTurn()
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(players[0], command);
    }

    /// The player types @p pt on their own creature.
    Response::ResponseCode edit(Server_Player *player, const Server_Card *card, const char *pt)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrPT);
        cmd->set_attr_value(pt);
        return send(player, command);
    }

    /// Player 0 casts Test Growth on @p target (one of their creatures): the spell on the stack, aimed.
    Server_Card *growthOn(const Server_Card *target)
    {
        Server_Card *spell = put(players[0], "Test Growth", ZoneNames::STACK);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        EXPECT_EQ(send(players[0], command), Response::RespOk);
        return spell;
    }

    static bool onTable(Server_Player *player, const Server_Card *card)
    {
        for (const Server_Card *each : zone(player, ZoneNames::TABLE)->getCards()) {
            if (each == card) {
                return true;
            }
        }
        return false;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// @p attacker attacks player 1 and @p blocker blocks it, up to the combat damage step.
    void attackAndBlock(Server_Card *attacker, Server_Card *blocker)
    {
        goTo(kDeclareAttackers);
        ASSERT_EQ(attack(attacker), Response::RespOk);
        ASSERT_EQ(confirm(players[0], false), Response::RespOk);
        goTo(kDeclareBlockers);
        ASSERT_EQ(block(blocker, attacker), Response::RespOk);
        ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    }
};

TEST_F(CombatPtInPlayTest, ExaltedAttackingAlone)
{
    startGame();
    Server_Card *squire = put(players[0], "Test Exalted Squire");
    goTo(kDeclareAttackers);
    EXPECT_EQ(squire->getPT(), "1/1");
    ASSERT_EQ(attack(squire), Response::RespOk);
    EXPECT_EQ(squire->getPT(), "1/1");
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    EXPECT_EQ(squire->getPT(), "1/1") << "the trigger has not resolved";
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(squire->getPT(), "2/2");
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(squire->getPT(), "1/1");
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(squire->getPT(), "2/2");
    goTo(kDeclareBlockers);
    EXPECT_EQ(squire->getPT(), "2/2");
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    goTo(kCombatDamage);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(life(players[1]), 38);
    goTo(kMainTwo);
    EXPECT_EQ(squire->getPT(), "2/2") << "until end of turn, not end of combat";
    ASSERT_EQ(nextTurn(), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    EXPECT_EQ(squire->getPT(), "1/1");
}

TEST_F(CombatPtInPlayTest, BushidoOnABlocker)
{
    startGame();
    Server_Card *bushido = put(players[1], "Test Bushido Warrior");
    Server_Card *ox = put(players[0], "Test White Ox");
    attackAndBlock(ox, bushido);
    EXPECT_EQ(bushido->getPT(), "2/4") << "the trigger has not resolved";
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(resolve(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(bushido->getPT(), "3/5");
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(bushido->getPT(), "2/4");
    ASSERT_EQ(resolve(players[1], offers(players[1]).first()), Response::RespOk);
    goTo(kCombatDamage);
    EXPECT_EQ(bushido->getPT(), "3/5");
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(ox->getDamage(), 3) << "the pumped power";
    EXPECT_EQ(bushido->getDamage(), 2);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(ox->getDamage(), 0);
    EXPECT_EQ(bushido->getDamage(), 0);
    EXPECT_EQ(bushido->getPT(), "3/5");
    ASSERT_EQ(dealDamage(), Response::RespOk);
    goTo(kMainTwo);
    EXPECT_EQ(bushido->getPT(), "3/5");
    EXPECT_EQ(ox->getDamage(), 3);
    ASSERT_EQ(nextTurn(), Response::RespOk);
    EXPECT_EQ(bushido->getPT(), "2/4");
}

TEST_F(CombatPtInPlayTest, Melee)
{
    startGame();
    Server_Card *melee = put(players[0], "Test Melee");
    Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(melee, 1), Response::RespOk);
    ASSERT_EQ(attack(bear, 2), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    EXPECT_EQ(melee->getPT(), "1/1");
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(melee->getPT(), "3/3") << "two opponents attacked";
    EXPECT_EQ(bear->getPT(), "2/2");
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(melee->getPT(), "1/1");
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(confirm(players[2], true), Response::RespOk);
    goTo(kCombatDamage);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(life(players[2]), 38);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(melee->getPT(), "3/3");
    ASSERT_EQ(dealDamage(), Response::RespOk);
    goTo(kMainTwo);
    EXPECT_EQ(melee->getPT(), "3/3");
    ASSERT_EQ(nextTurn(), Response::RespOk);
    EXPECT_EQ(melee->getPT(), "1/1");
}

TEST_F(CombatPtInPlayTest, PumpOnAnAttacker)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ox = put(players[1], "Test White Ox");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    Server_Card *spell = growthOn(bear);
    EXPECT_EQ(bear->getPT(), "2/2");
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "5/5");
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "2/2");
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().first()), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "5/5");
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(ox, bear), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "5/5");
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    goTo(kCombatDamage);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(ox->getDamage(), 5);
    EXPECT_EQ(bear->getDamage(), 2);
    EXPECT_TRUE(onTable(players[0], bear)) << "a 5/5 with 2 damage lives";
    goTo(kMainTwo);
    EXPECT_EQ(bear->getPT(), "5/5");
    ASSERT_EQ(nextTurn(), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "2/2");
    EXPECT_TRUE(onTable(players[0], bear)) << "damage and pump end together";
}

// A pump put on before the attack is not lost by declaring, taking back and declaring again.
TEST_F(CombatPtInPlayTest, PumpBeforeTheAttackIsKept)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_EQ(resolve(players[0], growthOn(bear)), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "5/5");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "5/5");
    ASSERT_EQ(takeBack(bear), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "5/5");
    ASSERT_EQ(attack(bear), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "5/5");
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    goTo(kCombatDamage);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(life(players[1]), 35);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(bear->getPT(), "5/5");
    goTo(kMainTwo);
    EXPECT_EQ(bear->getPT(), "5/5");
}

TEST_F(CombatPtInPlayTest, CounterOnAnAttacker)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(bear->getId());
    cmd->set_counter_type("P1P1");
    cmd->set_counter_value(2);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "4/4");
    goTo(kDeclareBlockers);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    goTo(kCombatDamage);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(life(players[1]), 36);
    goTo(kMainTwo);
    EXPECT_EQ(bear->getPT(), "4/4");
}

TEST_F(CombatPtInPlayTest, NumbersThePlayerTyped)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ox = put(players[1], "Test White Ox");
    goTo(kDeclareAttackers);
    ASSERT_EQ(edit(players[0], bear, "4/5"), Response::RespOk);
    ASSERT_EQ(edit(players[1], ox, "3/9"), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "4/5");
    ASSERT_EQ(attack(bear), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "4/5");
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(resolve(players[0], growthOn(bear)), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "7/8") << "the pump adds to the typed number";
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "4/5");
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(ox, bear), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    goTo(kCombatDamage);
    EXPECT_EQ(ox->getPT(), "3/9");
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(ox->getDamage(), 4);
    EXPECT_EQ(bear->getDamage(), 3);
    EXPECT_TRUE(onTable(players[0], bear));
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(ox->getDamage(), 0);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(bear->getPT(), "4/5");
    ASSERT_EQ(dealDamage(), Response::RespOk);
    goTo(kMainTwo);
    EXPECT_EQ(bear->getPT(), "4/5");
    EXPECT_EQ(ox->getPT(), "3/9");
}

TEST_F(CombatPtInPlayTest, ProtectionFromTheOtherCreaturesColour)
{
    startGame();
    Server_Card *red = put(players[0], "Test Red Ox");
    Server_Card *pro = put(players[1], "Test Pro Red Ox");
    attackAndBlock(red, pro);
    goTo(kCombatDamage);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(pro->getDamage(), 0) << "red damage is prevented";
    EXPECT_EQ(red->getDamage(), 2) << "the protected creature still deals its own";
    EXPECT_EQ(red->getPT(), "2/6");
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(red->getDamage(), 0);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    goTo(kMainTwo);
    EXPECT_EQ(red->getDamage(), 2);
    EXPECT_EQ(pro->getDamage(), 0);
}

// The same with 2/2s: the red one takes lethal damage and dies, the protected one is untouched.
TEST_F(CombatPtInPlayTest, ProtectedCreatureKillsTheRedOne)
{
    startGame();
    Server_Card *red = put(players[0], "Test Red Bear");
    Server_Card *pro = put(players[1], "Test Pro Red Bear");
    attackAndBlock(red, pro);
    goTo(kCombatDamage);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_FALSE(onTable(players[0], red));
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(onTable(players[1], pro));
    EXPECT_EQ(pro->getDamage(), 0);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(CombatPtInPlayTest, GrantedProtectionFromTheOtherCreaturesColour)
{
    startGame();
    put(players[1], "Test Red Guard");
    Server_Card *red = put(players[0], "Test Red Ox");
    Server_Card *white = put(players[1], "Test White Ox");
    attackAndBlock(red, white);
    goTo(kCombatDamage);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(white->getDamage(), 0);
    EXPECT_EQ(red->getDamage(), 2);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(red->getDamage(), 0);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    goTo(kMainTwo);
    EXPECT_EQ(white->getDamage(), 0);
    EXPECT_EQ(red->getDamage(), 2);
}

// A static that reads "attacking" starts with the declaration, adds to a pump, and ends with combat.
TEST_F(CombatPtInPlayTest, AttackingBonusEndsWithCombat)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    EXPECT_EQ(bear->getPT(), "2/2");
    ASSERT_EQ(attack(bear), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "3/3");
    ASSERT_EQ(takeBack(bear), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "2/2") << "no longer attacking";
    ASSERT_EQ(attack(bear), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "3/3");
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(resolve(players[0], growthOn(bear)), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "6/6");
    goTo(kDeclareBlockers);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    goTo(kCombatDamage);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(life(players[1]), 34);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(bear->getPT(), "6/6");
    ASSERT_EQ(dealDamage(), Response::RespOk);
    goTo(kMainTwo);
    EXPECT_EQ(bear->getPT(), "5/5") << "the bonus goes with combat, the pump stays";
}

} // namespace
