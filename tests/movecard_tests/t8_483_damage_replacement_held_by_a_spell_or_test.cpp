/** @file t8_483_damage_replacement_held_by_a_spell_or_test.cpp
 *  @brief t8-483: a DamageDone replacement held by an Effect runs its body, not only a redirect
 *         (Soul Echo's "remove an echo counter instead"). Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // The Soul Echo shape: an Effect made by an upkeep trigger of a permanent, holding a DamageDone
    // replacement whose body removes counters from the Effect's source instead of dealing the damage.
    {"echoward", "Name:Test Echo Ward\nManaCost:1 W\nTypes:Enchantment\n"
                 "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigEffect | "
                 "TriggerDescription$ Remove an echo counter instead.\n"
                 "SVar:TrigEffect:DB$ Effect | Name$ Test Echo Shield | ReplacementEffects$ Damage | "
                 "Duration$ UntilYourNextUpkeep | ExileOnMoved$ Exile\n"
                 "SVar:Damage:Event$ DamageDone | ValidTarget$ You | ReplaceWith$ Counters | "
                 "Description$ Remove an echo counter instead.\n"
                 "SVar:Counters:DB$ RemoveCounter | Defined$ EffectSource | CounterType$ ECHO | CounterNum$ Y\n"
                 "SVar:Y:ReplaceCount$DamageAmount\n"},
    // The Soltari Guerrillas shape without its combat filter: the next time the creature would deal damage to an
    // opponent, it deals that damage to the remembered creature (here itself) instead.
    {"ox", "Name:Test Ox\nManaCost:3 G\nTypes:Creature Ox\nPT:2/6\n"},
    {"turn", "Name:Test Turn\nManaCost:W\nTypes:Instant\n"
             "A:SP$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ImprintCards$ ThisTargetedCard | "
             "ReplacementEffects$ RTurn\n"
             "SVar:RTurn:Event$ DamageDone | ValidSource$ Card.IsImprinted | ValidTarget$ Opponent | "
             "ReplaceWith$ DBTurn | Description$ It deals that damage to itself instead.\n"
             "SVar:DBTurn:DB$ DealDamage | CombatDamage$ True | NumDmg$ TurnX | Defined$ Remembered | "
             "DamageSource$ Imprinted\n"
             "SVar:TurnX:ReplaceCount$DamageAmount\n"},
    // t8-919 (Zhalfirin Crusader): the next 1 damage to this creature is dealt to the chosen target instead.
    {"crusader", "Name:Test Crusader\nManaCost:1 W\nTypes:Creature Knight\nPT:1/4\n"
                 "A:AB$ Effect | Cost$ 0 | ValidTgts$ Any | ReplacementEffects$ Zhal | RememberObjects$ Targeted | "
                 "Duration$ UntilHostLeavesPlayOrEOT | ExileOnMoved$ Battlefield\n"
                 "SVar:Zhal:Event$ DamageDone | ValidTarget$ Creature.EffectSource | ReplaceWith$ ZhalDmg | "
                 "DamageTarget$ Remembered\n"
                 "SVar:ZhalDmg:DB$ ReplaceSplitDamage | DamageTarget$ Remembered\n"},
    // The targeted creature deals 1 damage to each opponent, once or in two separate damage events.
    {"kick", "Name:Test Kick\nManaCost:R\nTypes:Instant\n"
             "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBKick\n"
             "SVar:DBKick:DB$ DealDamage | Defined$ Player.Opponent | NumDmg$ 1 | DamageSource$ Targeted\n"},
    {"twokick", "Name:Test Two Kick\nManaCost:R\nTypes:Instant\n"
                "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBKick\n"
                "SVar:DBKick:DB$ DealDamage | Defined$ Player.Opponent | NumDmg$ 1 | DamageSource$ Targeted | "
                "SubAbility$ DBAgain\n"
                "SVar:DBAgain:DB$ DealDamage | Defined$ Player.Opponent | NumDmg$ 1 | DamageSource$ Targeted\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Echo Ward", "main");
        deck.addCard("Test Ox", "main");
        deck.addCard("Test Turn", "main");
        deck.addCard("Test Kick", "main");
        deck.addCard("Test Two Kick", "main");
        deck.addCard("Test Crusader", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageReplacementHeldTest : public ::testing::Test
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
        return cast(caster, "Test Bolt", target, ges);
    }

    /// Casts @p name from @p caster at @p target and resolves it.
    Response::ResponseCode
    cast(Server_Player *caster, const char *name, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }

    /// Attacks @p defender with @p attacker and deals the combat damage.
    void attack(int attackerIndex, Server_Card *attacker, int defenderIndex)
    {
        game->setActivePlayer(players[attackerIndex]->getPlayerId());
        game->setActivePhase(5); // declare attackers
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(defenderIndex);
        declare.set_defender_card_id(-1);
        {
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[attackerIndex]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
            Command_ConfirmCombat confirm;
            confirm.set_step(Command_ConfirmCombat::ATTACKERS);
            ASSERT_EQ(players[attackerIndex]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
        game->setActivePhase(6); // declare blockers
        {
            ResponseContainer rc(0);
            GameEventStorage ges;
            Command_ConfirmCombat confirm;
            confirm.set_step(Command_ConfirmCombat::BLOCKERS);
            ASSERT_EQ(players[defenderIndex]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
        ResponseContainer rc(0);
        GameEventStorage dealt;
        Command_DealCombatDamage deal;
        ASSERT_EQ(players[attackerIndex]->cmdDealCombatDamage(deal, rc, dealt), Response::RespOk);
    }

    /// Puts a Test Echo Ward on @p player's battlefield, gives it @p echo echo counters and resolves its upkeep
    /// trigger into the Damage Effect.
    Server_Card *echoShield(Server_Player *player, int echo)
    {
        Server_Card *ward = put(player, "Test Echo Ward");
        if (!ward) {
            return nullptr;
        }
        EXPECT_TRUE(ward->setCounterByType(QStringLiteral("ECHO"), echo));
        game->setActivePlayer(player->getPlayerId());
        game->setActivePhase(1); // upkeep: the ward's trigger is offered
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        if (!stack || stack->getCards().isEmpty()) {
            ADD_FAILURE() << "no upkeep trigger offered";
            return ward;
        }
        GameEventStorage ges;
        EXPECT_EQ(resolve(player, stack->getCards().last(), ges), Response::RespOk);
        return ward;
    }

    static int echoCounters(Server_Card *card)
    {
        const int id = card ? card->counterIdForType(QStringLiteral("ECHO")) : -1;
        return id < 0 || !card ? 0 : card->getCounter(id);
    }

    /// Activates @p crusader's Effect ability aimed at @p target and resolves it.
    Response::ResponseCode aimCrusader(Server_Player *owner, Server_Card *crusader, Server_ArrowTarget *target)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(crusader->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = owner->cmdActivateAbility(cmd, rc, ges);
        Server_CardZone *stack = zone(owner, ZoneNames::STACK);
        if (code != Response::RespOk || !stack || stack->getCards().isEmpty()) {
            return code == Response::RespOk ? Response::RespContextError : code;
        }
        Server_Card *token = stack->getCards().last();
        EXPECT_EQ(arrow(owner, token, target), Response::RespOk);
        return resolve(owner, token, ges);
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

// The Effect-held line runs its body: the damage is replaced by removing echo counters, and undo restores them.
TEST_F(DamageReplacementHeldTest, EffectHeldChainRemovesEchoCountersInsteadOfTheDamageAndUndoRestores)
{
    startGame();
    Server_Card *ward = echoShield(players[1], 8);
    ASSERT_NE(ward, nullptr);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    bear->setPT("2/2");
    attack(0, bear, 1);
    EXPECT_EQ(life(players[1]), 40) << "the body replaces the damage";
    EXPECT_EQ(echoCounters(ward), 6) << "two counters for the 2 damage";
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(echoCounters(ward), 8);
    EXPECT_EQ(life(players[1]), 40);
}

// The Effect lasts the turn: a second damage event runs the same body again.
TEST_F(DamageReplacementHeldTest, EffectHeldChainRunsForEveryDamageEvent)
{
    startGame();
    Server_Card *ward = echoShield(players[1], 8);
    ASSERT_NE(ward, nullptr);
    for (Server_Card *bear : {put(players[0], "Test Bear"), put(players[0], "Test Bear")}) {
        ASSERT_NE(bear, nullptr);
        bear->setPT("2/2");
        attack(0, bear, 1);
    }
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(echoCounters(ward), 4);
}

// The line is `ValidTarget$ You`: another player's damage is dealt as usual and leaves the counters alone.
TEST_F(DamageReplacementHeldTest, EffectHeldChainIgnoresDamageToAnotherPlayer)
{
    startGame();
    Server_Card *ward = echoShield(players[2], 8);
    ASSERT_NE(ward, nullptr);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    bear->setPT("2/2");
    attack(0, bear, 1);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(echoCounters(ward), 8);
}

// Noncombat damage reaches the same Effect-held chain through hasDamageRedirectBody: a bolt's 3 damage removes
// three echo counters instead of the life, and undo restores both.
TEST_F(DamageReplacementHeldTest, EffectHeldChainRemovesEchoCountersFromNonCombatDamageAndUndoRestores)
{
    startGame();
    Server_Card *ward = echoShield(players[0], 8);
    ASSERT_NE(ward, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[0], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[0]), 40) << "the body replaces the noncombat damage";
    EXPECT_EQ(echoCounters(ward), 5) << "three counters for the 3 damage";
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(echoCounters(ward), 8);
    EXPECT_EQ(life(players[0]), 40);
}

// "The next time": one noncombat damage event is redirected for every player it would hit, then the Effect is used up
// and the next event is dealt normally. Undo puts the Effect back.
TEST_F(DamageReplacementHeldTest, OnceOnlyRedirectIsUsedUpByNonCombatDamageAndUndoRestoresIt)
{
    startGame();
    Server_Card *ox = put(players[0], "Test Ox");
    ASSERT_NE(ox, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Turn", ox, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(cast(players[0], "Test Kick", ox, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(ox->getDamage(), 2) << "the damage meant for both opponents";
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "used up";
    ASSERT_EQ(cast(players[0], "Test Kick", ox, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(life(players[2]), 39);
    EXPECT_EQ(ox->getDamage(), 2);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(ox->getDamage(), 0);
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "the Effect is back";
}

// Two damage events of one spell: only the first is redirected.
TEST_F(DamageReplacementHeldTest, OnceOnlyRedirectCoversOnlyTheFirstDamageOfASpell)
{
    startGame();
    Server_Card *ox = put(players[0], "Test Ox");
    ASSERT_NE(ox, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Turn", ox, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(cast(players[0], "Test Two Kick", ox, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(ox->getDamage(), 2);
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(life(players[2]), 39);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

// t8-919 Zhalfirin Crusader aimed at a player: 1 of the next damage to the Crusader goes to that player, the rest
// stays, and the Effect is spent after that damage.
TEST_F(DamageReplacementHeldTest, SplitRedirectToRememberedPlayerMovesOneDamageAndIsSpent)
{
    startGame();
    Server_Card *crusader = put(players[0], "Test Crusader");
    ASSERT_NE(crusader, nullptr);
    ASSERT_EQ(aimCrusader(players[0], crusader, players[1]), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[2], crusader, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 39) << "one damage dealt to the chosen player";
    EXPECT_EQ(crusader->getDamage(), 2) << "the rest stays on the Crusader";
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "spent";
    ASSERT_EQ(bolt(players[2], crusader, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 39);
}

// The same aimed at another creature.
TEST_F(DamageReplacementHeldTest, SplitRedirectToRememberedCreatureMovesOneDamage)
{
    startGame();
    Server_Card *crusader = put(players[0], "Test Crusader");
    Server_Card *ox = put(players[1], "Test Ox");
    ASSERT_NE(crusader, nullptr);
    ASSERT_NE(ox, nullptr);
    ASSERT_EQ(aimCrusader(players[0], crusader, ox), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[2], crusader, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(ox->getDamage(), 1);
    EXPECT_EQ(crusader->getDamage(), 2);
}

// The Effect is gone at end of turn.
TEST_F(DamageReplacementHeldTest, SplitRedirectEffectLapsesAtEndOfTurn)
{
    startGame();
    Server_Card *crusader = put(players[0], "Test Crusader");
    ASSERT_NE(crusader, nullptr);
    ASSERT_EQ(aimCrusader(players[0], crusader, players[1]), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(0);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[2], crusader, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(crusader->getDamage(), 3);
}

// Combat damage to the Crusader with the Effect active: the combat path can't deal the rest of a split, so it
// refuses (the damage is dealt by hand) instead of dropping the rest; nothing is sent on and the Effect stays.
TEST_F(DamageReplacementHeldTest, SplitRedirectRefusesCombatDamageInsteadOfDroppingTheRest)
{
    startGame();
    Server_Card *crusader = put(players[1], "Test Crusader");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(crusader, nullptr);
    ASSERT_NE(bear, nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(5);
    ASSERT_EQ(aimCrusader(players[1], crusader, players[2]), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    Command_DeclareAttacker declare;
    declare.set_card_id(bear->getId());
    declare.set_defender_player_id(1);
    declare.set_defender_card_id(-1);
    ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirmAtk;
    confirmAtk.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirmAtk, rc, ges), Response::RespOk);
    game->setActivePhase(6);
    Command_DeclareBlocker block;
    block.set_card_id(crusader->getId());
    block.set_attacker_player_id(0);
    block.set_attacker_card_id(bear->getId());
    block.set_force(true);
    ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirmBlk;
    confirmBlk.set_step(Command_ConfirmCombat::BLOCKERS);
    ASSERT_EQ(players[1]->cmdConfirmCombat(confirmBlk, rc, ges), Response::RespOk);
    Command_DealCombatDamage deal;
    players[0]->cmdDealCombatDamage(deal, rc, ges); // refuses with a notice, not half dealt
    EXPECT_EQ(life(players[2]), 40) << "life=" << life(players[2]) << " dmg=" << crusader->getDamage()
                                    << " notice=" << noticeText(ges).toStdString();
    EXPECT_EQ(crusader->getDamage(), 0) << "life=" << life(players[2]) << " dmg=" << crusader->getDamage();
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "the Effect is not used up by a refused damage";
}

} // namespace
