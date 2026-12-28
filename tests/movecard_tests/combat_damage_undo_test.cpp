/** @file auto_pass_test.cpp
 *  @brief Tests for step auto-advance: out of the draw step after a hand draw, to declare blockers after the attackers
 * are confirmed, to combat damage after the blockers lock, and to end of combat and the second main phase after damage.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/rewind_vote.h"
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

#include <QList>
#include <QString>
#include <QStringList>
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
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"clock", "Name:Test Clock\nManaCost:2\nTypes:Artifact\nT:Mode$ Phase | Phase$ Draw | ValidPlayer$ You | "
              "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"closer", "Name:Test Closer\nManaCost:2\nTypes:Artifact\nT:Mode$ Phase | Phase$ EndCombat | ValidPlayer$ You | "
               "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"insight", "Name:Test Insight\nManaCost:2 U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"charge", "Name:Test Charge\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | Duration$ "
               "UntilEndOfCombat\n"},
    {"rally", "Name:Test Rally\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
              "Targeted | StaticAbilities$ Lure | Duration$ UntilEndOfCombat\nSVar:Lure:Mode$ MustAttack | "
              "ValidCreature$ Creature.IsRemembered\n"},
    {"phoenix", "Name:Test Phoenix\nManaCost:1 R\nTypes:Creature Bird\nPT:2/2\nT:Mode$ ChangesZone | Origin$ "
                "Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ "
                "TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"latecomer", "Name:Test Latecomer\nManaCost:2\nTypes:Artifact\nT:Mode$ Phase | Phase$ Main2 | ValidPlayer$ You | "
                  "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"raider", "Name:Test Raider\nManaCost:1 R\nTypes:Creature Goblin\nPT:2/2\nT:Mode$ Attacks | ValidCard$ Card.Self | "
               "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Striker", "Test Clock", "Test Closer", "Test Insight",
                             "Test Charge", "Test Rally", "Test Phoenix", "Test Latecomer", "Test Raider"}) {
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

class CombatUndoTest : public ::testing::Test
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
};

class CombatUndoCommands : public CombatUndoTest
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

constexpr int kCombatDamage = 7;
constexpr int kEndOfCombat = 8;
constexpr int kMain1Phase = 3;

class CombatDamageUndo : public CombatUndoCommands
{
protected:
    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return run(player, command);
    }

    /// One bear attacks player 1, blockers locked, damage dealt: the server has moved on to the second main phase.
    void damageDealt(const QString &name = "Test Bear")
    {
        attackWith(name);
        ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
        ASSERT_EQ(dealCmd(), Response::RespOk);
    }
};

TEST_F(CombatDamageUndo, PlainDamageUndoesAfterAdvance)
{
    startGame();
    damageDealt();
    ASSERT_EQ(phase(), kMain2);
    ASSERT_EQ(players[1]->getLifeTotal(), 38);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(phase(), kCombatDamage);
    EXPECT_TRUE(game->getCombat().isActive());
    EXPECT_EQ(attackCount(), 1);
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
    int attacking = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        attacking += card->getAttacking() ? 1 : 0;
    }
    EXPECT_EQ(attacking, 1);
}

TEST_F(CombatDamageUndo, EveryClientGetsThePhaseAndCombatBack)
{
    startGame();
    QStringList seen;
    uis[2]->log = &seen;
    damageDealt();
    seen.clear();
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_TRUE(seen.contains(QStringLiteral("Event_SetActivePhase:%1").arg(kCombatDamage)) ||
                seen.contains(QStringLiteral("SetActivePhase:%1").arg(kCombatDamage)))
        << seen.join(',').toStdString();
    EXPECT_TRUE(seen.join(',').contains("CombatChanged")) << seen.join(',').toStdString();
    uis[2]->log = nullptr;
}

TEST_F(CombatDamageUndo, DealAgainAfterUndoAdvancesAgain)
{
    startGame();
    damageDealt();
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    EXPECT_EQ(phase(), kMain2);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(CombatDamageUndo, SecondUndoOpensARewindVoteAndAThirdIsRefused)
{
    startGame();
    damageDealt();
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    // #2131: the defender's blocker confirmation is an undo entry of its own now, so a second undo does not take back
    // anything: it only asks player 1 to approve rewinding their action. A third undo while that asks is refused.
    EXPECT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_TRUE(rewindvote::isPending(game));
    EXPECT_NE(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(phase(), kCombatDamage);
}

TEST_F(CombatDamageUndo, FirstStrikeTwoStepsUndoesBothAfterAdvance)
{
    startGame();
    attackWith("Test Striker");
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    ASSERT_EQ(phase(), kMain2);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(phase(), kCombatDamage);
    EXPECT_EQ(game->getCombat().getDamageStep(), 1);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
}

TEST_F(CombatDamageUndo, EndOfCombatTriggerOfferedRefuses)
{
    startGame();
    put(players[0], "Test Closer");
    damageDealt();
    ASSERT_EQ(phase(), kEndOfCombat);
    const int before = players[1]->getLifeTotal();
    EXPECT_NE(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), before);
    EXPECT_EQ(phase(), kEndOfCombat);
}

TEST_F(CombatDamageUndo, PlayerActionInBetweenRefuses)
{
    startGame();
    damageDealt();
    Server_Card *land = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_NE(land, nullptr);
    EXPECT_NE(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(phase(), kMain2);
}

TEST_F(CombatDamageUndo, ManualPhaseChangeAfterwardsRefuses)
{
    startGame();
    damageDealt();
    game->setActivePhase(kMain2 + 1);
    EXPECT_NE(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(CombatDamageUndo, NewTurnDropsTheSnapshot)
{
    startGame();
    damageDealt();
    ASSERT_EQ(passCmd(players[0]), Response::RespOk);
    game->setActivePhase(kMain1Phase);
    EXPECT_NE(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

class CombatUndoSpells : public CombatDamageUndo
{
protected:
    /// Casts @p spellName (put on the stack) at @p target and resolves it.
    void cast(const QString &spellName, Server_Card *target)
    {
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(0);
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage arrowEvents;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
        Command_ResolveCard resolve;
        resolve.set_card_id(spell->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    }

    Server_Card *onTable(Server_Player *player, const QString &name) const
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    int tableSize(Server_Player *player) const
    {
        return zone(player, ZoneNames::TABLE)->getCards().size();
    }
};

TEST_F(CombatUndoSpells, UntilEndOfCombatPumpAndEffectAreBackAndExpireAgain)
{
    startGame();
    attackWith();
    Server_Card *bear = onTable(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    cast("Test Charge", bear);
    cast("Test Rally", bear);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().duration.kind == serverrules::Duration::Kind::EndOfCombat);
    const QStringList staticsBefore = game->getEffectStatics().first().statics;
    const auto pumpBefore = game->getEotBuffs().first().duration;
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    ASSERT_EQ(phase(), kMain2);
    EXPECT_EQ(players[1]->getLifeTotal(), 35); // 2 + 3
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().duration.kind == serverrules::Duration::Kind::EndOfCombat);
    EXPECT_EQ(game->getEffectStatics().first().statics, staticsBefore);
    EXPECT_TRUE(game->getEotBuffs().first().duration == pumpBefore);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    EXPECT_EQ(phase(), kMain2);
    EXPECT_EQ(players[1]->getLifeTotal(), 35);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(CombatUndoSpells, AttackerAndBlockerThatDiedComeBackInCombat)
{
    startGame();
    attackWith();
    Server_Card *blocker = put(players[1], "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(block(players[1], blocker, 0, onTable(players[0], "Test Bear")->getId(), ges), Response::RespOk);
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    ASSERT_EQ(phase(), kMain2);
    ASSERT_EQ(onTable(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(onTable(players[1], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    Server_Card *attacker = onTable(players[0], "Test Bear");
    Server_Card *back = onTable(players[1], "Test Bear");
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(attacker->getAttacking());
    EXPECT_EQ(phase(), kCombatDamage);
    ASSERT_EQ(attackCount(), 1);
    const auto attack = game->getCombat().getAttacks().first();
    EXPECT_EQ(attack.attackerCardId, attacker->getId());
    ASSERT_EQ(attack.blockers.size(), 1);
    EXPECT_EQ(attack.blockers.first().second, back->getId());
}

TEST_F(CombatUndoSpells, DiesTriggerOfferMadeByTheDealIsWithdrawn)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    declareOk(put(players[0], "Test Phoenix"));
    ASSERT_EQ(confirmCmd(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    Server_Card *blocker = put(players[1], "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(block(players[1], blocker, 0, onTable(players[0], "Test Phoenix")->getId(), ges), Response::RespOk);
    ASSERT_EQ(confirmCmd(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(dealCmd(), Response::RespOk);
    ASSERT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty()) << "the dies trigger was not offered";
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_NE(onTable(players[0], "Test Phoenix"), nullptr);
    EXPECT_NE(onTable(players[1], "Test Bear"), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(CombatUndoSpells, Main2TriggerOfferedByTheAdvanceRefusesAndChangesNothing)
{
    startGame();
    put(players[0], "Test Latecomer");
    damageDealt();
    ASSERT_EQ(phase(), kMain2);
    ASSERT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty()) << "the main 2 trigger was not offered";
    const int stack = zone(players[0], ZoneNames::STACK)->getCards().size();
    EXPECT_NE(undo(players[0]), Response::RespOk);
    EXPECT_EQ(phase(), kMain2);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), stack);
    EXPECT_FALSE(game->getCombat().isActive());
}

TEST_F(CombatUndoSpells, HandMoveInBetweenRefusesAndChangesNothing)
{
    startGame();
    damageDealt();
    const int mine = tableSize(players[0]);
    ASSERT_NE(put(players[0], "Test Insight", ZoneNames::TABLE), nullptr);
    EXPECT_NE(undo(players[0]), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), mine + 1);
    EXPECT_EQ(phase(), kMain2);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_FALSE(game->getCombat().isActive());
}

TEST_F(CombatUndoSpells, AttackTriggerResolveUndoRestoresDeclareAttackers)
{
    startGame();
    QStringList seen;
    uis[2]->log = &seen;
    game->setActivePhase(kDeclareAttackers);
    declareOk(put(players[0], "Test Raider"));
    ASSERT_EQ(confirmCmd(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(phase(), kDeclareAttackers);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    Server_Card *trigger = zone(players[0], ZoneNames::STACK)->getCards().first();

    GameCommand resolveCmd;
    resolveCmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(trigger->getId());
    ASSERT_EQ(run(players[0], resolveCmd), Response::RespOk);
    ASSERT_EQ(phase(), kDeclareBlockers);
    EXPECT_EQ(players[0]->getLifeTotal(), 41);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());

    seen.clear();
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(phase(), kDeclareAttackers);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_TRUE(game->getCombat().isActive());
    EXPECT_TRUE(game->getCombat().getAttackersConfirmed());
    EXPECT_FALSE(game->getCombat().getBlockersConfirmed());
    EXPECT_EQ(attackCount(), 1);
    EXPECT_TRUE(seen.contains(QStringLiteral("Event_SetActivePhase:%1").arg(kDeclareAttackers)) ||
                seen.contains(QStringLiteral("SetActivePhase:%1").arg(kDeclareAttackers)))
        << seen.join(',').toStdString();

    // Resolving the trigger again advances to declare blockers a second time.
    Server_Card *triggerAgain = zone(players[0], ZoneNames::STACK)->getCards().first();
    GameCommand resolveAgain;
    resolveAgain.MutableExtension(Command_ResolveCard::ext)->set_card_id(triggerAgain->getId());
    ASSERT_EQ(run(players[0], resolveAgain), Response::RespOk);
    EXPECT_EQ(phase(), kDeclareBlockers);
    EXPECT_EQ(players[0]->getLifeTotal(), 41);
    uis[2]->log = nullptr;
}

TEST_F(CombatUndoSpells, AttackTriggerResolveUndoRefusedAfterLaterBoardChange)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    declareOk(put(players[0], "Test Raider"));
    ASSERT_EQ(confirmCmd(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    Server_Card *trigger = zone(players[0], ZoneNames::STACK)->getCards().first();
    GameCommand resolveCmd;
    resolveCmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(trigger->getId());
    ASSERT_EQ(run(players[0], resolveCmd), Response::RespOk);
    ASSERT_EQ(phase(), kDeclareBlockers);

    ASSERT_NE(put(players[0], "Test Insight", ZoneNames::TABLE), nullptr);
    EXPECT_NE(undo(players[0]), Response::RespOk);
    EXPECT_EQ(phase(), kDeclareBlockers);
    EXPECT_EQ(players[0]->getLifeTotal(), 41);
}

TEST_F(CombatUndoSpells, ConfirmAfterEarlierSpellDoesNotAttachAdvanceToSpell)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Insight", ZoneNames::STACK);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameCommand resolveCmd;
    resolveCmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ASSERT_EQ(run(players[0], resolveCmd), Response::RespOk);
    ASSERT_EQ(phase(), kDeclareAttackers);
    ASSERT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);

    declareOk(bear);
    ASSERT_EQ(confirmCmd(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(phase(), kDeclareBlockers);

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(phase(), kDeclareAttackers);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

} // namespace
