/** @file t8_108_must_be_blocked_by_test.cpp
 *  @brief t8-108: `MustBeBlockedBy <valid>` (printed or granted) is enforced in combat: one able matching creature
 *         must block the attacker. Made-up cards.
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
    {"dalek", "Name:Test Dalek\nManaCost:1 B\nTypes:Creature Dalek\nPT:1/1\n"},
    {"hunter", "Name:Test Hunter\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\nK:MustBeBlockedBy Creature.Dalek\n"},
    {"bat", "Name:Test Bat\nManaCost:1\nTypes:Creature Human\nPT:2/2\n"
            "S:Mode$ Continuous | Affected$ Creature.Self | AddKeyword$ MustBeBlockedBy Creature.Dalek\n"},
    {"twin", "Name:Test Twin\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
             "K:MustBeBlockedBy Creature.Dalek\nK:MustBeBlockedBy Creature.Bear\n"},
    {"bait", "Name:Test Bait\nManaCost:1\nTypes:Creature Human\nPT:1/1\n"
             "S:Mode$ Continuous | Affected$ Card.Self | AddHiddenKeyword$ CARDNAME must be blocked if able.\n"},
    {"sweeper", "Name:Test Sweeper\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                "K:MustBeBlockedByAll:Creature.Dalek:All Daleks able to block CARDNAME do so.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Dalek", "Test Dalek", "Test Hunter", "Test Bat",
                             "Test Twin", "Test Bait", "Test Sweeper"}) {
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
} // namespace

TEST_F(RestrictionTest, PrintedMustBeBlockedByNeedsAnAbleDalekToBlock)
{
    startGame();
    Server_Card *hunter = put(players[0], "Test Hunter");
    Server_Card *dalek = put(players[1], "Test Dalek");
    Server_Card *bear = put(players[1], "Test Bear");
    const auto bearOnly = issues({attack(hunter, 0, 1, {{1, bear}})}, true);
    EXPECT_TRUE(anyIssueContains(bearOnly, "must be blocked by")) << bearOnly.size();
    EXPECT_TRUE(issues({attack(hunter, 0, 1, {{1, dalek}})}, true).isEmpty());
    EXPECT_TRUE(issues({attack(hunter, 0, 1, {{1, dalek}, {1, bear}})}, true).isEmpty());
}

TEST_F(RestrictionTest, MustBeBlockedByIsMetWhenNoMatchingCreatureCanBlock)
{
    startGame();
    Server_Card *hunter = put(players[0], "Test Hunter");
    Server_Card *bear = put(players[1], "Test Bear");
    EXPECT_TRUE(issues({attack(hunter, 0, 1, {{1, bear}})}, true).isEmpty());
    Server_Card *dalek = put(players[1], "Test Dalek");
    dalek->setTapped(true);
    EXPECT_TRUE(issues({attack(hunter, 0, 1, {{1, bear}})}, true).isEmpty());
}

TEST_F(RestrictionTest, GrantedMustBeBlockedByIsEnforcedToo)
{
    startGame();
    Server_Card *bat = put(players[0], "Test Bat");
    Server_Card *dalek = put(players[1], "Test Dalek");
    Server_Card *bear = put(players[1], "Test Bear");
    EXPECT_TRUE(anyIssueContains(issues({attack(bat, 0, 1, {{1, bear}})}, true), "must be blocked by"));
    EXPECT_TRUE(issues({attack(bat, 0, 1, {{1, dalek}})}, true).isEmpty());
}

TEST_F(RestrictionTest, MustBeBlockedByAddsNothingBeforeBlockersAreDeclared)
{
    startGame();
    Server_Card *hunter = put(players[0], "Test Hunter");
    put(players[1], "Test Dalek");
    EXPECT_TRUE(issues({attack(hunter, 0, 1)}, false).isEmpty());
}

TEST_F(RestrictionTest, SeparateMustBeBlockedByRequirementsAreEachChecked)
{
    startGame();
    Server_Card *twin = put(players[0], "Test Twin");
    Server_Card *dalek = put(players[1], "Test Dalek");
    Server_Card *bear = put(players[1], "Test Bear");
    EXPECT_TRUE(anyIssueContains(issues({attack(twin, 0, 1, {{1, dalek}})}, true), "must be blocked by"));
    EXPECT_TRUE(anyIssueContains(issues({attack(twin, 0, 1, {{1, bear}})}, true), "must be blocked by"));
    EXPECT_TRUE(issues({attack(twin, 0, 1, {{1, dalek}, {1, bear}})}, true).isEmpty());
}

TEST_F(RestrictionTest, BlockingAMustBeBlockedByAttackerExcusesTheSoleCreatureFromAMustBeBlockedOne)
{
    startGame();
    Server_Card *hunter = put(players[0], "Test Hunter");
    Server_Card *bait = put(players[0], "Test Bait");
    Server_Card *dalek = put(players[1], "Test Dalek");
    EXPECT_TRUE(issues({attack(hunter, 0, 1, {{1, dalek}}), attack(bait, 0, 1)}, true).isEmpty());
}

TEST_F(RestrictionTest, BlockingAMustBeBlockedByAllAttackerExcusesTheCreatureFromAMustBeBlockedByOne)
{
    startGame();
    Server_Card *hunter = put(players[0], "Test Hunter");
    Server_Card *sweeper = put(players[0], "Test Sweeper");
    Server_Card *dalek = put(players[1], "Test Dalek");
    EXPECT_TRUE(issues({attack(hunter, 0, 1), attack(sweeper, 0, 1, {{1, dalek}})}, true).isEmpty());
}

TEST_F(RestrictionTest, BlockingAMustBeBlockedByAttackerExcusesTheCreatureFromAMustBeBlockedByAllOne)
{
    startGame();
    Server_Card *hunter = put(players[0], "Test Hunter");
    Server_Card *sweeper = put(players[0], "Test Sweeper");
    Server_Card *dalek = put(players[1], "Test Dalek");
    EXPECT_TRUE(issues({attack(hunter, 0, 1, {{1, dalek}}), attack(sweeper, 0, 1)}, true).isEmpty());
}
