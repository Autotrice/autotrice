/** @file auto_pass_test.cpp
 *  @brief Tests for step auto-advance: out of the draw step after a hand draw, to declare blockers after the attackers are
 *         confirmed, to combat damage after the blockers lock, and to end of combat and the second main phase after damage.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_combat.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QStringList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>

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
    void sendProtocolItem(const GameEventContainer &cont) override
    {
        if (!log) {
            return;
        }
        for (const GameEvent &event : cont.event_list()) {
            std::vector<const google::protobuf::FieldDescriptor *> fields;
            event.GetReflection()->ListFields(event, &fields);
            for (const auto *field : fields) {
                if (!field->is_extension() || !field->extension_scope()) {
                    continue;
                }
                QString tag = QString::fromStdString(std::string(field->extension_scope()->name()));
                if (event.HasExtension(Event_SetActivePhase::ext)) {
                    tag += QStringLiteral(":%1").arg(event.GetExtension(Event_SetActivePhase::ext).phase());
                }
                log->append(tag);
            }
        }
    }
    /// When set, every game event this user receives is appended as its event name ("SetActivePhase:<n>" for phases).
    QStringList *log = nullptr;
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
    {"striker", "Name:Test Striker\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:First Strike\n"},
    {"clock", "Name:Test Clock\nManaCost:2\nTypes:Artifact\nT:Mode$ Phase | Phase$ Draw | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"closer", "Name:Test Closer\nManaCost:2\nTypes:Artifact\nT:Mode$ Phase | Phase$ EndCombat | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"insight", "Name:Test Insight\nManaCost:2 U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Striker", "Test Clock", "Test Closer", "Test Insight"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;
constexpr int kMain1 = 3;
constexpr int kMain2 = 9;

class AutoPassTest : public ::testing::Test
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

    static Response::ResponseCode
    block(Server_Player *player, const Server_Card *card, int attackerPlayer, int attackerCard, GameEventStorage &ges,
          bool force = false, bool remove = false)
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

class AutoPassCommands : public AutoPassTest
{
protected:
    Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawByHand(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(1);
        return run(player, command);
    }

    Response::ResponseCode confirmCmd(Server_Player *player, Command_ConfirmCombat::Step step, bool unconfirm = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ConfirmCombat::ext);
        cmd->set_step(step);
        cmd->set_unconfirm(unconfirm);
        return run(player, command);
    }

    Response::ResponseCode dealCmd()
    {
        GameCommand command;
        command.MutableExtension(Command_DealCombatDamage::ext)->set_preview(false);
        return run(players[0], command);
    }

    /// One bear attacks player 1; attackers confirmed by command. Leaves the game in declare blockers.
    void attackWith(const QString &name = "Test Bear")
    {
        game->setActivePhase(kDeclareAttackers);
        declareOk(put(players[0], name));
        ASSERT_EQ(confirmCmd(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    }

    static Response::ResponseCode passCmd(Server_Player *player)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdNextTurn(Command_NextTurn(), rc, ges);
    }

    int phase() const
    {
        return game->getActivePhase();
    }
};

constexpr int kDraw = 2;
constexpr int kCombatDamage = 7;
constexpr int kEndOfCombat = 8;

TEST_F(AutoPassCommands, DrawByHandLeavesTheDrawStep)
{
    startGame();
    game->setActivePhase(kDraw);
    ASSERT_EQ(drawByHand(players[0]), Response::RespOk);
    EXPECT_EQ(phase(), kMain1);
}

TEST_F(AutoPassCommands, DrawStepStaysWhileATriggerWaits)
{
    startGame();
    put(players[0], "Test Clock");
    game->setActivePhase(kDraw);
    ASSERT_TRUE(game->stepsWaitOnPlayer());
    ASSERT_EQ(drawByHand(players[0]), Response::RespOk);
    EXPECT_EQ(phase(), kDraw);
}

TEST_F(AutoPassCommands, DrawStepAdvancesOnceTheDrawTriggerIsResolved)
{
    startGame();
    put(players[0], "Test Clock");
    game->setActivePhase(kDraw);
    ASSERT_TRUE(game->stepsWaitOnPlayer());
    ASSERT_EQ(drawByHand(players[0]), Response::RespOk);
    ASSERT_EQ(phase(), kDraw);
    const Server_Card *offered = nullptr;
    for (const Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            offered = c;
        }
    }
    ASSERT_NE(offered, nullptr);
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offered->getId());
    ASSERT_EQ(run(players[0], command), Response::RespOk);
    ASSERT_FALSE(game->stepsWaitOnPlayer());
    EXPECT_EQ(phase(), kMain1);
}

TEST_F(AutoPassCommands, DrawStepAdvancesOnceTheDrawTriggerIsDeclined)
{
    startGame();
    put(players[0], "Test Clock");
    game->setActivePhase(kDraw);
    ASSERT_EQ(drawByHand(players[0]), Response::RespOk);
    ASSERT_EQ(phase(), kDraw);
    const Server_Card *offered = nullptr;
    for (const Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            offered = c;
        }
    }
    ASSERT_NE(offered, nullptr);
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(0);
    move->set_start_zone(ZoneNames::STACK);
    move->set_target_player_id(0);
    move->set_target_zone(ZoneNames::GRAVE);
    move->set_x(0);
    move->set_y(0);
    move->mutable_cards_to_move()->add_card()->set_card_id(offered->getId());
    ASSERT_EQ(run(players[0], command), Response::RespOk);
    ASSERT_FALSE(game->stepsWaitOnPlayer());
    EXPECT_EQ(phase(), kMain1);
}

TEST_F(AutoPassCommands, OnlyTheActivePlayersDrawLeavesTheDrawStep)
{
    startGame();
    game->setActivePhase(kDraw);
    ASSERT_EQ(drawByHand(players[1]), Response::RespOk);
    EXPECT_EQ(phase(), kDraw);
}

TEST_F(AutoPassCommands, NothingAdvancesWithoutAutomation)
{
    startGame(false);
    game->setActivePhase(kDraw);
    ASSERT_EQ(drawByHand(players[0]), Response::RespOk);
    EXPECT_EQ(phase(), kDraw);
}

TEST_F(AutoPassCommands, AnEffectDrawInTheDrawStepDoesNotAdvance)
{
    startGame();
    game->setActivePhase(kDraw);
    Server_Card *spell = put(players[0], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ASSERT_EQ(run(players[0], command), Response::RespOk);
    EXPECT_EQ(phase(), kDraw);
    // The turn draw by hand afterwards still advances.
    ASSERT_EQ(drawByHand(players[0]), Response::RespOk);
    EXPECT_EQ(phase(), kMain1);
}

TEST_F(AutoPassCommands, ConfirmingAttackersGoesToBlockers)
{
    startGame();
    attackWith();
    EXPECT_EQ(phase(), kDeclareBlockers);
    EXPECT_TRUE(game->getCombat().getAttackersConfirmed());
}

TEST_F(AutoPassCommands, NoAttackersStaysInTheAttackStep)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(confirmCmd(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    EXPECT_EQ(phase(), kDeclareAttackers);
}

TEST_F(AutoPassCommands, UnconfirmingTheAttackersGoesBack)
{
    startGame();
    attackWith();
    ASSERT_EQ(phase(), kDeclareBlockers);
    ASSERT_EQ(confirmCmd(players[0], Command_ConfirmCombat::ATTACKERS, true), Response::RespOk);
    EXPECT_EQ(phase(), kDeclareAttackers);
    ASSERT_EQ(confirmCmd(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    EXPECT_EQ(phase(), kDeclareBlockers);
}

TEST_F(AutoPassCommands, LockedBlocksGoToCombatDamage)
{
    startGame();
    attackWith();
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    EXPECT_TRUE(game->getCombat().getBlockersConfirmed());
    EXPECT_EQ(phase(), kCombatDamage);
}

TEST_F(AutoPassCommands, UnconfirmingTheBlockersReopensTheBlockStep)
{
    startGame();
    attackWith();
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(phase(), kCombatDamage);
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS, true), Response::RespOk);
    EXPECT_EQ(phase(), kDeclareBlockers);
    EXPECT_FALSE(game->getCombat().getBlockersConfirmed());
}

TEST_F(AutoPassCommands, DamageGoesThroughEndOfCombatToMain2)
{
    startGame();
    attackWith();
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    EXPECT_EQ(phase(), kMain2);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(AutoPassCommands, FirstStrikeWaitsForTheSecondDamageStep)
{
    startGame();
    attackWith("Test Striker");
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    EXPECT_EQ(game->getCombat().getDamageStep(), 1);
    EXPECT_EQ(phase(), kCombatDamage);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    EXPECT_EQ(phase(), kMain2);
}

TEST_F(AutoPassCommands, EndOfCombatTriggerHoldsTheHopToMain2)
{
    startGame();
    put(players[0], "Test Closer");
    attackWith();
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    EXPECT_EQ(phase(), kEndOfCombat);
    EXPECT_TRUE(game->stepsWaitOnPlayer());
}

// cockatrice-commander#640: a hop a trigger held back finishes once the stack is empty, however it was emptied.
TEST_F(AutoPassCommands, EndOfCombatTriggerMovedOffTheStackResumesTheHopToMain2)
{
    startGame();
    put(players[0], "Test Closer");
    attackWith();
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    ASSERT_EQ(phase(), kEndOfCombat);
    ASSERT_TRUE(game->stepsWaitOnPlayer());
    QList<int> waiting;
    for (const Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        waiting.append(c->getId());
    }
    ASSERT_FALSE(waiting.isEmpty());
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(0);
    move->set_start_zone(ZoneNames::STACK);
    move->set_target_player_id(0);
    move->set_target_zone(ZoneNames::GRAVE);
    move->set_x(0);
    move->set_y(0);
    for (int id : waiting) {
        move->mutable_cards_to_move()->add_card()->set_card_id(id);
    }
    ASSERT_EQ(run(players[0], command), Response::RespOk);
    ASSERT_FALSE(game->stepsWaitOnPlayer());
    EXPECT_EQ(phase(), kMain2);
}

TEST_F(AutoPassCommands, AHeldHopDoesNotResumeOnceThePlayerLeftThatStep)
{
    startGame();
    put(players[0], "Test Closer");
    attackWith();
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    ASSERT_EQ(phase(), kEndOfCombat);
    game->setActivePhase(kCombatDamage); // the player steps back by hand
    for (const Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(c->getId());
        run(players[0], command);
        break;
    }
    EXPECT_FALSE(game->heldHopReady());
}

TEST_F(AutoPassCommands, AStopOnEndOfCombatHaltsThere)
{
    startGame();
    game->setPhaseStops(1, 1u << kEndOfCombat);
    attackWith();
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    EXPECT_EQ(phase(), kEndOfCombat);
}

TEST_F(AutoPassCommands, AStopOnTheNextStepIsEnteredNotSkipped)
{
    startGame();
    game->setPhaseStops(1, 1u << kCombatDamage);
    attackWith();
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    EXPECT_EQ(phase(), kCombatDamage);
}

TEST_F(AutoPassCommands, WithoutAutomationConfirmingMovesNothing)
{
    startGame(false);
    game->setActivePhase(kDeclareAttackers);
    EXPECT_EQ(confirmCmd(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespFunctionNotAllowed);
    EXPECT_EQ(phase(), kDeclareAttackers);
}

TEST_F(AutoPassCommands, AStopOnTheDrawStepHaltsThere)
{
    startGame();
    game->setPhaseStops(1, 1u << kDraw);
    game->setActivePhase(kDraw);
    ASSERT_EQ(drawByHand(players[0]), Response::RespOk);
    EXPECT_EQ(phase(), kDraw);
}

constexpr int kEndStep = 10;

TEST_F(AutoPassCommands, PassTurnHaltsAtAnOpponentsEndStepStopThenPasses)
{
    startGame();
    game->setPhaseStops(1, 1u << kEndStep);
    ASSERT_EQ(passCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), 0);
    EXPECT_EQ(phase(), kEndStep);
    ASSERT_EQ(passCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), 1);
}

TEST_F(AutoPassCommands, PassTurnHaltsEvenWithoutAutomation)
{
    startGame(false);
    game->setPhaseStops(2, 1u << kMain2);
    ASSERT_EQ(passCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), 0);
    EXPECT_EQ(phase(), kMain2);
}

TEST_F(AutoPassCommands, PassTurnIgnoresTheActivePlayersOwnStop)
{
    startGame();
    game->setPhaseStops(0, 1u << kEndStep);
    ASSERT_EQ(passCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), 1);
}

TEST_F(AutoPassCommands, PassTurnWithNoStopsPassesStraightThrough)
{
    startGame();
    ASSERT_EQ(passCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), 1);
}

TEST_F(AutoPassCommands, PassTurnDoesNotHaltAtAStopAlreadyPassedThisTurn)
{
    startGame();
    game->setPhaseStops(1, 1u << kEndStep);
    game->setActivePhase(kEndStep); // the end-step stop is announced on the way in
    ASSERT_EQ(phase(), kEndStep);
    ASSERT_EQ(passCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), 1);
}

/// Records the events player 0 receives from here on.
class AutoPassEventOrder : public AutoPassCommands
{
protected:
    QStringList log;
    void record()
    {
        log.clear();
        uis[0]->log = &log;
    }
    qsizetype at(const QString &tag) const
    {
        return log.indexOf(tag);
    }
};

TEST_F(AutoPassEventOrder, TheDrawIsSentBeforeTheMoveToMain1)
{
    startGame();
    game->setActivePhase(kDraw);
    record();
    ASSERT_EQ(drawByHand(players[0]), Response::RespOk);
    ASSERT_EQ(phase(), kMain1);
    SCOPED_TRACE(log.join(' ').toStdString());
    ASSERT_GE(at("Event_DrawCards"), 0);
    ASSERT_GE(at("Event_SetActivePhase:3"), 0);
    EXPECT_LT(at("Event_DrawCards"), at("Event_SetActivePhase:3"));
}

TEST_F(AutoPassEventOrder, TheConfirmIsSentBeforeTheMoveToBlockers)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    declareOk(put(players[0], "Test Bear"));
    record();
    ASSERT_EQ(confirmCmd(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(phase(), kDeclareBlockers);
    SCOPED_TRACE(log.join(' ').toStdString());
    ASSERT_GE(at("Event_CombatChanged"), 0);
    EXPECT_LT(at("Event_CombatChanged"), at("Event_SetActivePhase:6"));
}

TEST_F(AutoPassEventOrder, DamageIsSentBeforeEndOfCombatAndMain2)
{
    startGame();
    attackWith();
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    record();
    ASSERT_EQ(dealCmd(), Response::RespOk);
    ASSERT_EQ(phase(), kMain2);
    SCOPED_TRACE(log.join(' ').toStdString());
    const qsizetype endOfCombat = at("Event_SetActivePhase:8");
    ASSERT_GE(at("Event_SetCounter"), 0); // player 1's life
    ASSERT_GE(endOfCombat, 0);
    EXPECT_LT(at("Event_SetCounter"), endOfCombat);
    EXPECT_LT(at("Event_CombatChanged"), endOfCombat); // the damage step's own combat update
    EXPECT_LT(at("Event_GameLogNotice"), endOfCombat);
    // The combat reset follows end of combat, and main 2 comes last.
    EXPECT_GT(log.lastIndexOf("Event_CombatChanged"), endOfCombat);
    EXPECT_EQ(log.last(), "Event_SetActivePhase:9");
}

} // namespace
