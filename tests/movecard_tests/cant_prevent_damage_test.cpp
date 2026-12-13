/** @file cant_prevent_damage_test.cpp
 *  @brief `Mode$ CantPreventDamage` (CR 615.12) on permanents and in Effects: shields, "prevent N" lines, Fog and
 *         protection do nothing to the damage it covers, in combat and from spells. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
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

#include <QSet>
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

const char *kScripts[][2] = {
    {"noprevent", "Name:Test Torment\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage | Description$ No.\n"},
    {"nocombat",
     "Name:Test Combat Torment\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage | IsCombat$ True\n"},
    {"oddlock", "Name:Test Odd Torment\nManaCost:2 R\nTypes:Artifact\n"
                "S:Mode$ CantPreventDamage | Affected$ Creature.IsRemembered\n"},
    {"brute", "Name:Test Brute\nManaCost:2 R\nTypes:Creature Avatar\nPT:2/2\n"
              "S:Mode$ CantPreventDamage | ValidSource$ Card.Self\n"},
    {"beast", "Name:Test Beast\nManaCost:2 R\nTypes:Creature Beast\nPT:2/2\n"
              "S:Mode$ CantPreventDamage | IsCombat$ True | ValidSource$ Creature.YouCtrl\n"},
    {"flare", "Name:Test Flare\nManaCost:R\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ STCantPrevent\n"
              "SVar:STCantPrevent:Mode$ CantPreventDamage\n"},
    {"crack",
     "Name:Test Crack\nManaCost:R\nTypes:Instant\n"
     "A:SP$ Effect | StaticAbilities$ STCantPrevent | SubAbility$ DBDamage\n"
     "SVar:STCantPrevent:Mode$ CantPreventDamage\nSVar:DBDamage:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"slash",
     "Name:Test Slash\nManaCost:R\nTypes:Instant\n"
     "A:SP$ Effect | StaticAbilities$ STCantPrevent | SubAbility$ DBDamage | "
     "ConditionPresent$ Creature.YouCtrl+powerGE4\n"
     "SVar:STCantPrevent:Mode$ CantPreventDamage\nSVar:DBDamage:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"sweep", "Name:Test Sweep\nManaCost:R\nTypes:Sorcery\nA:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 1\n"},
    {"fog", "Name:Test Fog\nManaCost:G\nTypes:Instant\nA:SP$ Fog\n"},
    {"helm", "Name:Test Helm\nManaCost:2 W\nTypes:Artifact\nR:Event$ DamageDone | ActiveZones$ Battlefield | "
             "ValidTarget$ You | ReplaceWith$ DBReplace | PreventionEffect$ True\n"
             "SVar:DBReplace:DB$ ReplaceDamage | Amount$ 1\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 R\nTypes:Artifact\nR:Event$ DamageDone | ActiveZones$ Battlefield | "
                "ValidTarget$ Permanent,Player | ReplaceWith$ DmgTwice\n"
                "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    {"knight", "Name:Test Pro Red\nManaCost:1 W\nTypes:Creature Knight\nPT:2/4\nK:Protection from red\n"},
    {"hydra", "Name:Test Prevent Hydra\nManaCost:3 G\nTypes:Creature Hydra\nPT:5/5\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
              "PreventionEffect$ True\n"
              "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
              "SVar:X:ReplaceCount$DamageAmount\n"},
    {"plant", "Name:Test Instead Hydra\nManaCost:3 G\nTypes:Creature Plant\nPT:5/5\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters\n"
              "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
              "SVar:X:ReplaceCount$DamageAmount\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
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

class CantPreventDamageTest : public ::testing::Test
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

    Server_Card *creature(int player, const QString &name, const QString &pt)
    {
        Server_Card *card = put(players[player], name, ZoneNames::TABLE);
        card->setPT(pt);
        return card;
    }

    /// Player 0 casts and resolves @p name, at @p target when given.
    Response::ResponseCode
    cast(const QString &name, Server_ArrowTarget *target = nullptr, GameEventStorage *out = nullptr)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (target) {
            EXPECT_EQ(arrow(players[0], spell, target), Response::RespOk);
        }
        GameEventStorage local;
        return resolve(players[0], spell, out ? *out : local);
    }

    /// Player 0 attacks player 1 with @p attackers, the first one blocked by @p blocker when given; damage is dealt.
    Response::ResponseCode
    fight(const QList<Server_Card *> &attackers, Server_Card *blocker = nullptr, GameEventStorage *out = nullptr)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_ConfirmCombat confirm;
        game->setActivePhase(5);
        for (Server_Card *attacker : attackers) {
            Command_DeclareAttacker attack;
            attack.set_card_id(attacker->getId());
            attack.set_defender_player_id(1);
            attack.set_defender_card_id(-1);
            EXPECT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
        }
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(0);
            block.set_attacker_card_id(attackers.first()->getId());
            EXPECT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
        }
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        Command_DealCombatDamage deal;
        return players[0]->cmdDealCombatDamage(deal, rc, out ? *out : ges);
    }
};
} // namespace

TEST_F(CantPreventDamageTest, SpellDamageIgnoresAShieldWhichStaysFullAndUndoes)
{
    startGame();
    Server_Card *torment = put(players[2], "Test Torment", ZoneNames::TABLE);
    shield(1, nullptr, 2);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Bolt", players[1], &ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(game->preventShieldOf(1, -1), 2);
    EXPECT_FALSE(hasNotice(ges, Event_GameLogNotice::DAMAGE_PREVENTED));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->preventShieldOf(1, -1), 2);

    // Face down, the permanent has no abilities; then, turned up again but gone, prevention is back too.
    torment->setFaceDown(true);
    ASSERT_EQ(cast("Test Bolt", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
}

TEST_F(CantPreventDamageTest, PreventionWorksAgainOnceTheStaticIsGone)
{
    startGame();
    Server_Card *torment = put(players[0], "Test Torment", ZoneNames::TABLE);
    put(players[1], "Test Helm", ZoneNames::TABLE);
    ASSERT_EQ(cast("Test Bolt", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
    CardToMove move;
    move.set_card_id(torment->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::TABLE), {&move},
                                   players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    shield(1, nullptr, 1);
    ASSERT_EQ(cast("Test Bolt", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 36); // 3, less 1 for the Helm and 1 for the shield
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
}

TEST_F(CantPreventDamageTest, CombatDamageIgnoresShieldPreventLineAndFog)
{
    startGame();
    put(players[2], "Test Combat Torment", ZoneNames::TABLE);
    put(players[1], "Test Helm", ZoneNames::TABLE);
    Server_Card *blocked = creature(0, "Test Bear", "2/2");
    Server_Card *free = creature(0, "Test Bear", "2/2");
    Server_Card *wall = creature(1, "Test Wall", "0/4");
    shield(1, wall, 1);
    shield(1, nullptr, 5);
    ASSERT_EQ(cast("Test Fog"), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(fight({blocked, free}, wall, &ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(wall->getDamage(), 2);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(game->preventShieldOf(1, wall->getId()), 1);
    EXPECT_EQ(game->preventShieldOf(1, -1), 5);
    EXPECT_FALSE(hasNotice(ges, Event_GameLogNotice::DAMAGE_PREVENTED));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->preventShieldOf(1, wall->getId()), 1);
}

TEST_F(CantPreventDamageTest, CombatOnlyLeavesSpellDamagePreventable)
{
    startGame();
    put(players[0], "Test Combat Torment", ZoneNames::TABLE);
    shield(1, nullptr, 2);
    ASSERT_EQ(cast("Test Bolt", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
}

TEST_F(CantPreventDamageTest, FogStillWorksWithoutOrWithAnUnreadStatic)
{
    startGame();
    put(players[0], "Test Odd Torment", ZoneNames::TABLE); // a parameter the server doesn't read: manual
    Server_Card *bear = creature(0, "Test Bear", "2/2");
    ASSERT_EQ(cast("Test Fog"), Response::RespOk);
    ASSERT_EQ(fight({bear}), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(CantPreventDamageTest, SelfCoversOnlyThatPermanentsDamage)
{
    startGame();
    Server_Card *brute = creature(0, "Test Brute", "2/2");
    Server_Card *bear = creature(0, "Test Bear", "2/2");
    ASSERT_EQ(cast("Test Fog"), Response::RespOk);
    ASSERT_EQ(fight({brute, bear}), Response::RespOk);
    EXPECT_EQ(life(players[1]), 38); // the Brute's 2; Fog stops the Bear's
    // Noncombat damage from the Brute too, but not from another source.
    int used = -1;
    EXPECT_EQ(effectsupport::replacedDamageAmount(game, server.library, brute, 0, players[1], nullptr, 3, false,
                                                  nullptr, nullptr, nullptr, nullptr, 2, &used),
              3);
    EXPECT_EQ(used, 0);
    EXPECT_EQ(effectsupport::replacedDamageAmount(game, server.library, bear, 0, players[1], nullptr, 3, false, nullptr,
                                                  nullptr, nullptr, nullptr, 2, &used),
              1);
    EXPECT_EQ(used, 2);
}

TEST_F(CantPreventDamageTest, YourCreaturesCoversOnlyTheControllersCombatDamage)
{
    startGame();
    put(players[0], "Test Beast", ZoneNames::TABLE);
    Server_Card *bear = creature(0, "Test Bear", "2/2");
    Server_Card *blocker = creature(1, "Test Bear", "2/2");
    shield(1, blocker, 1);
    shield(0, bear, 1);
    ASSERT_EQ(fight({bear}, blocker), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(0, bear->getId()), 0); // the blocker's damage is preventable
    EXPECT_EQ(bear->getDamage(), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_FALSE(effectsupport::damageCantBePrevented(game, server.library, bear, 0, false));
}

TEST_F(CantPreventDamageTest, ProtectionStopsTargetsButNotDamage)
{
    startGame();
    Server_Card *knight = creature(1, "Test Pro Red", "2/4");
    ASSERT_EQ(cast("Test Sweep"), Response::RespOk);
    EXPECT_EQ(knight->getDamage(), 0);
    put(players[0], "Test Torment", ZoneNames::TABLE);
    ASSERT_EQ(cast("Test Sweep"), Response::RespOk);
    EXPECT_EQ(knight->getDamage(), 1);
    // Combat: a red attacker's damage to it counts as well.
    Server_Card *brute = creature(0, "Test Brute", "2/2");
    ASSERT_EQ(fight({brute}, knight), Response::RespOk);
    EXPECT_EQ(knight->getDamage(), 3);
    // Targeting it with a red spell is still refused.
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    GameEventStorage ges;
    if (arrow(players[0], bolt, knight) == Response::RespOk) {
        resolve(players[0], bolt, ges);
    }
    EXPECT_EQ(knight->getDamage(), 3);
}

TEST_F(CantPreventDamageTest, TheEffectFormLastsUntilCleanup)
{
    startGame();
    ASSERT_EQ(cast("Test Flare"), Response::RespOk);
    shield(1, nullptr, 2);
    ASSERT_EQ(cast("Test Bolt", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(game->preventShieldOf(1, -1), 2);
    game->nextTurn();
    shield(1, nullptr, 2);
    ASSERT_EQ(cast("Test Bolt", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 36);
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
}

TEST_F(CantPreventDamageTest, UndoOfTheEffectBringsPreventionBack)
{
    startGame();
    ASSERT_EQ(cast("Test Flare"), Response::RespOk);
    EXPECT_TRUE(effectsupport::damageCantBePrevented(game, server.library, nullptr, -1, true));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(effectsupport::damageCantBePrevented(game, server.library, nullptr, -1, true));
    shield(1, nullptr, 2);
    ASSERT_EQ(cast("Test Bolt", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 39);
}

TEST_F(CantPreventDamageTest, ASpellsOwnDamageAfterItsEffectCantBePrevented)
{
    startGame();
    put(players[1], "Test Helm", ZoneNames::TABLE);
    shield(1, nullptr, 2);
    ASSERT_EQ(cast("Test Crack", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(game->preventShieldOf(1, -1), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->preventShieldOf(1, -1), 2);
    EXPECT_FALSE(effectsupport::damageCantBePrevented(game, server.library, nullptr, -1, false));
}

TEST_F(CantPreventDamageTest, AConditionOnTheEffectDecidesForTheSpellsOwnDamageToo)
{
    startGame();
    creature(0, "Test Bear", "2/2");
    shield(1, nullptr, 2);
    ASSERT_EQ(cast("Test Slash", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
    EXPECT_FALSE(effectsupport::damageCantBePrevented(game, server.library, nullptr, -1, false));
    creature(0, "Test Bear", "4/4");
    shield(1, nullptr, 2);
    ASSERT_EQ(cast("Test Slash", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(game->preventShieldOf(1, -1), 2);
    EXPECT_TRUE(effectsupport::damageCantBePrevented(game, server.library, nullptr, -1, false));
}

TEST_F(CantPreventDamageTest, DoublingAndCountersInsteadStillApply)
{
    startGame();
    put(players[0], "Test Torment", ZoneNames::TABLE);
    Server_Card *plant = creature(1, "Test Instead Hydra", "5/5");
    ASSERT_EQ(cast("Test Bolt", plant), Response::RespOk);
    EXPECT_EQ(plant->getDamage(), 0);
    EXPECT_EQ(plant->getCounter(plant->counterIdForType("+1/+1")), 3);
    put(players[0], "Test Doubler", ZoneNames::TABLE);
    shield(1, nullptr, 2);
    ASSERT_EQ(cast("Test Bolt", players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 34);
    EXPECT_EQ(game->preventShieldOf(1, -1), 2);
}

TEST_F(CantPreventDamageTest, PreventAndPutCountersPutsNoneForDamageThatWasNotPrevented)
{
    // "...for each 1 damage prevented this way" (no AlwaysReplace): against damage that can't be prevented nothing was
    // prevented, so the damage is dealt and no counters come (CR 615.12). The "that many" form is in
    // unpreventable_effects_test.
    startGame();
    Server_Card *hydra = creature(1, "Test Prevent Hydra", "9/9");
    ASSERT_EQ(cast("Test Bolt", hydra), Response::RespOk);
    const int counter = hydra->counterIdForType("+1/+1");
    EXPECT_EQ(hydra->getCounter(counter), 3);
    EXPECT_EQ(hydra->getDamage(), 0);
    put(players[0], "Test Torment", ZoneNames::TABLE);
    ASSERT_EQ(cast("Test Bolt", hydra), Response::RespOk);
    EXPECT_EQ(hydra->getDamage(), 3);
    EXPECT_EQ(hydra->getCounter(counter), 3);
    Server_Card *bear = creature(0, "Test Bear", "2/2");
    GameEventStorage ges;
    ASSERT_EQ(fight({bear}, hydra, &ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(hydra->getDamage(), 5);
    EXPECT_EQ(hydra->getCounter(counter), 3);
}
