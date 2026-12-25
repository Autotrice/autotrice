/** @file train_t8_718_combat_statics_test.cpp
 *  @brief t8-718: the combat statics CanAttackIfHaste, BlockTapped, CanBlockIfReach, PlayerMustAttack and
 *         CanAttackDefender's ValidAttacked$ are read (made-up scripts only); a form the server can't judge stays
 *         refused.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/combat_restriction.h>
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
    {"trove", "Name:Test Trove\nManaCost:2 B\nTypes:Enchantment\nS:Mode$ PlayerMustAttack | ValidPlayer$ Opponent | "
              "MustAttack$ You,Planeswalker.YouCtrl\n"},
    {"siege", "Name:Test Siege\nManaCost:2 R\nTypes:Battle Siege\nDefense:4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Trove", "Test Siege"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CombatStaticsTest : public ::testing::Test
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

using namespace rules;

FaceSupport supportOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *staticLine)
{
    const FaceSupport s = supportOf(staticLine);
    return !s.vetoed;
}

CombatRestriction parsed(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return CombatRestriction::parse(CardScript::parse(text).faces[0].statics.value(0));
}
} // namespace

TEST(T8CombatStatics, HasteAttackIsReadWithItsCardAndTargetFilters)
{
    EXPECT_TRUE(supported("S:Mode$ CanAttackIfHaste | ValidCard$ Card.Self+!ThisTurnEntered"));
    EXPECT_TRUE(supported("S:Mode$ CanAttackIfHaste | ValidCard$ Creature.EnchantedBy"));
    EXPECT_TRUE(supported("S:Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl"));
    EXPECT_EQ(parsed("S:Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl").kind,
              CombatRestriction::HasteAttack);
    EXPECT_TRUE(parsed("S:Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl").hasteOpponentsOnly);
    // A target filter the server can't judge stays refused.
    EXPECT_FALSE(supported("S:Mode$ CanAttackIfHaste | ValidTarget$ Player.Other"));
}

TEST(T8CombatStatics, BlockTappedAndReachBlockAreRead)
{
    EXPECT_TRUE(supported("S:Mode$ BlockTapped | ValidCard$ Creature.tapped+YouCtrl"));
    EXPECT_EQ(parsed("S:Mode$ BlockTapped | ValidCard$ Creature.tapped+YouCtrl").kind, CombatRestriction::BlockTapped);
    EXPECT_TRUE(supported("S:Mode$ CanBlockIfReach | ValidAttacker$ Dragon | ValidBlocker$ Card.Self"));
    EXPECT_EQ(parsed("S:Mode$ CanBlockIfReach | ValidAttacker$ Dragon | ValidBlocker$ Card.Self").kind,
              CombatRestriction::ReachBlock);
}

TEST(T8CombatStatics, PlayerMustAttackIsReadForOpponentsOnly)
{
    EXPECT_TRUE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent"));
    EXPECT_TRUE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent | MustAttack$ You,Planeswalker.YouCtrl"));
    EXPECT_EQ(parsed("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent").kind, CombatRestriction::PlayerMustAttack);
    EXPECT_FALSE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ You"));
    EXPECT_FALSE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent | MustAttack$ Player.Other"));
}

TEST(T8CombatStatics, CanAttackDefenderReadsAttackedYouTheirLastTurn)
{
    const char *line =
        "S:Mode$ CanAttackDefender | ValidCard$ Card.Self | ValidAttacked$ Player.attackedYouTheirLastTurn";
    EXPECT_TRUE(supported(line));
    EXPECT_TRUE(parsed(line).defenderAttackedYouLastTurn);
    EXPECT_FALSE(supported("S:Mode$ CanAttackDefender | ValidCard$ Card.Self | ValidAttacked$ Player.Other"));
}

TEST_F(CombatStaticsTest, PlayerMustAttackWantsAnAttackerOnTheControllerEvenAfterAttackingSomeoneElse)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Trove");
    game->setActivePhase(5); // declare attackers
    // Declared (so tapped) against the third player: the controller was not attacked, so the creature is reported.
    bear->setTapped(true);
    const auto result = issues({attack(bear, 0, 2)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
    EXPECT_TRUE(result[0].reason.contains("must attack if able"));
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

TEST_F(CombatStaticsTest, PlayerMustAttackIsReportedWithNoAttackersInTheDeclareStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setSummoningSick(false);
    put(players[1], "Test Trove");
    game->setActivePhase(5);
    const auto result = issues({});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
}

TEST_F(CombatStaticsTest, PlayerMustAttackSkipsADetainedCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setSummoningSick(false);
    put(players[1], "Test Trove");
    game->setActivePhase(5);
    ASSERT_EQ(issues({}).size(), 1);
    EndOfTurnBuff detain;
    detain.targetPlayerId = 0;
    detain.targetCardId = bear->getId();
    detain.detainedBy = 1;
    game->addEotBuffs({detain});
    EXPECT_TRUE(issues({}).isEmpty());
}

TEST_F(CombatStaticsTest, PlayerMustAttackDoesNotCountAnAttackOnTheControllersBattle)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Trove");
    Server_Card *siege = put(players[1], "Test Siege");
    game->setActivePhase(5);
    bear->setTapped(true);
    CombatAttack onBattle = attack(bear, 0, 1);
    onBattle.defenderCardId = siege->getId();
    const auto result = issues({onBattle});
    ASSERT_EQ(result.size(), 1);
    EXPECT_TRUE(result[0].reason.contains("must attack if able"));
}
