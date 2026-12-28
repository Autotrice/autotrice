/** @file damage_replace_effect_test.cpp
 *  @brief C3a: DamageDone DB$ ReplaceEffect: C3a: DamageDone DB$ ReplaceEffect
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"guard", "Name:Test Guard\nManaCost:2 W\nTypes:Creature Human\nPT:2/6\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgSelf | "
              "DamageTarget$ Self\n"
              "SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card\n"},
    {"warden", "Name:Test Warden\nManaCost:2 W\nTypes:Creature Human\nPT:2/6\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You,Permanent.Other+YouCtrl | "
               "ReplaceWith$ DmgSelf | DamageTarget$ Self\n"
               "SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card\n"},
    // L8c: a permanent's own `Prevent$ True` line gated by IsPresent$ / CheckSVar$.
    {"ward",
     "Name:Test Ward\nManaCost:2 W\nTypes:Enchantment\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ You | "
     "IsPresent$ Creature.YouCtrl+Other | Description$ Prevent all damage to you while you control a creature.\n"},
    {"aegis", "Name:Test Aegis\nManaCost:1 W\nTypes:Enchantment\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Creature.YouCtrl | "
              "Description$ Prevent all damage to creatures you control.\n"},
    {"witness", "Name:Test Witness\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                "T:Mode$ DamageDone | ValidTarget$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"duet", "Name:Test Duet\nManaCost:2 W\nTypes:Enchantment\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ You | CheckSVar$ X | "
             "SVarCompare$ GE2 | Description$ Prevent all damage to you while you control two creatures.\n"
             "SVar:X:Count$Valid Creature.YouCtrl\n"},
    // L8c-DBReplace: "prevent X of that damage" where X is counted from the holder's side of the table.
    {"shieldx", "Name:Test Shieldx\nManaCost:2 W\nTypes:Enchantment\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DBReplace | "
                "PreventionEffect$ True | Description$ Prevent X of that damage.\n"
                "SVar:DBReplace:DB$ ReplaceDamage | Amount$ X\n"
                "SVar:X:Count$Valid Creature.YouCtrl\n"},
    // L8c-DBReplace: an amount-form line gated by `IsPresent$` (only while the holder is untapped).
    {"staff", "Name:Test Staff\nManaCost:2\nTypes:Artifact\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Creature | ValidTarget$ You | "
              "IsCombat$ True | ReplaceWith$ DBReplace | PreventionEffect$ True | IsPresent$ Card.Self+untapped | "
              "Description$ While untapped, prevent 1 of that combat damage.\n"
              "SVar:DBReplace:DB$ ReplaceDamage | Amount$ 1\n"},
    // S2b: `IsCombat$` lines see redirected combat damage as combat (and noncombat damage as noncombat).
    {"combatward", "Name:Test Combatward\nManaCost:2 W\nTypes:Enchantment\n"
                   "R:Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Creature.YouCtrl | "
                   "IsCombat$ True | Description$ Prevent all combat damage to creatures you control.\n"},
    {"peaceward", "Name:Test Peaceward\nManaCost:2 W\nTypes:Enchantment\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Creature.YouCtrl | "
                  "IsCombat$ False | Description$ Prevent all noncombat damage to creatures you control.\n"},
    // S2b/RX2: a once-only prevention of the redirected damage that also gains the prevented life.
    {"lifeshield", "Name:Test Lifeshield\nManaCost:W\nTypes:Instant\n"
                   "A:SP$ Effect | Name$ Test Lifeshield Shield | ReplacementEffects$ RPrevent\n"
                   "SVar:RPrevent:Event$ DamageDone | ValidTarget$ Creature.YouCtrl | ReplaceWith$ Gain | "
                   "PreventionEffect$ True | Description$ Prevent it.\n"
                   "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ Exile\n"
                   "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
                   "SVar:X:ReplaceCount$DamageAmount\n"},
    // RX3: once-only Effect: "the next time an instant or sorcery would deal damage to you this turn, that damage is
    // dealt to that source's controller instead."
    {"mirror", "Name:Test Mirror\nManaCost:W\nTypes:Instant\n"
               "A:SP$ Effect | Name$ Test Mirror Shield | ReplacementEffects$ RMirror\n"
               "SVar:RMirror:Event$ DamageDone | ValidSource$ Instant,Sorcery | ValidTarget$ You | "
               "ReplaceWith$ Redir | Description$ Redirect it.\n"
               "SVar:Redir:DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | "
               "VarType$ Player | SubAbility$ Exile\n"
               "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // RX3: the same for a creature's damage, combat included.
    {"turner", "Name:Test Turner\nManaCost:W\nTypes:Instant\n"
               "A:SP$ Effect | Name$ Test Turner Shield | ReplacementEffects$ RTurn\n"
               "SVar:RTurn:Event$ DamageDone | ValidSource$ Creature | ValidTarget$ You | "
               "ReplaceWith$ Redir | Description$ Redirect it.\n"
               "SVar:Redir:DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | "
               "VarType$ Player | SubAbility$ Exile\n"
               "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Guard", "main");
        deck.addCard("Test Warden", "main");
        deck.addCard("Test Ward", "main");
        deck.addCard("Test Aegis", "main");
        deck.addCard("Test Witness", "main");
        deck.addCard("Test Duet", "main");
        deck.addCard("Test Shieldx", "main");
        deck.addCard("Test Staff", "main");
        deck.addCard("Test Combatward", "main");
        deck.addCard("Test Peaceward", "main");
        deck.addCard("Test Lifeshield", "main");
        deck.addCard("Test Mirror", "main");
        deck.addCard("Test Turner", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageReplaceEffectTest : public ::testing::Test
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

    /// Casts a Test Bolt from @p caster at @p target and resolves it.
    Response::ResponseCode bolt(Server_Player *caster, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, "Test Bolt", ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }

    /// Attacks players[1] with @p attacker and deals combat damage.
    void attackPlayerOne(Server_Card *attacker)
    {
        game->setActivePhase(5);
        Command_DeclareAttacker attack;
        attack.set_card_id(attacker->getId());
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
        ResponseContainer rc(0);
        GameEventStorage dealt;
        Command_DealCombatDamage deal;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, dealt), Response::RespOk);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

TEST_F(DamageReplaceEffectTest, BoltAtThePlayerLandsOnTheHolderAndUndoRestores)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Guard");
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(guard->getDamage(), 3);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(guard->getDamage(), 0);
}

// S2b: prevention applies to the redirected damage too (it is an ordinary damage event).
TEST_F(DamageReplaceEffectTest, PreventionAppliesToTheRedirectedDamage)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Guard");
    put(players[1], "Test Aegis");
    ASSERT_TRUE(guard);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(guard->getDamage(), 0) << "the aegis prevents it";
}

// S2b: the redirected damage notes a DamageDone event, so "whenever a creature is dealt damage" triggers see it.
TEST_F(DamageReplaceEffectTest, RedirectedDamageNotesDamageDoneTriggers)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Guard");
    put(players[1], "Test Witness");
    ASSERT_TRUE(guard);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(guard->getDamage(), 3);
    int offers = 0;
    for (const Server_Card *card : players[1]->getZones().value(ZoneNames::STACK)->getCards()) {
        offers += card->isOfferedTrigger() ? 1 : 0;
    }
    EXPECT_EQ(offers, 1) << "the redirected damage must offer the DamageDone trigger";
}

// S2b: redirected combat damage is still combat for `IsCombat$ True` prevention lines.
TEST_F(DamageReplaceEffectTest, RedirectedCombatDamageIsPreventedByACombatOnlyLine)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Guard");
    put(players[1], "Test Combatward");
    Server_Card *attacker = put(players[0], "Test Bear");
    attacker->setPT("2/2");
    attackPlayerOne(attacker);
    EXPECT_EQ(guard->getDamage(), 0) << "the combat-only line prevents the redirected combat damage";
    EXPECT_EQ(life(players[1]), 40);
}

// S2b: and a `IsCombat$ False` line does not stop it.
TEST_F(DamageReplaceEffectTest, RedirectedCombatDamageIsNotStoppedByANonCombatLine)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Guard");
    put(players[1], "Test Peaceward");
    Server_Card *attacker = put(players[0], "Test Bear");
    attacker->setPT("2/2");
    attackPlayerOne(attacker);
    EXPECT_EQ(guard->getDamage(), 2) << "the noncombat-only line does not apply to combat damage";
    EXPECT_EQ(life(players[1]), 40);
}

// S2b/RX2: a once-only prevention of the redirected damage also gains its prevented life, and undo takes it back.
TEST_F(DamageReplaceEffectTest, OnceOnlyPreventionOfRedirectedDamageGainsLifeAndUndoes)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Guard");
    Server_Card *shield = put(players[1], "Test Lifeshield", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[1], shield, cast), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(guard->getDamage(), 0) << "the once-only line prevents it";
    EXPECT_EQ(life(players[1]), 43) << "and gains the 3 it prevented";
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(guard->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

TEST_F(DamageReplaceEffectTest, TheRedirectOnlyCoversTheHoldersController)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Guard");
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[2], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[2]), 37);
    EXPECT_EQ(guard->getDamage(), 0);
}

TEST_F(DamageReplaceEffectTest, OtherPermanentsFormRedirectsTheirDamageButNotTheHoldersOwn)
{
    startGame();
    Server_Card *warden = put(players[1], "Test Warden");
    warden->setPT("2/9");
    Server_Card *bear = put(players[1], "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], bear, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(warden->getDamage(), 3);
    GameEventStorage ges2;
    ASSERT_EQ(bolt(players[0], warden, ges2), Response::RespOk) << noticeText(ges2).toStdString();
    EXPECT_EQ(warden->getDamage(), 6); // damage to the holder itself is not redirected: it just takes it
}

TEST_F(DamageReplaceEffectTest, TwoHoldersAreRefusedAndNothingChanges)
{
    startGame();
    Server_Card *first = put(players[1], "Test Guard");
    Server_Card *second = put(players[1], "Test Warden");
    GameEventStorage ges;
    const Response::ResponseCode code = bolt(players[0], players[1], ges);
    EXPECT_NE(code, Response::RespOk); // the refusal leaves the spell on the stack, for the caster to do by hand
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(first->getDamage(), 0);
    EXPECT_EQ(second->getDamage(), 0);
}

TEST_F(DamageReplaceEffectTest, CombatDamageToThePlayerLandsOnTheHolderAndUndoRestores)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Guard");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    attackPlayerOne(bear);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(guard->getDamage(), 2);
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(guard->getDamage(), 0);
}

TEST_F(DamageReplaceEffectTest, GatedPreventionStopsTheDamageOnlyWhileTheGateHolds)
{
    startGame();
    put(players[1], "Test Ward");
    GameEventStorage open;
    ASSERT_EQ(bolt(players[0], players[1], open), Response::RespOk) << noticeText(open).toStdString();
    EXPECT_EQ(life(players[1]), 37); // no creature: the gate is closed, the damage is dealt
    put(players[1], "Test Bear");
    GameEventStorage shut;
    ASSERT_EQ(bolt(players[0], players[1], shut), Response::RespOk) << noticeText(shut).toStdString();
    EXPECT_EQ(life(players[1]), 37); // a creature: prevented
    ASSERT_EQ(undoResolve(players[0], shut), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
}

TEST_F(DamageReplaceEffectTest, GatedPreventionReadsACountSVar)
{
    startGame();
    put(players[1], "Test Duet");
    put(players[1], "Test Bear");
    GameEventStorage one;
    ASSERT_EQ(bolt(players[0], players[1], one), Response::RespOk) << noticeText(one).toStdString();
    EXPECT_EQ(life(players[1]), 37);
    put(players[1], "Test Bear");
    GameEventStorage two;
    ASSERT_EQ(bolt(players[0], players[1], two), Response::RespOk) << noticeText(two).toStdString();
    EXPECT_EQ(life(players[1]), 37); // two creatures: prevented
}

TEST_F(DamageReplaceEffectTest, GatedPreventionAppliesToCombatDamageToo)
{
    startGame();
    put(players[1], "Test Ward");
    put(players[1], "Test Bear");
    Server_Card *attacker = put(players[0], "Test Bear");
    attacker->setPT("2/2");
    attackPlayerOne(attacker);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DamageReplaceEffectTest, PreventXReadsTheCountFromTheHoldersSide)
{
    startGame();
    put(players[1], "Test Shieldx");
    GameEventStorage none;
    ASSERT_EQ(bolt(players[0], players[1], none), Response::RespOk) << noticeText(none).toStdString();
    EXPECT_EQ(life(players[1]), 37); // no creature: X is 0
    put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    GameEventStorage two;
    ASSERT_EQ(bolt(players[0], players[1], two), Response::RespOk) << noticeText(two).toStdString();
    EXPECT_EQ(life(players[1]), 36); // two creatures: 2 of the 3 prevented
    ASSERT_EQ(undoResolve(players[0], two), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
}

TEST_F(DamageReplaceEffectTest, PreventXNeverGoesBelowZero)
{
    startGame();
    put(players[1], "Test Shieldx");
    for (int i = 0; i < 4; ++i) {
        put(players[1], "Test Bear");
    }
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40); // 4 prevented of 3
}

TEST_F(DamageReplaceEffectTest, GatedPreventNAppliesOnlyWhileTheGateHolds)
{
    startGame();
    Server_Card *staff = put(players[1], "Test Staff");
    Server_Card *attacker = put(players[0], "Test Bear");
    attacker->setPT("2/2");
    attackPlayerOne(attacker);
    EXPECT_EQ(life(players[1]), 39); // untapped: 1 of the 2 prevented
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    staff->setTapped(true);
    GameEventStorage bolted;
    ASSERT_EQ(bolt(players[0], players[1], bolted), Response::RespOk) << noticeText(bolted).toStdString();
    EXPECT_EQ(life(players[1]), 37); // not combat damage: the line does not apply either way
}

TEST_F(DamageReplaceEffectTest, GatedPreventNIsOffWhileTheHolderIsTapped)
{
    startGame();
    Server_Card *staff = put(players[1], "Test Staff");
    staff->setTapped(true);
    Server_Card *attacker = put(players[0], "Test Bear");
    attacker->setPT("2/2");
    attackPlayerOne(attacker);
    EXPECT_EQ(life(players[1]), 38);
}

// RX3: casts @p name for @p caster and resolves it (an Effect that has no target).
#define CAST_EFFECT(caster, name)                                                                                      \
    do {                                                                                                               \
        Server_Card *effectCard_ = put(caster, name, ZoneNames::STACK);                                                \
        GameEventStorage effectEvents_;                                                                                \
        ASSERT_EQ(resolve(caster, effectCard_, effectEvents_), Response::RespOk);                                      \
    } while (0)

// RX3: a resolved once-only Effect sends the next instant's damage to its source's controller, is used up, and undo
// brings back the same Effect and the damage to the player.
TEST_F(DamageReplaceEffectTest, OnceOnlyEffectSendsTheDamageToTheSourceControllerThenEndsAndUndoRestores)
{
    startGame();
    CAST_EFFECT(players[1], "Test Mirror");
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const int effectId = game->getEffectStatics().first().id;
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[0]), 37);
    EXPECT_EQ(game->getEffectStatics().size(), 0);

    GameEventStorage second;
    ASSERT_EQ(bolt(players[0], players[1], second), Response::RespOk) << noticeText(second).toStdString();
    EXPECT_EQ(life(players[1]), 37); // used up: the next bolt is dealt as printed
    ASSERT_EQ(undoResolve(players[0], second), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);

    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().id, effectId);
}

// The line names instants and sorceries, so a bolt at someone else and a creature's damage leave the Effect alone.
TEST_F(DamageReplaceEffectTest, OnceOnlyEffectIgnoresDamageItDoesNotMatch)
{
    startGame();
    CAST_EFFECT(players[1], "Test Mirror");
    GameEventStorage elsewhere;
    ASSERT_EQ(bolt(players[0], players[2], elsewhere), Response::RespOk) << noticeText(elsewhere).toStdString();
    EXPECT_EQ(life(players[2]), 37);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    attackPlayerOne(bear);
    EXPECT_EQ(life(players[1]), 38); // a creature is not an instant or sorcery
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

// Two such Effects both hit the same damage: the order is the player's, so nothing changes.
TEST_F(DamageReplaceEffectTest, TwoOnceOnlyEffectsAreRefusedAndNothingChanges)
{
    startGame();
    CAST_EFFECT(players[1], "Test Mirror");
    CAST_EFFECT(players[1], "Test Mirror");
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    GameEventStorage ges;
    EXPECT_NE(bolt(players[0], players[1], ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(game->getEffectStatics().size(), 2);
}

// The damaged player's own prevention would also apply, so the redirect waits for the player to order them.
TEST_F(DamageReplaceEffectTest, OnceOnlyEffectWithAnotherPreventionIsRefused)
{
    startGame();
    put(players[1], "Test Ward");
    put(players[1], "Test Bear");
    CAST_EFFECT(players[1], "Test Mirror");
    GameEventStorage ges;
    EXPECT_NE(bolt(players[0], players[1], ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

// Combat: the creature's damage to the player goes to its controller, once; undo restores the Effect.
TEST_F(DamageReplaceEffectTest, OnceOnlyEffectRedirectsCombatDamageThenEndsAndUndoRestores)
{
    startGame();
    CAST_EFFECT(players[1], "Test Turner");
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const int effectId = game->getEffectStatics().first().id;
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    attackPlayerOne(bear);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[0]), 38);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().id, effectId);
}

// Combat: two attackers would both be redirected by the one line, which is one event, so the step is refused.
TEST_F(DamageReplaceEffectTest, OnceOnlyEffectIsRefusedWhenTwoAttackersWouldBothHitIt)
{
    startGame();
    CAST_EFFECT(players[1], "Test Turner");
    Server_Card *first = put(players[0], "Test Bear");
    Server_Card *second = put(players[0], "Test Bear");
    first->setPT("2/2");
    second->setPT("2/2");
    game->setActivePhase(5);
    ResponseContainer rc(0);
    GameEventStorage ges;
    for (Server_Card *attacker : {first, second}) {
        Command_DeclareAttacker attack;
        attack.set_card_id(attacker->getId());
        attack.set_defender_player_id(1);
        attack.set_defender_card_id(-1);
        ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
    }
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    game->setActivePhase(6);
    Command_ConfirmCombat blockers;
    blockers.set_step(Command_ConfirmCombat::BLOCKERS);
    ASSERT_EQ(players[1]->cmdConfirmCombat(blockers, rc, ges), Response::RespOk);
    GameEventStorage dealt;
    Command_DealCombatDamage deal;
    EXPECT_NE(players[0]->cmdDealCombatDamage(deal, rc, dealt), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

// Manual damage (a life change by hand) never uses the line up.
TEST_F(DamageReplaceEffectTest, ManualLifeChangeLeavesTheOnceOnlyEffect)
{
    startGame();
    CAST_EFFECT(players[1], "Test Mirror");
    players[1]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->setCount(35);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

TEST_F(DamageReplaceEffectTest, AutomationOffLeavesTheDamageToThePlayers)
{
    startGame(false, false);
    Server_Card *guard = put(players[1], "Test Guard");
    GameEventStorage ges;
    bolt(players[0], players[1], ges);
    EXPECT_EQ(guard->getDamage(), 0);
}

} // namespace
