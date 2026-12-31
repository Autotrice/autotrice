/** @file combat_damage_test.cpp
 *  @brief Tests for combat slices S3 and S4: Command_DealCombatDamage to players and creatures (plan, deal, undo).
 * Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/effects/damage_planner.h"
#include "game/game_config.h"
#include "game/rewind_vote.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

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
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\nK:Defender\n"},
    {"knight", "Name:Test Knight\nManaCost:2 W\nTypes:Creature Knight\nPT:2/2\nK:Vigilance\n"},
    {"walker", "Name:Test Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Tester\nLoyalty:4\n"},
    {"siege", "Name:Test Siege\nManaCost:3 R\nTypes:Battle Siege\nDefense:5\n"},
    {"flyer", "Name:Test Flyer\nManaCost:2 U\nTypes:Creature Bird\nPT:1/1\nK:Flying\n"},
    {"spider", "Name:Test Spider\nManaCost:2 G\nTypes:Creature Spider\nPT:1/3\nK:Reach\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\nK:Menace\n"},
    {"shade", "Name:Test Shade\nManaCost:2 B\nTypes:Creature Shade\nPT:1/1\nK:Shadow\n"},
    {"fog", "Name:Test Fog Bank\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantBlock | ValidCard$ Creature.Other\n"},
    {"striker", "Name:Test Striker\nManaCost:2 W\nTypes:Creature Knight\nPT:2/2\nK:First Strike\n"},
    {"duelist", "Name:Test Duelist\nManaCost:2 W\nTypes:Creature Knight\nPT:3/1\nK:Double Strike\n"},
    {"vampire", "Name:Test Vampire\nManaCost:2 B\nTypes:Creature Vampire\nPT:2/3\nK:Lifelink\n"},
    {"plague", "Name:Test Plague Rat\nManaCost:1 B\nTypes:Creature Rat\nPT:2/2\nK:Infect\n"},
    {"toxic", "Name:Test Toxic\nManaCost:1 B\nTypes:Creature Rat\nPT:1/1\nK:Toxic:1\n"},
    {"star", "Name:Test Star\nManaCost:1 G\nTypes:Creature Wurm\nPT:*/2\n"},
    {"prevent", "Name:Test Prevention\nManaCost:1 W\nTypes:Enchantment\nR:Event$ DamageDone | ActiveZones$ Battlefield "
                "| ValidTarget$ Player | Prevent$ True | PlayerTurn$ False\n"},
    {"trampler", "Name:Test Trampler\nManaCost:3 G\nTypes:Creature Beast\nPT:4/4\nK:Trample\n"},
    {"thorn", "Name:Test Thorn\nManaCost:5 G G\nTypes:Creature Elemental\nPT:4/4\n"
              "S:Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Optional$ True\n"},
    {"rhino", "Name:Test Rhino\nManaCost:5 G G\nTypes:Creature Rhino\nPT:4/4\nK:Trample\n"
              "S:Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Optional$ True\n"},
    {"assassin", "Name:Test Assassin\nManaCost:1 B\nTypes:Creature Assassin\nPT:1/1\nK:Deathtouch\n"},
    {"banner", "Name:Test Banner\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Lifelink\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:3/3\nK:Indestructible\n"},
    {"hush", "Name:Test Hush\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ReplacementEffects$ Stop | Duration$ EOT\n"
             "SVar:Stop:Event$ DamageDone | Prevent$ True | IsCombat$ True | ActiveZones$ Command | Description$ "
             "Prevent all combat damage.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear",    "Test Bear",       "Test Wall",    "Test Knight",     "Test Walker",
                             "Test Flyer",   "Test Spider",     "Test Ogre",    "Test Shade",      "Test Fog Bank",
                             "Test Striker", "Test Duelist",    "Test Vampire", "Test Plague Rat", "Test Toxic",
                             "Test Star",    "Test Prevention", "Test Hush",    "Test Trampler",   "Test Assassin",
                             "Test Golem",   "Test Banner",     "Test Siege",   "Test Thorn",      "Test Rhino"}) {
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
                                {"Test Golem", "3/3"}};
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

    /// Creates a scriptless token creature on @p player's battlefield, as a player would.
    static Server_Card *token(Server_Player *player, const QString &name, const QString &pt)
    {
        const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
        Command_CreateToken create;
        create.set_zone(ZoneNames::TABLE);
        create.set_card_name(name.toStdString());
        create.set_types("Creature");
        create.set_pt(pt.toStdString());
        create.set_destroy_on_zone_change(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateToken(create, rc, ges), Response::RespOk);
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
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

TEST_F(CombatDamageTest, RefusedWhenTheGameDoesNotAutomate)
{
    startGame(false);
    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_EQ(dealRaw(players[0], ges, rc), Response::RespFunctionNotAllowed);
}

TEST_F(CombatDamageTest, UnblockedAttackersHitThePlayerAndMoveToCombatDamage)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    attackAndAdvance({bear, ogre});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);

    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 5);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
    EXPECT_EQ(game->getCombat().getDamageStep(), 2);
    EXPECT_EQ(game->getActivePhase(), 7);
    ASSERT_EQ(noticesOf(ges, Event_GameLogNotice::COMBAT_DAMAGE_DEALT).size(), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COMBAT_DAMAGE_DEALT).first().value(), 2);
    EXPECT_FALSE(combatEventsOf(ges).isEmpty());
    EXPECT_TRUE(game->hasResolveHistory());

    GameEventStorage again;
    ResponseContainer rc2(0);
    EXPECT_EQ(dealRaw(players[0], again, rc2), Response::RespContextError);
    EXPECT_EQ(noticesOf(again, Event_GameLogNotice::COMBAT_REFUSED).size(), 1);
    EXPECT_EQ(players[1]->getLifeTotal(), 35);
}

TEST_F(CombatDamageTest, ACombatPreventingEffectStopsAllCombatDamage)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *hush = put(players[0], "Test Hush");
    EffectStatic effect;
    effect.controllerId = players[1]->getPlayerId();
    effect.sourcePlayerId = players[0]->getPlayerId();
    effect.sourceCardId = hush->getId();
    effect.replacements = {"Stop"};
    game->addEffectStatic(effect);
    attackAndAdvance({bear, ogre});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(game->getCombat().getDamageStep(), 2);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::DAMAGE_PREVENTED).size(), 2);
}

TEST_F(CombatDamageTest, PreviewChangesNothingAndAnswersWithThePlan)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    attackAndAdvance({bear});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);

    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[1], ges, rc, true), Response::RespOk);
    ASSERT_NE(rc.getResponseExtension(), nullptr);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
    EXPECT_TRUE(plan->can_deal());
    EXPECT_EQ(plan->step(), 2);
    ASSERT_EQ(plan->assignment_size(), 1);
    EXPECT_EQ(plan->assignment(0).amount(), 2);
    ASSERT_EQ(plan->total_size(), 1);
    EXPECT_EQ(plan->total(0).player_id(), 1);
    EXPECT_EQ(plan->total(0).life_delta(), -2);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(ges.getGameEventList().isEmpty());
}

TEST_F(CombatDamageTest, OnlyTheActivePlayerOrAJudgeDeals)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    attackAndAdvance({bear});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_EQ(dealRaw(players[1], ges, rc), Response::RespContextError);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(CombatDamageTest, NeedsConfirmedDeclarationsAndTheRightPhase)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear);
    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_EQ(dealRaw(players[0], ges, rc), Response::RespContextError);
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    GameEventStorage g2;
    EXPECT_EQ(dealRaw(players[0], g2, rc), Response::RespContextError); // blockers not confirmed
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(CombatDamageTest, LifelinkGainsForTheController)
{
    startGame();
    Server_Card *vampire = put(players[0], "Test Vampire");
    attackAndAdvance({vampire});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
}

TEST_F(CombatDamageTest, LifelinkGrantedByAStaticGainsForTheController)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *banner = put(players[0], "Test Banner");
    attackAndAdvance({bear});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    (void)banner;
}

TEST_F(CombatDamageTest, InfectGivesPoisonAndNoLifeLoss)
{
    commanderRules = true;
    startGame();
    Server_Card *rat = put(players[0], "Test Plague Rat");
    attackAndAdvance({rat});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    ASSERT_NE(players[1]->getPoisonCounterId(), -1);
    EXPECT_EQ(players[1]->getCounters().value(players[1]->getPoisonCounterId())->getCount(), 2);
}

TEST_F(CombatDamageTest, FirstStrikeStepComesFirstAndDoubleStrikeDealsTwice)
{
    startGame();
    Server_Card *striker = put(players[0], "Test Striker");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *duelist = put(players[0], "Test Duelist");
    attackAndAdvance({striker, bear, duelist});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);

    GameEventStorage first;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], first, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 2 - 3); // striker and duelist only
    EXPECT_EQ(game->getCombat().getDamageStep(), 1);
    EXPECT_EQ(game->getActivePhase(), kDeclareBlockers + 1);
    EXPECT_EQ(noticesOf(first, Event_GameLogNotice::COMBAT_DAMAGE_DEALT).first().value(), 1);

    GameEventStorage second;
    ASSERT_EQ(dealRaw(players[0], second, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 35 - 2 - 3); // the bear and the duelist again, not the striker
    EXPECT_EQ(game->getCombat().getDamageStep(), 2);

    // Undo goes back through both deals, in order.
    GameEventStorage u2;
    ResponseContainer urc(0);
    Command_UndoResolve undo;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, u2), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 35);
    EXPECT_EQ(game->getCombat().getDamageStep(), 1);
    EXPECT_EQ(noticesOf(u2, Event_GameLogNotice::COMBAT_DAMAGE_UNDONE).size(), 1);
    GameEventStorage u1;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, u1), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
    EXPECT_TRUE(game->getCombat().getDealtFirstStrike().isEmpty());
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(CombatDamageTest, BlockedAttackersDamageTheirBlockersInsteadOfThePlayer)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({bear, ogre});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);

    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc, true), Response::RespOk);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
    EXPECT_TRUE(plan->can_deal());
    ASSERT_EQ(plan->assignment_size(), 2); // the bear into the wall (the wall has no power), the ogre at player 1
    bool bearToWall = false;
    for (const auto &a : plan->assignment()) {
        if (a.source_card_id() == bear->getId()) {
            bearToWall = a.target_card_id() == wall->getId() && a.amount() == 2 && !a.lethal();
        }
    }
    EXPECT_TRUE(bearToWall);
    for (const auto &total : plan->total()) {
        if (total.player_id() == 1) {
            EXPECT_EQ(total.life_delta(), -3);
        }
    }

    GameEventStorage dealt;
    ASSERT_EQ(dealRaw(players[0], dealt, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
    EXPECT_EQ(wall->getDamage(), 2);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(wall->getId()), wall);

    GameEventStorage u;
    ResponseContainer urc(0);
    Command_UndoResolve undo;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, u), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(CombatDamageTest, PreviewDoesNotFlagEarlierPlusNewDamageOnASingleSourceCreatureAsLethal)
{
    // Ogre Enforcer text: lethal damage must come from one source (CR 120.6, 704.5g). The source of the 1 marked
    // earlier isn't known, so the preview doesn't promise that 2 more from the bear destroy it.
    server.library.addScript("ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"
                                     "K:CARDNAME can't be destroyed by lethal damage unless lethal damage dealt by a "
                                     "single source is marked on it.\n");
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[1], "Test Ogre");
    ogre->setDamage(1);
    attackAndAdvance({bear});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], ogre, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);

    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc, true), Response::RespOk);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
    bool seen = false;
    for (const auto &a : plan->assignment()) {
        if (a.source_card_id() == bear->getId() && a.target_card_id() == ogre->getId()) {
            seen = true;
            EXPECT_EQ(a.amount(), 2);
            EXPECT_FALSE(a.lethal());
        }
    }
    EXPECT_TRUE(seen);
}

TEST_F(CombatDamageTest, PreviewDoesNotFlagDamageOfUnknownSourceAlreadyAtToughnessAsLethal)
{
    // 3 marked before (source unknown) on a 3/3 single-source creature that is still standing: the 2 from the bear
    // is not lethal by itself, and the earlier damage is left to the players, so the preview says not lethal.
    server.library.addScript("ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"
                                     "K:CARDNAME can't be destroyed by lethal damage unless lethal damage dealt by a "
                                     "single source is marked on it.\n");
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[1], "Test Ogre");
    ogre->setDamage(3);
    attackAndAdvance({bear});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], ogre, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc, true), Response::RespOk);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
    bool seen = false;
    for (const auto &a : plan->assignment()) {
        if (a.source_card_id() == bear->getId() && a.target_card_id() == ogre->getId()) {
            seen = true;
            EXPECT_FALSE(a.lethal());
        }
    }
    EXPECT_TRUE(seen);
}

TEST_F(CombatDamageTest, DoubleStrikeAddingUpToLethalOnASingleSourceCreatureIsToldToThePlayers)
{
    // The duelist marks 3 twice on a 0/5 that only one source's lethal damage destroys: one source marked 6 (CR 702.4b,
    // 704.5g). The server doesn't keep which source marked the first 3, so it leaves the creature and says so.
    server.library.addScript("ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:0/5\n"
                                     "K:CARDNAME can't be destroyed by lethal damage unless lethal damage dealt by a "
                                     "single source is marked on it.\n");
    startGame();
    Server_Card *duelist = put(players[0], "Test Duelist");
    Server_Card *ogre = put(players[1], "Test Ogre");
    ogre->setPT("0/5");
    attackAndAdvance({duelist});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], ogre, 0, duelist->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    GameEventStorage first;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], first, rc), Response::RespOk);
    EXPECT_EQ(ogre->getDamage(), 3);
    EXPECT_TRUE(noticesOf(first, Event_GameLogNotice::LETHAL_DAMAGE).isEmpty());
    GameEventStorage second;
    ResponseContainer rc2(0);
    ASSERT_EQ(dealRaw(players[0], second, rc2), Response::RespOk);
    EXPECT_EQ(ogre->getDamage(), 6);
    EXPECT_EQ(ogre->getZone()->getName(), QString::fromLatin1(ZoneNames::TABLE));
    const auto notices = noticesOf(second, Event_GameLogNotice::LETHAL_DAMAGE);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices.first().card_id(), ogre->getId());
}

TEST_F(CombatDamageTest, CreaturesWithLethalDamageDieInsideTheUnitAndComeBackOnUndo)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spider = put(players[1], "Test Spider");
    const int ogreId = ogre->getId();
    const int bearId = bear->getId();
    attackAndAdvance({ogre});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], bear, 0, ogreId, b), Response::RespOk);
    ASSERT_EQ(block(players[1], spider, 0, ogreId, b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);

    // Default division: lethal damage to each blocker in the order they blocked (2 to the bear, 1 to the spider).
    GameEventStorage p;
    ResponseContainer prc(0);
    ASSERT_EQ(dealRaw(players[0], p, prc, true), Response::RespOk);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(prc.getResponseExtension());
    EXPECT_TRUE(plan->can_deal());
    int toBear = 0, toSpider = 0, toOgre = 0, info = 0;
    for (const auto &a : plan->assignment()) {
        if (a.source_card_id() == ogreId && a.target_card_id() == bearId) {
            toBear = a.amount();
            EXPECT_TRUE(a.lethal());
        } else if (a.source_card_id() == ogreId && a.target_card_id() == spider->getId()) {
            toSpider = a.amount();
        } else if (a.target_card_id() == ogreId) {
            toOgre += a.amount();
        }
    }
    for (const auto &issue : plan->issue()) {
        info += issue.severity() == Response_CombatDamagePlan::Issue::INFO;
    }
    EXPECT_EQ(toBear, 2);
    EXPECT_EQ(toSpider, 1);
    EXPECT_EQ(toOgre, 3);
    EXPECT_EQ(info, 1); // the default division is said, not imposed

    // The division is the attacker's choice: the server asks instead of imposing the default (CR 510.1c).
    GameEventStorage asked;
    ResponseContainer arc(0);
    ASSERT_EQ(dealRaw(players[0], asked, arc), Response::RespContextError) << "the question blocks the deal";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    int defaultOption = -1;
    for (int i = 0; i < game->getPendingResolve()->spec.options.size(); ++i) {
        if (game->getPendingResolve()->spec.options[i].label == QStringLiteral("2 to Test Bear, 1 to Test Spider")) {
            defaultOption = i;
        }
    }
    ASSERT_GE(defaultOption, 0);
    Command_PromptResponse divide;
    divide.set_prompt_id(game->getPendingResolve()->promptId);
    divide.add_option(unsigned(defaultOption));
    GameEventStorage dealt;
    ASSERT_EQ(players[0]->cmdPromptResponse(divide, arc, dealt), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(ogreId), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(bearId), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(spider->getDamage(), 1);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_TRUE(game->getCombat().getAttacks().isEmpty()); // the ogre left the combat when it died
    const QString summary =
        QString::fromStdString(noticesOf(dealt, Event_GameLogNotice::COMBAT_DAMAGE_DEALT).first().reason());
    EXPECT_TRUE(summary.contains("died")) << summary.toStdString();

    // One undo brings both back, with no damage, and puts them back in the combat as they were.
    GameEventStorage u;
    ResponseContainer urc(0);
    Command_UndoResolve undo;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, u), Response::RespOk);
    const Server_Card *ogreBack = zone(players[0], ZoneNames::TABLE)->getCard(ogreId);
    const Server_Card *bearBack = zone(players[1], ZoneNames::TABLE)->getCard(bearId);
    ASSERT_NE(ogreBack, nullptr);
    ASSERT_NE(bearBack, nullptr);
    EXPECT_EQ(ogreBack->getDamage(), 0);
    EXPECT_TRUE(ogreBack->getAttacking());
    EXPECT_TRUE(ogreBack->getTapped());
    EXPECT_EQ(spider->getDamage(), 0);
    ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
    const CombatAttack &attack = game->getCombat().getAttacks().first();
    EXPECT_EQ(attack.attackerCardId, ogreId);
    EXPECT_TRUE(attack.blocked);
    ASSERT_EQ(attack.blockers.size(), 2);
    EXPECT_EQ(attack.blockers.at(0), qMakePair(1, bearId));
    EXPECT_EQ(attack.blockers.at(1), qMakePair(1, spider->getId()));
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
    EXPECT_FALSE(game->hasResolveHistory());

    // The division can be sent explicitly instead: all three to the spider, which dies; the bear lives.
    CombatAssignment toSpiderOnly;
    toSpiderOnly.set_source_player_id(0);
    toSpiderOnly.set_source_card_id(ogreId);
    toSpiderOnly.set_target_player_id(1);
    toSpiderOnly.set_target_card_id(spider->getId());
    toSpiderOnly.set_amount(3);
    const int spiderId = spider->getId();
    GameEventStorage again;
    ResponseContainer rc2(0);
    // CR 510.1d: the two blockers' damage is part of the same deal and can't be left out.
    CombatAssignment fromBear = toSpiderOnly;
    fromBear.set_source_player_id(1);
    fromBear.set_source_card_id(bearId);
    fromBear.set_target_player_id(0);
    fromBear.set_target_card_id(ogreId);
    fromBear.set_amount(2);
    CombatAssignment fromSpider = fromBear;
    fromSpider.set_source_card_id(spiderId);
    fromSpider.set_amount(1);
    ASSERT_EQ(dealRaw(players[0], again, rc2, false, {toSpiderOnly, fromBear, fromSpider}), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(spiderId), nullptr);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(bearId), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(ogreId), nullptr);
}

// CR 510.1c: the attacking player divides a multi-blocker attacker's damage; the server asks instead of assuming.
TEST_F(CombatDamageTest, TheAttackingPlayerDividesAMultiBlockerAttack)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spider = put(players[1], "Test Spider");
    const int ogreId = ogre->getId();
    const int bearId = bear->getId();
    attackAndAdvance({ogre});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], bear, 0, ogreId, b), Response::RespOk);
    ASSERT_EQ(block(players[1], spider, 0, ogreId, b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);

    GameEventStorage asked;
    ResponseContainer rc(0);
    EXPECT_EQ(dealRaw(players[0], asked, rc), Response::RespContextError)
        << "the division question blocks the deal until it is answered";
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the division is the attacking player's to choose";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    int allToBear = -1;
    const auto &options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].label.contains(QStringLiteral("0 to Test Spider"))) {
            allToBear = i;
        }
    }
    ASSERT_GE(allToBear, 0) << "the division that does not kill the spider is on offer";
    Command_PromptResponse answer;
    answer.set_prompt_id(game->getPendingResolve()->promptId);
    answer.add_option(unsigned(allToBear));
    GameEventStorage done;
    ResponseContainer arc(0);
    const Response::ResponseCode answered = players[0]->cmdPromptResponse(answer, arc, done);
    QString refusal;
    for (const auto *item : done.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::COMBAT_REFUSED ||
                notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                refusal = QString::fromStdString(notice.reason());
            }
        }
    }
    ASSERT_EQ(answered, Response::RespOk) << refusal.toStdString();

    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(bearId), nullptr) << "the bear took 3";
    Server_Card *spiderNow = zone(players[1], ZoneNames::TABLE)->getCard(spider->getId());
    ASSERT_NE(spiderNow, nullptr);
    EXPECT_EQ(spiderNow->getDamage(), 0) << "the chosen division gave it nothing";
    // The blockers' damage is simultaneous: the dying bear still dealt its 2, so the Ogre took 3 and died.
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(ogreId), nullptr);
}

TEST_F(CombatDamageTest, OneShieldCounterPreventsAllTheDamageOfAStep)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *trampler = put(players[1], "Test Trampler");
    const int ogreId = ogre->getId();
    const auto shields = [&] { return ogre->getCounter(ogre->counterIdForType(QStringLiteral("shield"))); };
    ASSERT_TRUE(ogre->setCounterByType(QStringLiteral("shield"), 2));
    attackAndAdvance({ogre});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], bear, 0, ogreId, b), Response::RespOk);
    ASSERT_EQ(block(players[1], trampler, 0, ogreId, b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    GameEventStorage asked;
    ResponseContainer rc(0);
    EXPECT_EQ(dealRaw(players[0], asked, rc), Response::RespContextError);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the attacker divides its damage";
    Command_PromptResponse answer;
    answer.set_prompt_id(game->getPendingResolve()->promptId);
    answer.add_option(0);
    GameEventStorage done;
    ResponseContainer arc(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, arc, done), Response::RespOk);

    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(ogreId), ogre) << "2 and 4 damage at once, all prevented";
    EXPECT_EQ(ogre->getDamage(), 0);
    EXPECT_EQ(shields(), 1) << "one event takes one counter (CR 122.1c)";

    Command_UndoResolve undo;
    ResponseContainer urc(0);
    GameEventStorage uges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, uges), Response::RespOk);
    EXPECT_EQ(shields(), 2);
}

TEST_F(CombatDamageTest, TrampleAssignsLethalToBlockersAndTheRestToThePlayer)
{
    startGame();
    Server_Card *trampler = put(players[0], "Test Trampler");
    Server_Card *bear = put(players[1], "Test Bear");
    attackAndAdvance({trampler});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], bear, 0, trampler->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(trampler->getDamage(), 2);
}

// CR 702.19b: the trample remainder may go to the defender only after every blocker has lethal damage.
TEST_F(CombatDamageTest, TrampleRemainderNeedsLethalOnEveryBlocker)
{
    startGame();
    Server_Card *trampler = put(players[0], "Test Trampler"); // 4/4 trample
    Server_Card *bear = put(players[1], "Test Bear");         // 2/2: lethal 2
    Server_Card *spider = put(players[1], "Test Spider");     // 1/3: lethal 3
    attackAndAdvance({trampler});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], bear, 0, trampler->getId(), b), Response::RespOk);
    ASSERT_EQ(block(players[1], spider, 0, trampler->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);

    GameEventStorage asked;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], asked, rc), Response::RespContextError);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    QStringList labels;
    for (const auto &option : game->getPendingResolve()->spec.options) {
        labels.append(option.label);
        // 4 power can't give both blockers lethal, so no remainder may be offered to the defender.
        EXPECT_FALSE(option.label.contains(QStringLiteral("to the defender"))) << option.label.toStdString();
    }
    EXPECT_EQ(labels, (QStringList{QStringLiteral("2 to Test Bear, 2 to Test Spider"),
                                   QStringLiteral("3 to Test Bear, 1 to Test Spider"),
                                   QStringLiteral("4 to Test Bear, 0 to Test Spider")}));
}

// The enumeration is pruned by the order/lethal constraint: 10 blockers and 40 power would otherwise visit
// billions of compositions before the 25-result cap could stop it.
TEST_F(CombatDamageTest, ManyBlockersWithRareDivisionsDoNotFreezeTheEnumeration)
{
    startGame();
    Server_Card *attacker = token(players[0], "Big Attacker", "40/40");
    ASSERT_NE(attacker, nullptr);
    QList<Server_Card *> blockers;
    for (int i = 0; i < 10; ++i) {
        Server_Card *blocker = token(players[1], "Big Blocker", "10/10");
        ASSERT_NE(blocker, nullptr);
        blockers.append(blocker);
    }
    attackAndAdvance({attacker});
    GameEventStorage b;
    for (Server_Card *blocker : blockers) {
        ASSERT_EQ(block(players[1], blocker, 0, attacker->getId(), b), Response::RespOk);
    }
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);

    // 10 blockers needing 10 each are never all lethal with 40 power, so the legal divisions are rare: the walk
    // must prune instead of trying every composition. More than 24 exist, so the default division stands.
    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(CombatDamageTest, DeathtouchKillsAndIndestructibleIsOnlyFlagged)
{
    startGame();
    Server_Card *assassin = put(players[0], "Test Assassin");
    Server_Card *golem = put(players[0], "Test Golem");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *ogre = put(players[1], "Test Ogre");
    const int wallId = wall->getId();
    attackAndAdvance({assassin, golem});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], wall, 0, assassin->getId(), b), Response::RespOk);
    ASSERT_EQ(block(players[1], ogre, 0, golem->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(wallId), nullptr); // 1 deathtouch damage is lethal
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(ogre->getId()), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(golem->getId()), golem);
    EXPECT_EQ(golem->getDamage(), 3);
    const auto flags = noticesOf(ges, Event_GameLogNotice::LETHAL_DAMAGE);
    ASSERT_EQ(flags.size(), 1);
    EXPECT_EQ(flags.first().card_id(), golem->getId());
}

TEST_F(CombatDamageTest, FirstStrikeKillsBeforeTheRegularStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *duelist = put(players[0], "Test Duelist");
    Server_Card *striker = put(players[1], "Test Striker");
    Server_Card *blocker = put(players[1], "Test Bear");
    const int bearId = bear->getId();
    const int blockerId = blocker->getId();
    attackAndAdvance({bear, duelist});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], striker, 0, bearId, b), Response::RespOk);
    ASSERT_EQ(block(players[1], blocker, 0, duelist->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);

    // First strike: the striker kills the bear and the duelist kills its blocker; neither dealt back.
    GameEventStorage first;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], first, rc), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(bearId), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(blockerId), nullptr);
    EXPECT_EQ(striker->getDamage(), 0);
    EXPECT_EQ(duelist->getDamage(), 0);

    // Regular step: the duelist strikes again but stays blocked with no blocker left, so nobody takes damage.
    GameEventStorage second;
    ASSERT_EQ(dealRaw(players[0], second, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(striker->getDamage(), 0);
    EXPECT_EQ(game->getCombat().getDamageStep(), 2);

    // Undoing both deals brings back both creatures, blocking and blocked as before.
    Command_UndoResolve undo;
    ResponseContainer urc(0);
    GameEventStorage u2, u1;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, u2), Response::RespOk);
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, u1), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(bearId), nullptr);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(blockerId), nullptr);
    const CombatAttack *bearAttack = game->getCombat().findAttack(0, bearId);
    ASSERT_NE(bearAttack, nullptr);
    EXPECT_EQ(bearAttack->blockers, (QList<QPair<int, int>>{{1, striker->getId()}}));
    const CombatAttack *duelistAttack = game->getCombat().findAttack(0, duelist->getId());
    ASSERT_NE(duelistAttack, nullptr);
    EXPECT_EQ(duelistAttack->blockers, (QList<QPair<int, int>>{{1, blockerId}}));
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
}

TEST_F(CombatDamageTest, ABlockerMovedAwayByHandLeavesTheAttackerBlocked)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *trampler = put(players[0], "Test Trampler");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *spider = put(players[1], "Test Spider");
    attackAndAdvance({bear, trampler});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(block(players[1], spider, 0, trampler->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    for (Server_Card *gone : {wall, spider}) {
        CardToMove move;
        move.set_card_id(gone->getId());
        GameEventStorage m;
        ASSERT_EQ(players[1]->moveCard(m, zone(players[1], ZoneNames::TABLE), {&move},
                                       zone(players[1], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    EXPECT_TRUE(game->getCombat().findAttack(0, bear->getId())->blocked);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 36); // only the trampler's 4: the bear stays blocked
}

/// T1b: loyalty or defense counters on an attacked permanent, as the test sees them.
static int countersOf(const Server_Card *card, const char *kind)
{
    return card->getCounter(card->counterIdForType(QString::fromLatin1(kind)));
}

/// Gives @p card counters through the command, as a player would (the server's state-based action tracking sees it).
static void setCounters(Server_Player *owner, Server_Card *card, const char *kind, int value)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(card->getId());
    cmd->set_counter_type(kind);
    cmd->set_counter_value(value);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(owner->processGameCommand(command, rc, ges), Response::RespOk);
}

/// Deals through the full command path, so the state-based actions run after it as they do in a game.
static Response::ResponseCode dealProcessed(Server_Player *player,
                                            GameEventStorage &ges,
                                            ResponseContainer &rc,
                                            const QList<CombatAssignment> &assignments = {})
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_DealCombatDamage::ext);
    for (const CombatAssignment &a : assignments) {
        cmd->add_assignments()->CopyFrom(a);
    }
    return player->processGameCommand(command, rc, ges);
}

static Response::ResponseCode undoProcessed(Server_Player *player)
{
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->processGameCommand(command, rc, ges);
}

TEST_F(CombatDamageTest, CombatDamageToAnAttackedPlaneswalkerRemovesLoyaltyAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *walker = put(players[1], "Test Walker");
    setCounters(players[1], walker, "loyalty", 4);
    ASSERT_EQ(countersOf(walker, "loyalty"), 4);
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear, 1, walker->getId());
    GameEventStorage g;
    ASSERT_EQ(confirm(players[0], g), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlocks(players[1], g), Response::RespOk);

    ResponseContainer prc(0);
    GameEventStorage pges;
    ASSERT_EQ(dealRaw(players[0], pges, prc, true), Response::RespOk);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(prc.getResponseExtension());
    EXPECT_TRUE(plan->can_deal());
    ASSERT_EQ(plan->assignment_size(), 1);
    EXPECT_EQ(plan->assignment(0).target_card_id(), walker->getId());
    EXPECT_EQ(plan->assignment(0).amount(), 2);
    for (const auto &issue : plan->issue()) {
        EXPECT_NE(issue.severity(), Response_CombatDamagePlan::Issue::MANUAL);
    }

    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(dealProcessed(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40); // not the player
    EXPECT_EQ(countersOf(walker, "loyalty"), 2);
    EXPECT_EQ(walker->getDamage(), 0); // loyalty, not marked damage
    ASSERT_EQ(undoProcessed(players[0]), Response::RespOk);
    EXPECT_EQ(countersOf(walker, "loyalty"), 4);
}

TEST_F(CombatDamageTest, LethalDamageToAnAttackedPlaneswalkerSendsItToTheGraveyardAndUndoBringsItBack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *walker = put(players[1], "Test Walker");
    setCounters(players[1], walker, "loyalty", 4);
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear, 1, walker->getId());
    declareOk(ogre, 1, walker->getId());
    GameEventStorage g;
    ASSERT_EQ(confirm(players[0], g), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlocks(players[1], g), Response::RespOk);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(dealProcessed(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(walker->getId()), nullptr);
    int inGrave = 0;
    for (const Server_Card *c : zone(players[1], ZoneNames::GRAVE)->getCards()) {
        inGrave += c->getName() == QLatin1String("Test Walker");
    }
    EXPECT_EQ(inGrave, 1);

    // Undo goes back through the state-based action and then the damage.
    for (int i = 0; i < 2 && game->hasResolveHistory(); ++i) {
        ASSERT_EQ(undoProcessed(players[0]), Response::RespOk) << "undo " << i;
        if (zone(players[1], ZoneNames::TABLE)->getCards().size() > 0) {
            bool back = false;
            for (const Server_Card *c : zone(players[1], ZoneNames::TABLE)->getCards()) {
                back |= c->getName() == QLatin1String("Test Walker") && countersOf(c, "loyalty") == 4;
            }
            if (back) {
                return;
            }
        }
    }
    ADD_FAILURE() << "the planeswalker did not come back with its loyalty";
}

TEST_F(CombatDamageTest, CombatDamageToAnAttackedBattleRemovesDefenseCountersAndDefeatsItAtZero)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *siege = put(players[1], "Test Siege");
    setCounters(players[1], siege, "defense", 5);
    ASSERT_EQ(countersOf(siege, "defense"), 5);
    game->setActivePhase(kDeclareAttackers);
    declareOk(ogre, 1, siege->getId());
    GameEventStorage g;
    ASSERT_EQ(confirm(players[0], g), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlocks(players[1], g), Response::RespOk);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(dealProcessed(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(countersOf(siege, "defense"), 2);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(siege->getId()), nullptr);

    // Undo restores the counters.
    ASSERT_EQ(undoProcessed(players[0]), Response::RespOk);
    EXPECT_EQ(countersOf(siege, "defense"), 5);
    (void)bear;
}

TEST_F(CombatDamageTest, ABattleWithNoDefenseLeftGoesToItsOwnersGraveyard)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *siege = put(players[1], "Test Siege");
    setCounters(players[1], siege, "defense", 5);
    game->setActivePhase(kDeclareAttackers);
    declareOk(ogre, 1, siege->getId());
    declareOk(bear, 1, siege->getId());
    GameEventStorage g;
    ASSERT_EQ(confirm(players[0], g), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlocks(players[1], g), Response::RespOk);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(dealProcessed(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(siege->getId()), nullptr);
    int inGrave = 0;
    for (const Server_Card *c : zone(players[1], ZoneNames::GRAVE)->getCards()) {
        inGrave += c->getName() == QLatin1String("Test Siege");
    }
    EXPECT_EQ(inGrave, 1);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);

    for (int i = 0; i < 2 && game->hasResolveHistory(); ++i) {
        ASSERT_EQ(undoProcessed(players[0]), Response::RespOk) << "undo " << i;
    }
    bool back = false;
    for (const Server_Card *c : zone(players[1], ZoneNames::TABLE)->getCards()) {
        back |= c->getName() == QLatin1String("Test Siege") && countersOf(c, "defense") == 5;
    }
    EXPECT_TRUE(back);
}

TEST_F(CombatDamageTest, LifelinkAndInfectOnAnAttackedPlaneswalkerKeepTheirRules)
{
    startGame();
    Server_Card *vampire = put(players[0], "Test Vampire");
    Server_Card *plague = put(players[0], "Test Plague Rat");
    Server_Card *walker = put(players[1], "Test Walker");
    setCounters(players[1], walker, "loyalty", 4);
    game->setActivePhase(kDeclareAttackers);
    declareOk(vampire, 1, walker->getId());
    declareOk(plague, 1, walker->getId());
    GameEventStorage g;
    ASSERT_EQ(confirm(players[0], g), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlocks(players[1], g), Response::RespOk);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(dealProcessed(players[0], ges, rc), Response::RespOk);
    // 2 lifelink damage gains life; infect's 2 still just removes counters: 4 - 2 - 2 = 0.
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(walker->getId()), nullptr);
}

TEST_F(CombatDamageTest, ExplicitAssignmentsMayDamageAnAttackedPlaneswalkerOnly)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *walker = put(players[1], "Test Walker");
    Server_Card *other = put(players[1], "Test Siege");
    setCounters(players[1], walker, "loyalty", 4);
    setCounters(players[1], other, "defense", 5);
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear, 1, walker->getId());
    GameEventStorage g;
    ASSERT_EQ(confirm(players[0], g), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlocks(players[1], g), Response::RespOk);
    ResponseContainer rc(0);
    CombatAssignment onOther = assignment(0, bear->getId(), 1, 1);
    onOther.set_target_card_id(other->getId()); // nobody attacks it
    GameEventStorage refused;
    EXPECT_EQ(dealProcessed(players[0], refused, rc, {onOther}), Response::RespContextError);
    EXPECT_EQ(countersOf(other, "defense"), 5);
    CombatAssignment onWalker = assignment(0, bear->getId(), 1, 2);
    onWalker.set_target_card_id(walker->getId());
    GameEventStorage ok;
    ASSERT_EQ(dealProcessed(players[0], ok, rc, {onWalker}), Response::RespOk);
    EXPECT_EQ(countersOf(walker, "loyalty"), 2);
}

TEST_F(CombatDamageTest, UnsureAttackersRefuseTheWholeDeal)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *star = put(players[0], "Test Star");
    attackAndAdvance({bear, star});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);

    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_EQ(dealRaw(players[0], ges, rc), Response::RespContextError);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
    EXPECT_FALSE(game->hasResolveHistory());

    // Explicit numbers get past it: the unreadable power can't be checked, so its number is applied as given.
    GameEventStorage ok;
    ASSERT_EQ(
        dealRaw(players[0], ok, rc, false, {assignment(0, bear->getId(), 1, 2), assignment(0, star->getId(), 1, 7)}),
        Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 31);
}

TEST_F(CombatDamageTest, ToxicAddsPoisonToTheDamage)
{
    commanderRules = true; // the poison counter only exists in commander games
    startGame();
    Server_Card *toxic = put(players[0], "Test Toxic");
    attackAndAdvance({toxic});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
    EXPECT_EQ(players[1]->getCounters().value(players[1]->getPoisonCounterId())->getCount(), 1);
}

TEST_F(CombatDamageTest, DamageReplacersRefuseTheAutomaticDeal)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    attackAndAdvance({bear});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    put(players[2], "Test Prevention");
    GameEventStorage g2;
    ResponseContainer rc2(0);
    ASSERT_EQ(dealRaw(players[0], g2, rc2, true), Response::RespOk);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(rc2.getResponseExtension());
    EXPECT_FALSE(plan->can_deal());
    bool named = false;
    for (const auto &issue : plan->issue()) {
        named |= QString::fromStdString(issue.reason()).contains("replacement");
    }
    EXPECT_TRUE(named);
}

TEST_F(CombatDamageTest, ExplicitAssignmentsAreCheckedAgainstTheCombat)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *bystander = put(players[0], "Test Ogre");
    attackAndAdvance({bear});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(dealRaw(players[0], ges, rc, false, {assignment(0, bystander->getId(), 1, 3)}),
              Response::RespContextError);
    EXPECT_EQ(dealRaw(players[0], ges, rc, false, {assignment(0, bear->getId(), 9, 3)}), Response::RespContextError);
    EXPECT_EQ(dealRaw(players[0], ges, rc, false, {assignment(0, bear->getId(), 1, -1)}), Response::RespContextError);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    // Not the player it attacks, and not its power (CR 510.1).
    EXPECT_EQ(dealRaw(players[0], ges, rc, false, {assignment(0, bear->getId(), 2, 2)}), Response::RespContextError);
    EXPECT_EQ(dealRaw(players[0], ges, rc, false, {assignment(0, bear->getId(), 1, 4)}), Response::RespContextError);
    EXPECT_EQ(dealRaw(players[0], ges, rc, false, {assignment(0, bear->getId(), 1, 1)}), Response::RespContextError);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
    GameEventStorage ok;
    EXPECT_EQ(dealRaw(players[0], ok, rc, false, {assignment(0, bear->getId(), 1, 2)}), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

static CombatAssignment onCreature(int sourcePlayer, int sourceCard, int targetPlayer, int targetCard, int amount)
{
    CombatAssignment a = assignment(sourcePlayer, sourceCard, targetPlayer, amount);
    a.set_target_card_id(targetCard);
    return a;
}

TEST_F(CombatDamageTest, ExplicitAssignmentsMustAddUpToEachSourcesPower)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    attackAndAdvance({bear, ogre});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    ResponseContainer rc(0);
    GameEventStorage ges;
    const CombatAssignment bearHit = assignment(0, bear->getId(), 1, 2);
    const CombatAssignment ogreHit = assignment(0, ogre->getId(), 1, 3);
    // The ogre left out, the bear twice over, and a sum that would overflow an int.
    for (const QList<CombatAssignment> &bad :
         {QList<CombatAssignment>{bearHit}, QList<CombatAssignment>{bearHit, bearHit, ogreHit},
          QList<CombatAssignment>{assignment(0, bear->getId(), 1, 2147483647),
                                  assignment(0, bear->getId(), 1, 2147483647), ogreHit}}) {
        EXPECT_EQ(dealRaw(players[0], ges, rc, false, bad), Response::RespContextError);
    }
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(dealRaw(players[0], ges, rc, false, {bearHit, ogreHit}), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 35);
}

TEST_F(CombatDamageTest, ExplicitAssignmentsFollowTheBlocks)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *spider = put(players[1], "Test Spider");
    attackAndAdvance({bear, ogre});
    GameEventStorage c;
    ASSERT_EQ(block(players[1], spider, 0, bear->getId(), c), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    ResponseContainer rc(0);
    GameEventStorage ges;
    const CombatAssignment bearHit = onCreature(0, bear->getId(), 1, spider->getId(), 2);
    const CombatAssignment ogreHit = assignment(0, ogre->getId(), 1, 3);
    const CombatAssignment spiderHit = onCreature(1, spider->getId(), 0, bear->getId(), 1);
    // A blocker hitting a creature it doesn't block, a blocker hitting a player, a blocked non-trampler reaching
    // the player, and an unblocked attacker hitting a blocker.
    for (const QList<CombatAssignment> &bad :
         {QList<CombatAssignment>{bearHit, ogreHit, onCreature(1, spider->getId(), 0, ogre->getId(), 1)},
          QList<CombatAssignment>{bearHit, ogreHit, assignment(1, spider->getId(), 0, 1)},
          QList<CombatAssignment>{assignment(0, bear->getId(), 1, 2), ogreHit, spiderHit},
          QList<CombatAssignment>{bearHit, onCreature(0, ogre->getId(), 1, spider->getId(), 3), spiderHit}}) {
        EXPECT_EQ(dealRaw(players[0], ges, rc, false, bad), Response::RespContextError);
    }
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(dealRaw(players[0], ges, rc, false, {bearHit, ogreHit, spiderHit}), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
}

TEST_F(CombatDamageTest, ExplicitTrampleOwesBlockersLethalDamageFirst)
{
    startGame();
    Server_Card *trampler = put(players[0], "Test Trampler");
    Server_Card *spider = put(players[1], "Test Spider");
    attackAndAdvance({trampler});
    GameEventStorage c;
    ASSERT_EQ(block(players[1], spider, 0, trampler->getId(), c), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    ResponseContainer rc(0);
    GameEventStorage ges;
    const CombatAssignment spiderHit = onCreature(1, spider->getId(), 0, trampler->getId(), 1);
    EXPECT_EQ(dealRaw(players[0], ges, rc, false,
                      {onCreature(0, trampler->getId(), 1, spider->getId(), 2), assignment(0, trampler->getId(), 1, 2),
                       spiderHit}),
              Response::RespContextError);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(dealRaw(players[0], ges, rc, false,
                      {onCreature(0, trampler->getId(), 1, spider->getId(), 3), assignment(0, trampler->getId(), 1, 1),
                       spiderHit}),
              Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
}

TEST_F(CombatDamageTest, ExplicitAssignmentsGetTheirKeywordEffectsFromTheCards)
{
    commanderRules = true; // the poison counter only exists in commander games
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *vampire = put(players[0], "Test Vampire");
    Server_Card *rat = put(players[0], "Test Plague Rat");
    attackAndAdvance({ogre, vampire, rat});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    ResponseContainer rc(0);
    GameEventStorage ges;
    // Every flag the client sends is wrong: poison and lifelink on the ogre, neither on the vampire and the rat.
    ASSERT_EQ(dealRaw(players[0], ges, rc, false,
                      {assignment(0, ogre->getId(), 1, 3, true, true), assignment(0, vampire->getId(), 1, 2),
                       assignment(0, rat->getId(), 1, 2)}),
              Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    EXPECT_EQ(players[1]->getLifeTotal(), 35);
    EXPECT_EQ(players[1]->getCounters().value(players[1]->getPoisonCounterId())->getCount(), 2);
}

TEST_F(CombatDamageTest, ExplicitDeathtouchComesFromTheCard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({bear});
    GameEventStorage c;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), c), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    CombatAssignment hit = onCreature(0, bear->getId(), 1, wall->getId(), 2);
    hit.set_deathtouch(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    Command_DealCombatDamage cmd;
    cmd.set_preview(true);
    cmd.add_assignments()->CopyFrom(hit);
    ASSERT_EQ(players[0]->cmdDealCombatDamage(cmd, rc, ges), Response::RespOk);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
    ASSERT_GE(plan->assignment_size(), 1);
    EXPECT_FALSE(plan->assignment(0).deathtouch());
    EXPECT_FALSE(plan->assignment(0).lethal());
}

// "As though it weren't blocked" is all or nothing: without trample none of it can be split off.
TEST_F(CombatDamageTest, ExplicitAsThoughUnblockedDamageIsAllOrNothing)
{
    startGame();
    Server_Card *thorn = put(players[0], "Test Thorn");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({thorn});
    GameEventStorage c;
    ASSERT_EQ(block(players[1], wall, 0, thorn->getId(), c), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    const int life = players[1]->getLifeTotal();

    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_NE(dealRaw(players[0], ges, rc, false,
                      {onCreature(0, thorn->getId(), 1, wall->getId(), 1), assignment(0, thorn->getId(), 1, 3)}),
              Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life);
    GameEventStorage all;
    ResponseContainer arc(0);
    EXPECT_EQ(dealRaw(players[0], all, arc, false, {assignment(0, thorn->getId(), 1, 4)}), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life - 4);
}

// CR 702.19b: splitting a trampler's damage is trampling over, so each blocker is owed lethal damage first, even when
// the trampler may also assign as though unblocked. Deathtouch lowers lethal to 1.
TEST_F(CombatDamageTest, ExplicitSplitOfAnOptionallyUnblockedTramplerOwesLethalDamage)
{
    startGame();
    Server_Card *rhino = put(players[0], "Test Rhino");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({rhino});
    GameEventStorage c;
    ASSERT_EQ(block(players[1], wall, 0, rhino->getId(), c), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    const int life = players[1]->getLifeTotal();

    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_NE(dealRaw(players[0], ges, rc, false,
                      {onCreature(0, rhino->getId(), 1, wall->getId(), 1), assignment(0, rhino->getId(), 1, 3)}),
              Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life);
    GameEventStorage all;
    ResponseContainer arc(0);
    EXPECT_EQ(dealRaw(players[0], all, arc, false, {assignment(0, rhino->getId(), 1, 4)}), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life - 4);
}

// CR 702.164: toxic applies to combat damage however it was assigned.
TEST_F(CombatDamageTest, ExplicitAssignmentsAddToxicPoison)
{
    startGame();
    Server_Card *toxic = put(players[0], "Test Toxic");
    attackAndAdvance({toxic});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    const int poisonId = players[1]->getPoisonCounterId();
    ASSERT_NE(poisonId, -1);
    const int before = players[1]->getCounters().value(poisonId)->getCount();

    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc, false, {assignment(0, toxic->getId(), 1, 1)}), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(poisonId)->getCount(), before + 1);
}

TEST_F(CombatDamageTest, CommanderDamageGoesThroughTheCounterOnceAndUndoesCleanly)
{
    commanderRules = true;
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    GameEventStorage reg;
    players[0]->registerCommander(ogre, &reg, true);
    const int counterId = players[1]->getCommanderDamageCounterId(ogre);
    ASSERT_NE(counterId, -1);
    attackAndAdvance({ogre});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    ASSERT_EQ(players[1]->getLifeTotal(), 40);

    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(counterId)->getCount(), 3);
    EXPECT_EQ(players[1]->getLifeTotal(), 37); // mirrored once, not twice

    GameEventStorage uges;
    ResponseContainer urc(0);
    Command_UndoResolve undo;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, uges), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(counterId)->getCount(), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(CombatDamageTest, TwentyOneCommanderDamageNoticeFiresOnce)
{
    commanderRules = true;
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    GameEventStorage reg;
    players[0]->registerCommander(ogre, &reg, true);
    const int counterId = players[1]->getCommanderDamageCounterId(ogre);
    ASSERT_NE(counterId, -1);
    ASSERT_TRUE(players[1]->getCounters().value(counterId)->setCount(19));
    attackAndAdvance({ogre});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COMMANDER_DAMAGE_LETHAL).size(), 1);
}

TEST_F(CombatDamageTest, UndoIsRefusedOncePlayersChangeTheBoardOrAnotherUnitIsOnTop)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    attackAndAdvance({bear});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);

    Command_UndoResolve undo;
    ResponseContainer urc(0);
    GameEventStorage byOther;
    // #2131 (UNDO-S4): another player's undo asks the unit's owner instead of being refused; it opens a rewind
    // request and changes nothing until the owner approves.
    EXPECT_EQ(players[2]->cmdUndoResolve(undo, urc, byOther), Response::RespOk);
    EXPECT_TRUE(rewindvote::isPending(game));
    EXPECT_EQ(players[1]->getLifeTotal(), 38);

    game->setActivePhase(kMain2); // combat ends; the unit is still on the history but can't be undone
    GameEventStorage late;
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, urc, late), Response::RespContextError);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(noticesOf(late, Event_GameLogNotice::UNDO_RESOLVE_FAILED).size(), 1);
}

/// blk-13b: DamagePlanner::applyCombatAssignment, the per-assignment entry point for the combat loop.
class CombatApplyTest : public CombatDamageTest
{
protected:
    rules::CardFace face;
    QList<damageplanner::Step> steps;
    QSet<const Server_Card *> leaving;
    QList<Server_Player *> live;
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;

    damageplanner::CombatAssignment assign(Server_Card *source, Server_Player *victim, Server_Card *victimCard, int n)
    {
        damageplanner::CombatAssignment a;
        a.source = source;
        a.controller = players[0];
        a.victim = victim;
        a.victimCard = victimCard;
        a.amount = n;
        return a;
    }

    void begin()
    {
        for (auto *p : players) {
            live.append(p);
        }
    }
};

TEST_F(CombatApplyTest, PlayerLosesLifeAndLifelinkGainsTheController)
{
    startGame();
    begin();
    Server_Card *vamp = put(players[0], "Test Vampire");
    damageplanner::DamagePlanner planner(game, server.library, live, players[0], vamp, nullptr, face, false, steps,
                                         leaving, nullptr);
    auto a = assign(vamp, players[1], nullptr, 2);
    a.lifelink = true;
    const auto r = planner.applyCombatAssignment(a, ges, undo);
    EXPECT_EQ(r.dealt, 2);
    EXPECT_EQ(r.lifeGained, 2);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    EXPECT_EQ(undo.size(), 2);
}

TEST_F(CombatApplyTest, WithoutLifelinkNobodyGains)
{
    startGame();
    begin();
    Server_Card *bear = put(players[0], "Test Bear");
    damageplanner::DamagePlanner planner(game, server.library, live, players[0], bear, nullptr, face, false, steps,
                                         leaving, nullptr);
    const auto r = planner.applyCombatAssignment(assign(bear, players[1], nullptr, 2), ges, undo);
    EXPECT_EQ(r.lifeGained, 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(CombatApplyTest, DeathtouchMarksDamageAsLethalForACreature)
{
    startGame();
    begin();
    Server_Card *assassin = put(players[0], "Test Assassin");
    Server_Card *ogre = put(players[1], "Test Ogre");
    damageplanner::DamagePlanner planner(game, server.library, live, players[0], assassin, nullptr, face, false, steps,
                                         leaving, nullptr);
    auto a = assign(assassin, players[1], ogre, 1);
    a.deathtouch = true;
    const auto r = planner.applyCombatAssignment(a, ges, undo);
    EXPECT_EQ(ogre->getDamage(), 1);
    EXPECT_EQ(r.marked, 1);
    EXPECT_TRUE(r.lethal);
    ASSERT_EQ(planner.combatDamaged.size(), 1);
    EXPECT_TRUE(planner.combatDamaged[0].lethal);
    EXPECT_EQ(planner.combatDamaged[0].card, ogre);
}

TEST_F(CombatApplyTest, NonDeathtouchDamageIsNotLethalAndLifelinkWorksOnCreatures)
{
    startGame();
    begin();
    Server_Card *vamp = put(players[0], "Test Vampire");
    Server_Card *ogre = put(players[1], "Test Ogre");
    damageplanner::DamagePlanner planner(game, server.library, live, players[0], vamp, nullptr, face, false, steps,
                                         leaving, nullptr);
    auto a = assign(vamp, players[1], ogre, 2);
    a.lifelink = true;
    const auto r = planner.applyCombatAssignment(a, ges, undo);
    EXPECT_FALSE(r.lethal);
    EXPECT_EQ(ogre->getDamage(), 2);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(CombatApplyTest, InfectDamageToACreatureIsCountersButDeathtouchStillLethal)
{
    startGame();
    begin();
    Server_Card *rat = put(players[0], "Test Plague Rat");
    Server_Card *ogre = put(players[1], "Test Ogre");
    damageplanner::DamagePlanner planner(game, server.library, live, players[0], rat, nullptr, face, false, steps,
                                         leaving, nullptr);
    auto a = assign(rat, players[1], ogre, 2);
    a.asCounters = true;
    a.deathtouch = true;
    const auto r = planner.applyCombatAssignment(a, ges, undo);
    EXPECT_EQ(ogre->getDamage(), 0);
    EXPECT_EQ(ogre->getCounter(ogre->counterIdForType(QStringLiteral("M1M1"))), 2);
    EXPECT_TRUE(r.lethal);
}

TEST_F(CombatApplyTest, ZeroDamageDoesNothing)
{
    startGame();
    begin();
    Server_Card *vamp = put(players[0], "Test Vampire");
    damageplanner::DamagePlanner planner(game, server.library, live, players[0], vamp, nullptr, face, false, steps,
                                         leaving, nullptr);
    auto a = assign(vamp, players[1], nullptr, 0);
    a.lifelink = true;
    const auto r = planner.applyCombatAssignment(a, ges, undo);
    EXPECT_EQ(r.dealt, 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_TRUE(undo.isEmpty());
}

} // namespace
