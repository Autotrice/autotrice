/** @file combat_triggers_test.cpp
 *  @brief AttackersDeclared, AttackerBlocked, AttackerBlockedByCreature and AttackerUnblocked triggers (TRIG-S8).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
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
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// The grouped suite's RNG_Abstract *rng lives in movecard_rng.cpp; each fixture points it at its own RNG.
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"banner", "Name:Test Banner\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ AttackersDeclared | AttackingPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"counting",
     "Name:Test Tally\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ AttackersDeclared | AttackingPlayer$ You | ValidAttackersAmount$ X | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"snarler", "Name:Test Snarler\nManaCost:G\nTypes:Creature Wolf\nPT:2/2\n"
                "T:Mode$ AttackerBlocked | ValidCard$ Card.Self | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"biter", "Name:Test Biter\nManaCost:G\nTypes:Creature Wolf\nPT:2/2\n"
              "T:Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | ValidBlocker$ Creature | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"sentinel", "Name:Test Sentinel\nManaCost:W\nTypes:Creature Human\nPT:1/3\n"
                 "T:Mode$ AttackerBlocked | ValidCard$ Creature | ValidBlocker$ Card.Self | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"rusher", "Name:Test Rusher\nManaCost:R\nTypes:Creature Goblin\nPT:2/1\n"
               "T:Mode$ AttackerUnblocked | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"defender", "Name:Test Defender Rusher\nManaCost:R\nTypes:Creature Goblin\nPT:2/1\n"
                 "T:Mode$ AttackerUnblocked | ValidCard$ Card.Self | ValidDefender$ Creature | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\n"
             "T:Mode$ Blocks | ValidCard$ Card.Self | ValidBlocked$ Creature | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bellman", "Name:Test Bellman\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                "T:Mode$ Blocks | ValidCard$ Creature.OppCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"hider", "Name:Test Hider\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
              "T:Mode$ Blocks | ValidCard$ Card.Self | IsPresent$ Dinosaur.YouCtrl | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Banner", "Test Tally", "Test Snarler", "Test Biter", "Test Sentinel", "Test Rusher",
                             "Test Defender Rusher", "Test Wall", "Test Bellman", "Test Hider"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CombatTriggersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to, int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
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

    /// G1a: how many triggers @p player's offers stand for (identical ones from one event share a token).
    static int memberCount(Server_Player *player)
    {
        int members = 0;
        for (const Server_Card *offer : offers(player)) {
            members += offer->getOfferCount();
        }
        return members;
    }

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmBlockers(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Puts @p name on player 0's battlefield and declares it against @p defender.
    Server_Card *attacker(const QString &name, int defender = 1, int defenderCard = -1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        EXPECT_EQ(declare(players[0], card, defender, defenderCard), Response::RespOk);
        return card;
    }
};

TEST_F(CombatTriggersTest, AttackersDeclaredOffersOncePerWatcherForYourOwnAttack)
{
    startGame();
    place(players[0], "Test Banner", ZoneNames::TABLE);
    place(players[1], "Test Banner", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Bear");
    attacker("Test Bear");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "two attackers, one declaration";
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "AttackingPlayer$ You is the watcher's own attack";
    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

// CR 508.3a: the trigger is judged on the declaration, not the face: a face-down attacker still offers.
TEST_F(CombatTriggersTest, AFaceDownAttackerStillOffersAttackTriggers)
{
    startGame();
    place(players[0], "Test Banner", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setFaceDown(true);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the declaration is judged, not the face";
}

TEST_F(CombatTriggersTest, AttackersDeclaredWithAnAmountConditionStaysManual)
{
    startGame();
    place(players[0], "Test Tally", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Bear");
    attacker("Test Bear");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(CombatTriggersTest, BecomesBlockedOffersOnceHoweverManyBlock)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *snarler = attacker("Test Snarler");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    Server_Card *first = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(block(players[1], first, snarler), Response::RespOk);
    ASSERT_EQ(block(players[1], second, snarler), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "declaring alone offers nothing; the confirm does";
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getOfferedTriggerSource(), snarler);
}

TEST_F(CombatTriggersTest, BlockedByCreatureOffersPerBlocker)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *biter = attacker("Test Biter");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], place(players[1], "Test Bear", ZoneNames::TABLE), biter), Response::RespOk);
    ASSERT_EQ(block(players[1], place(players[1], "Test Bear", ZoneNames::TABLE), biter), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 2);
}

TEST_F(CombatTriggersTest, BlockerWatchesItsOwnBlockOnly)
{
    startGame();
    Server_Card *sentinel = place(players[1], "Test Sentinel", ZoneNames::TABLE);
    Server_Card *bearBlocker = place(players[1], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *first = attacker("Test Bear");
    Server_Card *second = attacker("Test Bear");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], bearBlocker, first), Response::RespOk);
    ASSERT_EQ(block(players[1], sentinel, second), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[1]);
    ASSERT_EQ(mine.size(), 1) << "only the sentinel's own block";
    EXPECT_EQ(mine[0]->getOfferedTriggerSource(), sentinel);
}

TEST_F(CombatTriggersTest, UnblockedOffersOnlyForAttackersLeftUnblocked)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *blockedRusher = attacker("Test Rusher");
    attacker("Test Rusher");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], place(players[1], "Test Bear", ZoneNames::TABLE), blockedRusher), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_NE(mine[0]->getOfferedTriggerSource(), blockedRusher);
}

TEST_F(CombatTriggersTest, UnconfirmingBlockersWithdrawsAndReconfirmingOffersAgain)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Rusher");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(confirmBlockers(players[1], true), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(CombatTriggersTest, UnknownParametersStayManual)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Defender Rusher");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "ValidDefender$ Creature names no defender the server reads";
}

TEST_F(CombatTriggersTest, BlocksOffersToTheBlockerOnConfirm)
{
    startGame();
    Server_Card *wall = place(players[1], "Test Wall", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attacker("Test Bear");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], wall, bear), Response::RespOk);
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "declaring alone offers nothing; the confirm does";
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[1]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getOfferedTriggerSource(), wall);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(CombatTriggersTest, BlocksWatcherSeesOnlyOpposingBlockers)
{
    startGame();
    place(players[0], "Test Bellman", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attacker("Test Bear");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], place(players[1], "Test Bear", ZoneNames::TABLE), bear), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(CombatTriggersTest, BlocksWithAnUnjudgedParameterStaysManual)
{
    startGame();
    Server_Card *hider = place(players[1], "Test Hider", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attacker("Test Bear");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], hider, bear), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "IsPresent$ is not judged";
}

TEST_F(CombatTriggersTest, BlocksAutomationOffOffersNothing)
{
    startGame(false);
    Server_Card *wall = place(players[1], "Test Wall", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    declare(players[0], bear, 1); // may be refused with automation off
    confirm(players[0]);
    game->setActivePhase(kDeclareBlockers);
    block(players[1], wall, bear);
    confirmBlockers(players[1]);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(CombatTriggersTest, AutomationOffOffersNothing)
{
    startGame(false);
    place(players[0], "Test Banner", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *rusher = place(players[0], "Test Rusher", ZoneNames::TABLE);
    declare(players[0], rusher, 1);
    confirm(players[0]);
    game->setActivePhase(kDeclareBlockers);
    confirmBlockers(players[1]);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
