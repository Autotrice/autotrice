/** @file train_t8_579_printed_combat_sentences_that_the_hidden_keywo_test.cpp
 *  @brief t8-579: the printed combat sentences the hidden-keyword reader knows (must be blocked, all able creatures
 *         block, can't attack or block, can only attack alone) and Decayed, written as statics / an Attacks trigger by
 *         CardScript::parse. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/untap_other_static.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"brute", "Name:Test Brute\nManaCost:1 G\nTypes:Creature Brute\nPT:2/2\nK:CARDNAME must be blocked if able.\n"},
    {"taunter",
     "Name:Test Taunter\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\nK:All creatures able to block CARDNAME do so.\n"},
    {"grakk", "Name:Test Grakk\nManaCost:1 G\nTypes:Creature Pacifist\nPT:2/2\nK:CARDNAME can't attack or block.\n"},
    {"loner", "Name:Test Loner\nManaCost:1 G\nTypes:Creature Loner\nPT:2/2\nK:CARDNAME can only attack alone.\n"},
    {"zombie", "Name:Test Zombie\nManaCost:no cost\nTypes:Creature Zombie\nPT:2/2\nK:Decayed\n"},
    {"zombie2", "Name:Test Double Zombie\nManaCost:no cost\nTypes:Creature Zombie\nPT:2/2\nK:Decayed\nK:Decayed\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Bear", "Test Brute", "Test Taunter", "Test Grakk",
                             "Test Grakk", "Test Loner", "Test Zombie", "Test Double Zombie"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RestrictionTest : public ::testing::Test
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

    void startGame(bool automate = true, bool commanderRules = false)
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
                            // A permanent a test puts onto the battlefield counts as having been there since the
                            // turn began (CR 302.6); the summoning-sickness issue has its own test.
                            moved->setSummoningSick(false);
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static CombatAttack attack(const Server_Card *attacker,
                               int attackerPlayer,
                               int defender,
                               QList<QPair<int, const Server_Card *>> blockers = {})
    {
        CombatAttack result;
        result.attackerPlayerId = attackerPlayer;
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defender;
        for (const auto &[player, card] : blockers) {
            result.blockers.append({player, card->getId()});
        }
        return result;
    }

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks, bool blockersDeclared = false)
    {
        return combatRestrictionIssues(game, server.library, attacks, blockersDeclared);
    }
};

} // namespace

namespace
{
bool anyIssueContains(const QList<CombatIssue> &list, const QString &text)
{
    for (const CombatIssue &issue : list) {
        if (issue.reason.contains(text)) {
            return true;
        }
    }
    return false;
}

rules::CardFace faceNamed(const rules::CardScriptLibrary &library, const char *name)
{
    const auto found = library.find(QString::fromLatin1(name));
    return found && !found.script->faces.isEmpty() ? found.script->faces.first() : rules::CardFace();
}
} // namespace

TEST_F(RestrictionTest, MustBeBlockedAdvisesWhenAnAbleBlockerLeavesItUnblocked)
{
    startGame();
    Server_Card *brute = put(players[0], "Test Brute");
    Server_Card *blocker = put(players[1], "Test Bear");
    const auto unblocked = issues({attack(brute, 0, 1)}, true);
    EXPECT_TRUE(anyIssueContains(unblocked, "must be blocked")) << unblocked.size();
    EXPECT_TRUE(issues({attack(brute, 0, 1, {{1, blocker}})}, true).isEmpty());
}

TEST_F(RestrictionTest, AllAbleCreaturesMustBlockTheTaunter)
{
    startGame();
    Server_Card *taunter = put(players[0], "Test Taunter");
    Server_Card *first = put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    const auto partial = issues({attack(taunter, 0, 1, {{1, first}})}, true);
    EXPECT_FALSE(partial.isEmpty());
}

TEST_F(RestrictionTest, CantAttackOrBlockIsFlaggedOnBothSides)
{
    startGame();
    Server_Card *grakk = put(players[0], "Test Grakk");
    Server_Card *theirs = put(players[1], "Test Bear");
    const auto attacking = issues({attack(grakk, 0, 1)});
    ASSERT_EQ(attacking.size(), 1);
    EXPECT_EQ(attacking[0].cardId, grakk->getId());
    EXPECT_TRUE(attacking[0].reason.contains("can't attack"));
    Server_Card *mineBlocker = put(players[0], "Test Grakk");
    const auto blocking = issues({attack(theirs, 1, 0, {{0, mineBlocker}})});
    ASSERT_EQ(blocking.size(), 1);
    EXPECT_TRUE(blocking[0].reason.contains("can't block"));
}

TEST_F(RestrictionTest, CanOnlyAttackAloneIsFlaggedWithAnotherAttacker)
{
    startGame();
    Server_Card *loner = put(players[0], "Test Loner");
    Server_Card *bear = put(players[0], "Test Bear");
    EXPECT_TRUE(issues({attack(loner, 0, 1)}).isEmpty());
    const auto together = issues({attack(loner, 0, 1), attack(bear, 0, 1)});
    EXPECT_TRUE(anyIssueContains(together, "attack alone"));
}

TEST_F(RestrictionTest, DecayedCreatureCantBlock)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *zombie = put(players[0], "Test Zombie");
    const auto blocking = issues({attack(theirs, 1, 0, {{0, zombie}})});
    ASSERT_EQ(blocking.size(), 1);
    EXPECT_EQ(blocking[0].cardId, zombie->getId());
    EXPECT_TRUE(blocking[0].reason.contains("can't block"));
    EXPECT_TRUE(issues({attack(zombie, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, DecayedExpandsIntoAnAttackTriggerWithADelayedSacrificePerInstance)
{
    startGame();
    const rules::CardFace single = faceNamed(server.library, "Test Zombie");
    ASSERT_TRUE(single.triggers.size() == 1)
        << "triggers=" << single.triggers.size() << " statics=" << single.statics.size()
        << " kw=" << single.keywords.size();
    EXPECT_EQ(single.triggers[0].api, QStringLiteral("Attacks"));
    const QString trig = single.triggers[0].param("Execute");
    ASSERT_TRUE(single.svars.contains(trig));
    EXPECT_TRUE(single.svars.value(trig).contains("DB$ DelayedTrigger"));
    EXPECT_TRUE(single.svars.value(trig).contains("Phase$ EndCombat"));
    EXPECT_TRUE(single.svars.contains("DecayedSac0"));
    EXPECT_EQ(single.statics.size(), 1);

    const rules::CardFace twice = faceNamed(server.library, "Test Double Zombie");
    EXPECT_EQ(twice.triggers.size(), 2);
    EXPECT_TRUE(twice.svars.contains("DecayedSac1"));
    EXPECT_NE(twice.triggers[0].param("Execute"), twice.triggers[1].param("Execute"));
}

namespace
{
Response::ResponseCode resolveCard(Server_Player *player, Server_Card *card)
{
    Command_ResolveCard cmd;
    cmd.set_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdResolveCard(cmd, rc, ges);
}
} // namespace

/// The b_2_2_zombie_decayed end-to-end path: attack, the Attacks trigger resolves and schedules the delayed trigger,
/// end of combat offers it, resolving it sacrifices the zombie, and undo brings it back.
TEST_F(RestrictionTest, DecayedAttackerIsSacrificedAtEndOfCombatAndUndoRestoresIt)
{
    startGame();
    game->setActivePhase(5); // declare attackers
    Server_Card *zombie = put(players[0], "Test Zombie");
    ASSERT_NE(zombie, nullptr);
    const int zombieId = zombie->getId();
    ResponseContainer rc(0);
    Command_DeclareAttacker attack;
    attack.set_card_id(zombieId);
    attack.set_defender_player_id(players[1]->getPlayerId());
    attack.set_defender_card_id(-1);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);

    // The Attacks trigger resolves and schedules the delayed sacrifice.
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    ASSERT_EQ(stack->getCards().size(), 1);
    ASSERT_EQ(resolveCard(players[0], stack->getCards().first()), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(zombieId), nullptr);

    game->setActivePhase(6);
    confirm.set_step(Command_ConfirmCombat::BLOCKERS);
    ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    game->setActivePhase(8); // end of combat
    ASSERT_EQ(stack->getCards().size(), 1) << "the delayed sacrifice is offered at end of combat";
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(zombieId), nullptr);
    Server_Card *offered = stack->getCards().first();
    ASSERT_EQ(resolveCard(players[0], offered), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(zombieId), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(zombieId), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}
