/** @file train_t8_588_damage_replacement_bodies_test.cpp
 *  @brief TRAIN-T8-588-DAMAGE-REPLACEMENT-BODIES: Focused slice tests
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
    {"wall", "Name:Test Wall\nManaCost:2\nTypes:Creature Wall\nPT:0/4\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // Curse of Bloodletting shape.
    {"curse",
     "Name:Test Curse\nManaCost:3 R R\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player.EnchantedBy | ReplaceWith$ DmgTwice\n"
     "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
     "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    // Desperate Gambit's win Effect: the next time an instant would deal damage this turn, it deals double instead.
    {"twice", "Name:Test Twice\nManaCost:R\nTypes:Instant\n"
              "A:SP$ Effect | Name$ Test Twice Effect | ReplacementEffects$ RTwice\n"
              "SVar:RTwice:Event$ DamageDone | ValidSource$ Instant | ReplaceWith$ DmgTwice | Description$ Double.\n"
              "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ WinX | SubAbility$ ExileEffect\n"
              "SVar:WinX:ReplaceCount$DamageAmount/Twice\n"
              "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // Desperate Gambit's losing Effect: the next time an instant would deal damage this turn, prevent that damage.
    {"stop",
     "Name:Test Stop\nManaCost:R\nTypes:Instant\n"
     "A:SP$ Effect | Name$ Test Stop Effect | ReplacementEffects$ RStop\n"
     "SVar:RStop:Event$ DamageDone | ValidSource$ Instant | ReplaceWith$ ExileEffect | PreventionEffect$ True | "
     "Description$ Prevent it.\n"
     "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // Excess damage to a creature spills to its controller (#3166).
    {"spill", "Name:Test Spill\nManaCost:R\nTypes:Instant\n"
              "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3 | ExcessDamage$ TargetedController\n"},
    // Multi-victim instant: hits every opponent in one damage step (#3166).
    {"quake", "Name:Test Quake\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | Defined$ Player.Opponent | NumDmg$ 3\n"},
    // Mixed sweep: every creature and every player (#3166, Rancid Earth shape).
    {"sweep", "Name:Test Sweep\nManaCost:R\nTypes:Instant\n"
              "A:SP$ DamageAll | NumDmg$ 1 | ValidCards$ Creature | ValidPlayers$ Player\n"},
    // Two-link instant: deals damage twice in separate steps of one resolve (#3166).
    {"doubletap", "Name:Test Double Tap\nManaCost:R\nTypes:Instant\n"
                  "A:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 3 | SubAbility$ Again\n"
                  "SVar:Again:DB$ DealDamage | Defined$ Targeted | NumDmg$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Curse", "Test Bolt", "Test Bolt", "Test Bolt", "Test Twice", "Test Quake",
                             "Test Sweep", "Test Double Tap", "Test Stop", "Test Spill", "Test Wall", "Test Wall"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 19; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8588DamageReplacementBodiesTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (auto *card = dynamic_cast<Server_Card *>(target)) {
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

    /// Casts @p name from @p caster at @p target and resolves it.
    Response::ResponseCode
    cast(Server_Player *caster, const char *name, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        if (!spell) {
            return Response::RespNameNotFound;
        }
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }

    static int size(Server_Player *player, const char *zoneName)
    {
        Server_CardZone *z = zone(player, zoneName);
        return z ? int(z->getCards().size()) : 0;
    }

    /// Player 0's @p attackers attack player 1, the first one blocked by @p blocker when given; damage is dealt.
    Response::ResponseCode fight(const QList<Server_Card *> &attackers, Server_Card *blocker, GameEventStorage &out)
    {
        ResponseContainer rc(0);
        Command_ConfirmCombat confirm;
        game->setActivePhase(5);
        for (Server_Card *attacker : attackers) {
            Command_DeclareAttacker attack;
            attack.set_card_id(attacker->getId());
            attack.set_defender_player_id(players[1]->getPlayerId());
            attack.set_defender_card_id(-1);
            EXPECT_EQ(players[0]->cmdDeclareAttacker(attack, rc, out), Response::RespOk);
        }
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, out), Response::RespOk);
        game->setActivePhase(6);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(players[0]->getPlayerId());
            block.set_attacker_card_id(attackers.first()->getId());
            EXPECT_EQ(players[1]->cmdDeclareBlocker(block, rc, out), Response::RespOk);
        }
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_EQ(players[1]->cmdConfirmCombat(confirm, rc, out), Response::RespOk);
        Command_DealCombatDamage deal;
        return players[0]->cmdDealCombatDamage(deal, rc, out);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *gec : ges.getGameEventList()) {
            const GameEvent &event = gec->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

} // namespace

namespace
{
int life(Server_Player *player)
{
    return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

} // namespace

// Curse of Bloodletting: damage to the enchanted player doubles; another player's damage does not.
TEST_F(T8588DamageReplacementBodiesTest, EnchantedPlayerTakesDoubleAndOthersDoNot)
{
    startGame();
    Server_Card *curse = put(players[1], "Test Curse");
    ASSERT_NE(curse, nullptr);
    curse->setEnchantedPlayerId(players[1]->getPlayerId());
    GameEventStorage first;
    ASSERT_EQ(cast(players[0], "Test Bolt", players[1], first), Response::RespOk) << noticeText(first).toStdString();
    EXPECT_EQ(life(players[1]), 40 - 6);
    GameEventStorage second;
    ASSERT_EQ(cast(players[0], "Test Bolt", players[2], second), Response::RespOk) << noticeText(second).toStdString();
    EXPECT_EQ(life(players[2]), 40 - 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(life(players[1]), 40 - 6);
}

// A curse enchanting someone else leaves this player's damage alone.
TEST_F(T8588DamageReplacementBodiesTest, CurseOnAnotherPlayerDoesNotDouble)
{
    startGame();
    Server_Card *curse = put(players[1], "Test Curse");
    ASSERT_NE(curse, nullptr);
    curse->setEnchantedPlayerId(players[2]->getPlayerId());
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Bolt", players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40 - 3);
}

// Desperate Gambit's win Effect: the next damage the source deals is doubled, then the Effect is used up; undo restores
// it.
TEST_F(T8588DamageReplacementBodiesTest, OnceOnlyDoubleDoublesTheNextDamageOnlyAndUndoes)
{
    startGame();
    Server_Card *twice = put(players[0], "Test Twice", ZoneNames::STACK);
    ASSERT_NE(twice, nullptr);
    GameEventStorage setup;
    ASSERT_EQ(resolve(players[0], twice, setup), Response::RespOk) << noticeText(setup).toStdString();
    GameEventStorage first;
    ASSERT_EQ(cast(players[0], "Test Bolt", players[1], first), Response::RespOk) << noticeText(first).toStdString();
    EXPECT_EQ(life(players[1]), 40 - 6);
    GameEventStorage second;
    ASSERT_EQ(cast(players[0], "Test Bolt", players[1], second), Response::RespOk) << noticeText(second).toStdString();
    EXPECT_EQ(life(players[1]), 40 - 9);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40 - 6);
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    // The Effect is back after undoing the doubled bolt: the next bolt doubles again.
    GameEventStorage again;
    ASSERT_EQ(cast(players[0], "Test Bolt", players[1], again), Response::RespOk) << noticeText(again).toStdString();
    EXPECT_EQ(life(players[1]), 40 - 6);
}

// #3166: one once-only doubler doubles damage to every victim of a single damage event.
TEST_F(T8588DamageReplacementBodiesTest, OnceOnlyDoubleDoublesEveryVictimOfOneDamageEvent)
{
    startGame();
    Server_Card *twice = put(players[0], "Test Twice", ZoneNames::STACK);
    ASSERT_NE(twice, nullptr);
    GameEventStorage setup;
    ASSERT_EQ(resolve(players[0], twice, setup), Response::RespOk) << noticeText(setup).toStdString();

    Server_Card *quake = put(players[0], "Test Quake", ZoneNames::STACK);
    ASSERT_NE(quake, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], quake, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40 - 6);
    EXPECT_EQ(life(players[2]), 40 - 6);
}

// #3166: with two damage links in one resolve, only the first link is doubled by a once-only doubler.
TEST_F(T8588DamageReplacementBodiesTest, OnceOnlyDoubleOnlyDoublesFirstDamageLinkInOneResolve)
{
    startGame();
    Server_Card *twice = put(players[0], "Test Twice", ZoneNames::STACK);
    ASSERT_NE(twice, nullptr);
    GameEventStorage setup;
    ASSERT_EQ(resolve(players[0], twice, setup), Response::RespOk) << noticeText(setup).toStdString();

    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Double Tap", players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40 - 6 - 3);
}

// #3166: one doubler doubles every creature and every player a single DamageAll link hits.
TEST_F(T8588DamageReplacementBodiesTest, OnceOnlyDoubleDoublesEveryCreatureAndPlayerOfOneDamageAll)
{
    startGame();
    Server_Card *bearA = put(players[1], "Test Wall");
    Server_Card *bearB = put(players[1], "Test Wall");
    ASSERT_NE(bearA, nullptr);
    ASSERT_NE(bearB, nullptr);
    Server_Card *twice = put(players[0], "Test Twice", ZoneNames::STACK);
    ASSERT_NE(twice, nullptr);
    GameEventStorage setup;
    ASSERT_EQ(resolve(players[0], twice, setup), Response::RespOk) << noticeText(setup).toStdString();

    Server_Card *sweep = put(players[0], "Test Sweep", ZoneNames::STACK);
    ASSERT_NE(sweep, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sweep, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(bearA->getDamage(), 2);
    EXPECT_EQ(bearB->getDamage(), 2);
    EXPECT_EQ(life(players[0]), 40 - 2);
    EXPECT_EQ(life(players[1]), 40 - 2);
}

// #3166: a once-only prevention stops the damage to every victim of a single damage event, not just the first.
TEST_F(T8588DamageReplacementBodiesTest, OnceOnlyPreventionStopsEveryVictimOfOneDamageEvent)
{
    startGame();
    Server_Card *stop = put(players[0], "Test Stop", ZoneNames::STACK);
    ASSERT_NE(stop, nullptr);
    GameEventStorage setup;
    ASSERT_EQ(resolve(players[0], stop, setup), Response::RespOk) << noticeText(setup).toStdString();

    Server_Card *quake = put(players[0], "Test Quake", ZoneNames::STACK);
    ASSERT_NE(quake, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], quake, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
    // The Effect is used up: the next damage goes through.
    GameEventStorage next;
    ASSERT_EQ(cast(players[0], "Test Bolt", players[1], next), Response::RespOk) << noticeText(next).toStdString();
    EXPECT_EQ(life(players[1]), 40 - 3);
}

// #3166: the excess a doubled hit spills to the creature's controller is not doubled a second time.
TEST_F(T8588DamageReplacementBodiesTest, OnceOnlyDoubleDoesNotDoubleTheExcessSpilledToTheController)
{
    startGame();
    Server_Card *wall = put(players[1], "Test Wall");
    ASSERT_NE(wall, nullptr);
    Server_Card *twice = put(players[0], "Test Twice", ZoneNames::STACK);
    ASSERT_NE(twice, nullptr);
    GameEventStorage setup;
    ASSERT_EQ(resolve(players[0], twice, setup), Response::RespOk) << noticeText(setup).toStdString();

    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Spill", wall, ges), Response::RespOk) << noticeText(ges).toStdString();
    // 3 doubled to 6; the 4-toughness wall absorbs 4 (and dies), the remaining 2 goes to its controller once.
    EXPECT_EQ(life(players[1]), 40 - 2);
}
