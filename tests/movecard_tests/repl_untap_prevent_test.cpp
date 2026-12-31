/** @file combat_damage_test.cpp
 *  @brief Tests for combat slices S3 and S4: Command_DealCombatDamage to players and creatures (plan, deal, undo).
 * Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/effect_support_damage.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mutators.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"},
    {"shield", "Name:Test Shield\nManaCost:1 W\nTypes:Enchantment\nR:Event$ DamageDone | ActiveZones$ Battlefield | "
               "Prevent$ True | ValidTarget$ You\n"},
    {"nomad", "Name:Test Nomad\nManaCost:1 R\nTypes:Creature Nomad\nPT:1/1\nR:Event$ DamageDone | Prevent$ True | "
              "ValidSource$ Creature.Bear | ValidTarget$ Creature.Self\n"},
    {"cond", "Name:Test Cond\nManaCost:1 W\nTypes:Enchantment\nR:Event$ DamageDone | ActiveZones$ Battlefield | "
             "Prevent$ True | ValidTarget$ You | PlayerTurn$ False\n"},
    {"sanctuary", "Name:Test Sanctuary\nManaCost:2 W\nTypes:Enchantment\nR:Event$ DamageDone | ActiveZones$ "
                  "Battlefield | Prevent$ True | ValidTarget$ You | PlayerTurn$ True\n"},
    {"giant", "Name:Test Giant\nManaCost:4 R R\nTypes:Creature Giant\nPT:7/7\nR:Event$ DamageDone | ActiveZones$ "
              "Battlefield | Prevent$ True | ValidTarget$ Card.Self | DamageAmount$ LE3\n"},
    {"armor", "Name:Test Armor\nManaCost:1 W\nTypes:Enchantment Aura\nR:Event$ DamageDone | ActiveZones$ Battlefield | "
              "Prevent$ True | ValidTarget$ Creature.EnchantedBy | ValidSource$ Card.ChosenColor\n"},
    {"bind", "Name:Test Bind\nManaCost:1 U\nTypes:Enchantment Aura\nR:Event$ Untap | ActiveZones$ Battlefield | "
             "ValidCard$ Creature.EnchantedBy | ValidStepTurnToController$ You | Layer$ CantHappen\n"},
    {"netwall", "Name:Test Netwall\nManaCost:2\nTypes:Creature Wall\nPT:0/4\nR:Event$ DamageDone | Prevent$ True | "
                "ValidSource$ Creature.blockedBySource | ValidTarget$ Creature.Self\n"},
    {"thorn", "Name:Test Thorn\nManaCost:2\nTypes:Creature Wall\nPT:0/4\nR:Event$ DamageDone | Prevent$ True | "
              "ValidSource$ Creature.blockingSource | ValidTarget$ Creature.Self\n"},
    {"dome", "Name:Test Dome\nManaCost:2\nTypes:Enchantment\nR:Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ "
             "True | ValidSource$ Spell | ValidTarget$ You\n"},
    {"snare", "Name:Test Snare\nManaCost:2\nTypes:Enchantment\nR:Event$ Untap | ActiveZones$ Battlefield | ValidCard$ "
              "Creature.Bear | ValidStepTurnToController$ You | Layer$ CantHappen | IsPresent$ Ogre.YouCtrl\n"},
    {"tide", "Name:Test Tide\nManaCost:2\nTypes:Enchantment\nR:Event$ Untap | ActiveZones$ Battlefield | ValidCard$ "
             "Creature.ChosenType | ValidStepTurnToController$ You | Layer$ CantHappen\n"},
    {"mire", "Name:Test Mire\nManaCost:2\nTypes:Enchantment\nR:Event$ Untap | ActiveZones$ Battlefield | ValidCard$ "
             "Creature.Bear | Layer$ CantHappen\n"},
    // S5a: an Effect's prevention line filtered by Card.EffectSource (the card holding the Effect).
    {"warden", "Name:Test Warden\nManaCost:2 W\nTypes:Creature Warden\nPT:1/4\nA:AB$ Effect | Cost$ 0 | "
               "ReplacementEffects$ RGuard | Duration$ UntilHostLeavesPlayOrEOT\n"
               "SVar:RGuard:Event$ DamageDone | ValidTarget$ Card.EffectSource | Prevent$ True\n"},
    // S5a: a CheckSVar$ / SVarCompare$ gate on a CantPreventDamage static.
    {"gated", "Name:Test Gated\nManaCost:1 R\nTypes:Creature Gated\nPT:2/2\n"
              "S:Mode$ CantPreventDamage | ValidSource$ Card.Self | CheckSVar$ X | SVarCompare$ GE40\n"
              "SVar:X:Count$YourLifeTotal\n"},
    // S5a: a spell's own line, active only while it is on the stack (EffectZone$ Stack).
    {"stacker", "Name:Test Stacker\nManaCost:1 R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"
                "S:Mode$ CantPreventDamage | ValidSource$ Spell.Self | EffectZone$ Stack | CheckSVar$ X | "
                "SVarCompare$ EQ0\nSVar:X:Count$ValidExile Card.YouOwn\n"},
    // S5a: PreventDamage shields that run a follow-up on the damage they prevented.
    {"glow", "Name:Test Glow\nManaCost:1 W\nTypes:Instant\nA:SP$ PreventDamage | ValidTgts$ Any | Amount$ 3 | "
             "PreventionSubAbility$ GlowGain | ShieldEffectTarget$ You\n"
             "SVar:GlowGain:DB$ GainLife | Defined$ ShieldEffectTarget | LifeAmount$ PreventedDamage\n"},
    {"temper", "Name:Test Temper\nManaCost:1 W\nTypes:Instant\nA:SP$ PreventDamage | ValidTgts$ Creature | "
               "Amount$ 3 | PreventionSubAbility$ EvenTemper | ShieldEffectTarget$ Targeted\n"
               "SVar:EvenTemper:DB$ PutCounter | Defined$ ShieldEffectTarget | CounterType$ P1P1 | "
               "CounterNum$ PreventedDamage\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear",      "Test Bear",  "Test Ogre",   "Test Shield", "Test Nomad",   "Test Cond",
                             "Test Sanctuary", "Test Giant", "Test Armor",  "Test Bind",   "Test Netwall", "Test Thorn",
                             "Test Dome",      "Test Snare", "Test Tide",   "Test Mire",   "Test Warden",  "Test Gated",
                             "Test Stacker",   "Test Glow",  "Test Temper", "Test Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

QList<Event_CombatChanged> combatEventsOf(const GameEventStorage &ges)
{
    QList<Event_CombatChanged> result;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_CombatChanged::ext)) {
            result.append(item->getGameEvent().GetExtension(Event_CombatChanged::ext));
        }
    }
    return result;
}

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;
constexpr int kMain2 = 9;

class CombatDamageTest : public ::testing::Test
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

    bool commanderRules = false;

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
                          .commanderRules = commanderRules,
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield.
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
                            // The server only knows P/T from the client's card database; tests set it.
                            static const QMap<QString, QString> pts = {
                                {"Test Bear", "2/2"},    {"Test Ogre", "3/3"},     {"Test Striker", "2/2"},
                                {"Test Duelist", "3/1"}, {"Test Vampire", "2/3"},  {"Test Plague Rat", "2/2"},
                                {"Test Toxic", "1/1"},   {"Test Star", "*/2"},     {"Test Wall", "0/4"},
                                {"Test Spider", "1/3"},  {"Test Trampler", "4/4"}, {"Test Assassin", "1/1"},
                                {"Test Golem", "3/3"},   {"Test Giant", "7/7"},    {"Test Netwall", "0/4"},
                                {"Test Thorn", "0/4"},   {"Test Warden", "1/4"},   {"Test Gated", "2/2"}};
                            moved->setPT(pts.value(name));
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode declare(Server_Player *player,
                                          const Server_Card *card,
                                          int defenderPlayer,
                                          GameEventStorage &ges,
                                          int defenderCard = -1,
                                          bool force = false,
                                          bool remove = false)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defenderPlayer);
        cmd.set_defender_card_id(defenderCard);
        cmd.set_force(force);
        cmd.set_remove(remove);
        ResponseContainer rc(0);
        return player->cmdDeclareAttacker(cmd, rc, ges);
    }

    static Response::ResponseCode confirm(Server_Player *player, GameEventStorage &ges, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    static Response::ResponseCode block(Server_Player *player,
                                        const Server_Card *card,
                                        int attackerPlayer,
                                        int attackerCard,
                                        GameEventStorage &ges,
                                        bool force = false,
                                        bool remove = false)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_attacker_player_id(attackerPlayer);
        cmd.set_attacker_card_id(attackerCard);
        cmd.set_force(force);
        cmd.set_remove(remove);
        ResponseContainer rc(0);
        return player->cmdDeclareBlocker(cmd, rc, ges);
    }

    static Response::ResponseCode
    confirmBlocks(Server_Player *player, GameEventStorage &ges, bool unconfirm = false, bool force = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        cmd.set_unconfirm(unconfirm);
        cmd.set_force(force);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    /// Declares @p attacker (player 0) at player 1, confirms the attackers and moves to declare blockers.
    void attackAndAdvance(const QList<Server_Card *> &attackers)
    {
        game->setActivePhase(kDeclareAttackers);
        for (Server_Card *card : attackers) {
            declareOk(card);
        }
        GameEventStorage ges;
        ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    /// Declares @p card against player 1 and expects it to work.
    void declareOk(Server_Card *card, int defender = 1, int defenderCard = -1)
    {
        GameEventStorage ges;
        ASSERT_EQ(declare(players[0], card, defender, ges, defenderCard), Response::RespOk);
    }

    int attackCount() const
    {
        return game->getCombat().getAttacks().size();
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    static Response::ResponseCode undoResolve(Server_Player *player, QString *reason = nullptr)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdUndoResolve(cmd, rc, ges);
        if (reason) {
            for (const auto *item : ges.getGameEventList()) {
                const GameEvent &event = item->getGameEvent();
                if (event.HasExtension(Event_GameLogNotice::ext) &&
                    event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                        Event_GameLogNotice::UNDO_RESOLVE_FAILED) {
                    *reason = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
                }
            }
        }
        return code;
    }
};

static Response::ResponseCode dealRaw(Server_Player *player,
                                      GameEventStorage &ges,
                                      ResponseContainer &rc,
                                      bool preview = false,
                                      const QList<CombatAssignment> &assignments = {})
{
    Command_DealCombatDamage cmd;
    cmd.set_preview(preview);
    for (const CombatAssignment &a : assignments) {
        cmd.add_assignments()->CopyFrom(a);
    }
    return player->cmdDealCombatDamage(cmd, rc, ges);
}

CombatAssignment
assignment(int sourcePlayer, int sourceCard, int targetPlayer, int amount, bool poison = false, bool lifelink = false)
{
    CombatAssignment a;
    a.set_source_player_id(sourcePlayer);
    a.set_source_card_id(sourceCard);
    a.set_target_player_id(targetPlayer);
    a.set_amount(amount);
    a.set_poison(poison);
    a.set_lifelink(lifelink);
    return a;
}

TEST_F(CombatDamageTest, APermanentsPreventionLineStopsDamageToItsController)
{
    startGame();
    put(players[1], "Test Shield");
    Server_Card *bear = put(players[0], "Test Bear");
    attackAndAdvance({bear});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::DAMAGE_PREVENTED).size(), 1);
}

TEST_F(CombatDamageTest, ThePreventionIsNotAppliedWithAutomationOff)
{
    startGame(false);
    put(players[1], "Test Shield");
    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_EQ(dealRaw(players[0], ges, rc), Response::RespFunctionNotAllowed);
}

TEST_F(CombatDamageTest, ASelfShieldStopsOnlyDamageFromItsSource)
{
    startGame();
    Server_Card *nomad = put(players[1], "Test Nomad");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    attackAndAdvance({bear});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    (void)nomad;
    (void)ogre;
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38); // nobody blocked: the line concerns only damage to the Nomad
}

TEST_F(CombatDamageTest, AConditionalShieldStillRefusesTheAutomaticDeal)
{
    startGame();
    put(players[1], "Test Cond");
    Server_Card *bear = put(players[0], "Test Bear");
    attackAndAdvance({bear});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_EQ(dealRaw(players[0], ges, rc), Response::RespContextError);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(CombatDamageTest, AnUntapLineHoldsTheAttachedPermanentThroughItsControllersUntapStep)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *ogre = put(players[1], "Test Ogre");
    Server_Card *bind = put(players[0], "Test Bind");
    bear->setTapped(true);
    ogre->setTapped(true);
    bind->setParentCard(bear);
    game->setActivePlayer(1);
    EXPECT_TRUE(bear->getDoesntUntap());
    EXPECT_FALSE(ogre->getDoesntUntap());
    game->setActivePhase(1);
    EXPECT_FALSE(bear->getDoesntUntap()); // the untap step is over: manual play is unrestricted again
}

TEST_F(CombatDamageTest, ABareCantHappenUntapLineAlsoHoldsThroughTheUntapStep)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *ogre = put(players[1], "Test Ogre");
    put(players[0], "Test Mire");
    bear->setTapped(true);
    ogre->setTapped(true);
    game->setActivePlayer(1);
    EXPECT_TRUE(bear->getDoesntUntap());
    EXPECT_FALSE(ogre->getDoesntUntap());
}

TEST_F(CombatDamageTest, TheUntapHoldIsNotAppliedWithAutomationOff)
{
    startGame(false);
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *bind = put(players[0], "Test Bind");
    bear->setTapped(true);
    bind->setParentCard(bear);
    game->setActivePlayer(1);
    EXPECT_FALSE(bear->getDoesntUntap());
}

TEST_F(CombatDamageTest, PlayerTurnShieldPreventsOnlyOnItsControllersTurn)
{
    startGame();
    // On player 0's turn, player 1's PlayerTurn$ True shield does not stop player 0's Bear.
    put(players[1], "Test Sanctuary");
    Server_Card *bear = put(players[0], "Test Bear");
    attackAndAdvance({bear});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);

    // On player 0's turn, player 0's own PlayerTurn$ True shield prevents damage to player 0.
    put(players[0], "Test Sanctuary");
    EXPECT_TRUE(
        effectsupport::effectPreventsDamage(game, server.library, bear, 0, players[0], nullptr, 2, false, nullptr));
    // And once the active player becomes player 1, player 1's shield prevents damage to player 1.
    game->setActivePlayer(1);
    EXPECT_TRUE(
        effectsupport::effectPreventsDamage(game, server.library, bear, 0, players[1], nullptr, 2, false, nullptr));
}

TEST_F(CombatDamageTest, DamageAmountAndChosenColorFiltersCheckAmountAndHoldersChoice)
{
    startGame();
    Server_Card *giant = put(players[1], "Test Giant");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    EXPECT_TRUE(
        effectsupport::effectPreventsDamage(game, server.library, bear, 0, players[1], giant, 3, false, nullptr));
    EXPECT_FALSE(
        effectsupport::effectPreventsDamage(game, server.library, ogre, 0, players[1], giant, 4, false, nullptr));

    Server_Card *warded = put(players[1], "Test Bear");
    Server_Card *armor = put(players[1], "Test Armor");
    armor->setParentCard(warded);
    EXPECT_FALSE(
        effectsupport::effectPreventsDamage(game, server.library, bear, 0, players[1], warded, 2, false, nullptr));
    armor->setChosenColor(QStringLiteral("Green"));
    EXPECT_TRUE(
        effectsupport::effectPreventsDamage(game, server.library, bear, 0, players[1], warded, 2, false, nullptr));
    EXPECT_FALSE(
        effectsupport::effectPreventsDamage(game, server.library, ogre, 0, players[1], warded, 3, false, nullptr));
}
TEST_F(CombatDamageTest, ABlockersShieldStopsDamageFromTheCreatureItBlocks)
{
    startGame();
    Server_Card *wall = put(players[1], "Test Netwall");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    attackAndAdvance({bear, ogre});
    GameEventStorage c;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), c), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    EXPECT_TRUE(effectsupport::effectPreventsDamage(game, server.library, bear, 0, players[1], wall, 2, true, nullptr));
    EXPECT_FALSE(
        effectsupport::effectPreventsDamage(game, server.library, ogre, 0, players[1], wall, 3, false, nullptr));
}

TEST_F(CombatDamageTest, AnAttackersShieldStopsDamageFromTheCreaturesBlockingIt)
{
    startGame();
    Server_Card *thorn = put(players[0], "Test Thorn");
    Server_Card *blocker = put(players[1], "Test Bear");
    Server_Card *idle = put(players[1], "Test Ogre");
    game->setActivePhase(kDeclareAttackers);
    GameEventStorage a;
    ASSERT_EQ(declare(players[0], thorn, 1, a, -1, true), Response::RespOk);
    ASSERT_EQ(confirm(players[0], a), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    GameEventStorage c;
    ASSERT_EQ(block(players[1], blocker, 0, thorn->getId(), c), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    EXPECT_TRUE(
        effectsupport::effectPreventsDamage(game, server.library, blocker, 1, players[0], thorn, 2, true, nullptr));
    EXPECT_FALSE(
        effectsupport::effectPreventsDamage(game, server.library, idle, 1, players[0], thorn, 3, false, nullptr));
}

TEST_F(CombatDamageTest, ASpellSourceFilterCoversOnlyDamageFromTheStack)
{
    startGame();
    put(players[1], "Test Dome");
    Server_Card *permanent = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Bear", ZoneNames::STACK);
    EXPECT_TRUE(
        effectsupport::effectPreventsDamage(game, server.library, spell, 0, players[1], nullptr, 2, false, nullptr));
    EXPECT_FALSE(effectsupport::effectPreventsDamage(game, server.library, permanent, 0, players[1], nullptr, 2, false,
                                                     nullptr));
}

TEST_F(CombatDamageTest, AnUntapLineWithIsPresentHoldsOnlyWhileItIsTrue)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    put(players[0], "Test Snare");
    bear->setTapped(true);
    game->setActivePlayer(1);
    EXPECT_FALSE(bear->getDoesntUntap()); // the Snare's controller has no Ogre
    game->setActivePlayer(0);
    put(players[0], "Test Ogre");
    // #2013: the server untapped the Bear in the last untap step; tap it again so the next step has something to hold.
    bear->setTapped(true);
    game->setActivePlayer(1);
    EXPECT_TRUE(bear->getDoesntUntap());
}

TEST_F(CombatDamageTest, AnUntapLineReadsTheHoldersChosenType)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *ogre = put(players[1], "Test Ogre");
    Server_Card *tide = put(players[0], "Test Tide");
    tide->setChosenType(QStringLiteral("Ogre"));
    bear->setTapped(true);
    ogre->setTapped(true);
    game->setActivePlayer(1);
    EXPECT_TRUE(ogre->getDoesntUntap());
    EXPECT_FALSE(bear->getDoesntUntap());
}

// S5a: an Effect's `ValidTarget$ Card.EffectSource` line shields the card that holds the Effect, and undo takes the
// Effect (and so the shield) back.
TEST_F(CombatDamageTest, AnEffectShieldOnItsEffectSourcePreventsDamageToItAndUndoes)
{
    startGame();
    Server_Card *warden = put(players[1], "Test Warden");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_TRUE(warden && bear);
    Command_ActivateAbility activate;
    activate.set_card_id(warden->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    Server_Card *token = zone(players[1], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(resolve(players[1], token, ges), Response::RespOk);

    EXPECT_TRUE(
        effectsupport::effectPreventsDamage(game, server.library, bear, 1, players[1], warden, 2, false, nullptr));
    EXPECT_FALSE(
        effectsupport::effectPreventsDamage(game, server.library, bear, 1, players[1], bear, 2, false, nullptr));

    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_FALSE(
        effectsupport::effectPreventsDamage(game, server.library, bear, 1, players[1], warden, 2, false, nullptr));
}

// S5a: a CheckSVar$ / SVarCompare$ gate on a CantPreventDamage static decides when it applies.
TEST_F(CombatDamageTest, ACantPreventStaticGateFollowsTheBoard)
{
    startGame();
    Server_Card *gated = put(players[0], "Test Gated");
    ASSERT_TRUE(gated);
    int used = -1;
    EXPECT_EQ(effectsupport::replacedDamageAmount(game, server.library, gated, 0, players[1], nullptr, 3, false,
                                                  nullptr, nullptr, nullptr, nullptr, 2, &used),
              3);
    EXPECT_EQ(used, 0) << "life 40: the gate holds, so the shield is untouched";
    GameEventStorage ges;
    mutators::changeLife(players[0], ges, -1);
    used = -1;
    EXPECT_EQ(effectsupport::replacedDamageAmount(game, server.library, gated, 0, players[1], nullptr, 3, false,
                                                  nullptr, nullptr, nullptr, nullptr, 2, &used),
              1);
    EXPECT_EQ(used, 2) << "life 39: the gate fails, so prevention applies again";
}

// S5a: a spell's own `ValidSource$ Spell.Self | EffectZone$ Stack` line applies only while it is on the stack.
TEST_F(CombatDamageTest, ASpellsOwnStackCantPreventLineAppliesOnlyOnTheStack)
{
    startGame();
    Server_Card *stacker = put(players[0], "Test Stacker", ZoneNames::STACK);
    ASSERT_TRUE(stacker);
    EXPECT_EQ(stacker->getZone()->getName(), QString::fromLatin1(ZoneNames::STACK));
    int used = -1;
    EXPECT_EQ(effectsupport::replacedDamageAmount(game, server.library, stacker, 0, players[1], nullptr, 3, false,
                                                  nullptr, nullptr, nullptr, nullptr, 2, &used),
              3);
    EXPECT_EQ(used, 0) << "on the stack: its own damage can't be prevented";
    CardToMove move;
    move.set_card_id(stacker->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    used = -1;
    EXPECT_EQ(effectsupport::replacedDamageAmount(game, server.library, stacker, 0, players[1], nullptr, 3, false,
                                                  nullptr, nullptr, nullptr, nullptr, 2, &used),
              1);
    EXPECT_EQ(used, 2) << "off the stack: prevention applies again";
}

// S5a: a shield follow-up that is not a body the server can run stays manual.
TEST_F(CombatDamageTest, PreventionSubAbilityWithAnUnreadBodyStaysManual)
{
    using rules::ScriptAbility;
    const QMap<QString, QString> svars{
        {QStringLiteral("DBNope"),
         QStringLiteral("DB$ ChangeZone | Defined$ ShieldEffectTarget | Destination$ Exile")}};
    const QStringList reasons = rules::checkAbilityLink(
        ScriptAbility::parse(QStringLiteral("SP$ PreventDamage | ValidTgts$ Any | Amount$ 2 | PreventionSubAbility$ "
                                            "DBNope | ShieldEffectTarget$ Targeted")),
        false, &svars);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:PreventDamage.PreventionSubAbility")))
        << reasons.join(QLatin1Char(',')).toStdString();
}

// S5a: the GainLife follow-up of a shield gets the damage it prevented, and undo takes it back with the shield.
TEST_F(CombatDamageTest, APreventionShieldFollowUpGainsLifeAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *glow = put(players[0], "Test Glow", ZoneNames::STACK);
    ASSERT_TRUE(bear && glow);
    ASSERT_EQ(arrow(players[0], glow, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], glow, ges), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 3);

    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_TRUE(bolt);
    ASSERT_EQ(arrow(players[0], bolt, bear), Response::RespOk);
    GameEventStorage dealt;
    ASSERT_EQ(resolve(players[0], bolt, dealt), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 43); // the caster gains the 3 the shield prevented

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 3);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// S5a: the PutCounter follow-up puts the prevented damage as +1/+1 counters on the shield's target; undo takes them
// back with the shield.
TEST_F(CombatDamageTest, APreventionShieldFollowUpPutsCountersAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *temper = put(players[0], "Test Temper", ZoneNames::STACK);
    ASSERT_TRUE(bear && temper);
    ASSERT_EQ(arrow(players[0], temper, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], temper, ges), Response::RespOk);

    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_TRUE(bolt);
    ASSERT_EQ(arrow(players[0], bolt, bear), Response::RespOk);
    GameEventStorage dealt;
    ASSERT_EQ(resolve(players[0], bolt, dealt), Response::RespOk);
    const int counter = bear->counterIdForType("+1/+1");
    EXPECT_EQ(bear->getCounter(counter), 3);
    EXPECT_EQ(bear->getDamage(), 0);

    QString why;
    ASSERT_EQ(undoResolve(players[0], &why), Response::RespOk) << why.toStdString();
    EXPECT_EQ(bear->getCounter(counter), 0);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 3);
}
} // namespace
