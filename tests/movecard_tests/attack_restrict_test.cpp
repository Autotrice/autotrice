/** @file attack_restrict_test.cpp
 *  @brief Tests for `Mode$ AttackRestrict`: attackers past MaxAttackers are reported. Scripts are made-up cards in
 * Forge syntax.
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
#include <libcockatrice/rules/attack_restrict.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"crawl", "Name:Test Crawl\nManaCost:3\nTypes:Artifact\n"
              "S:Mode$ AttackRestrict | MaxAttackers$ 2 | ValidDefender$ You | Description$ x\n"},
    {"arbiter", "Name:Test Arbiter\nManaCost:4\nTypes:Artifact\nS:Mode$ AttackRestrict | MaxAttackers$ 1\n"},
    {"gated", "Name:Test Gated\nManaCost:4\nTypes:Artifact\n"
              "S:Mode$ AttackRestrict | IsPresent$ Card.Self+tapped | MaxAttackers$ 1 | ValidDefender$ You\n"},
    {"walker", "Name:Test Walker\nManaCost:3\nTypes:Planeswalker\nLoyalty:3\n"},
    {"bastion", "Name:Test Bastion\nManaCost:2\nTypes:Planeswalker\nLoyalty:4\n"
                "S:Mode$ AttackRestrict | MaxAttackers$ 1 | ValidDefender$ Card.Self\n"},
    // R6a: a static another permanent grants: the cap is read as the receiver's own.
    {"donor", "Name:Test Donor\nManaCost:2 W\nTypes:Artifact\n"
              "S:Mode$ Continuous | Affected$ Planeswalker.YouCtrl | AddStaticAbility$ GrantedCap\n"
              "SVar:GrantedCap:Mode$ AttackRestrict | MaxAttackers$ 1 | ValidDefender$ Card.Self\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Crawl", "Test Arbiter", "Test Gated", "Test Walker", "Test Bastion", "Test Donor"}) {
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
                               QList<QPair<int, const Server_Card *>> blockers = {},
                               int defenderCardId = -1)
    {
        CombatAttack result;
        result.attackerPlayerId = attackerPlayer;
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defender;
        result.defenderCardId = defenderCardId;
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

TEST_F(RestrictionTest, ControllerCapCountsOnlyAttacksOnTheController)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *c = put(players[0], "Test Bear");
    put(players[1], "Test Crawl");
    EXPECT_TRUE(issues({attack(a, 0, 1), attack(b, 0, 1)}).isEmpty());
    const auto result = issues({attack(a, 0, 1), attack(b, 0, 1), attack(c, 0, 1)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, c->getId());
    EXPECT_TRUE(result[0].reason.contains("Test Crawl"));
    // Attacking someone else is unaffected.
    EXPECT_TRUE(issues({attack(a, 0, 2), attack(b, 0, 2), attack(c, 0, 2)}).isEmpty());
}

TEST_F(RestrictionTest, GlobalCapCountsEveryAttacker)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    put(players[2], "Test Arbiter");
    const auto result = issues({attack(a, 0, 1), attack(b, 0, 2)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, b->getId());
}

TEST_F(RestrictionTest, ConditionalAttackRestrictIsJudgedAtDeclareTime)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *gated = put(players[1], "Test Gated");
    EXPECT_TRUE(issues({attack(a, 0, 1), attack(b, 0, 1)}).isEmpty()); // untapped: the gate does not hold
    gated->setTapped(true);
    EXPECT_FALSE(issues({attack(a, 0, 1), attack(b, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, AutomationOffReportsNothing)
{
    startGame(false);
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    put(players[2], "Test Arbiter");
    EXPECT_TRUE(issues({attack(a, 0, 1), attack(b, 0, 2)}).isEmpty());
}

TEST(AttackRestrictParseTest, ParsesAndChecksSupportReasons)
{
    auto parseOne = [](const QString &scriptText) {
        const auto script = rules::CardScript::parse(QStringLiteral("Name:Test Unit\nTypes:Artifact\n") + scriptText);
        const auto &face = script.faces.first();
        return std::make_pair(rules::AttackRestrict::parse(face.statics.first()), rules::checkSupport(face));
    };

    const auto [anyCap, anySupport] = parseOne(QStringLiteral("S:Mode$ AttackRestrict | MaxAttackers$ 0\n"));
    EXPECT_TRUE(anyCap.isSupported());
    EXPECT_EQ(anyCap.max, 0);
    EXPECT_EQ(anyCap.defender, rules::AttackRestrict::AnyDefender);
    EXPECT_FALSE(anySupport.vetoed);

    const auto [selfCap, selfSupport] = parseOne(QStringLiteral(
        "S:Mode$ AttackRestrict | MaxAttackers$ 1 | ValidDefender$ Card.Self | EffectZone$ Battlefield\n"));
    EXPECT_TRUE(selfCap.isSupported());
    EXPECT_EQ(selfCap.defender, rules::AttackRestrict::SourcePermanent);
    EXPECT_FALSE(selfSupport.vetoed);

    const auto [badZone, badZoneSupport] =
        parseOne(QStringLiteral("S:Mode$ AttackRestrict | MaxAttackers$ 1 | EffectZone$ Graveyard\n"));
    EXPECT_FALSE(badZone.isSupported());
    EXPECT_TRUE(badZone.reasons.contains(QStringLiteral("zone:Graveyard")));
    EXPECT_TRUE(badZoneSupport.vetoed);

    const auto [badDef, badDefSupport] =
        parseOne(QStringLiteral("S:Mode$ AttackRestrict | MaxAttackers$ 1 | ValidDefender$ Card.Other\n"));
    EXPECT_FALSE(badDef.isSupported());
    EXPECT_TRUE(badDef.reasons.contains(QStringLiteral("ValidDefender:Card.Other")));
    EXPECT_TRUE(badDefSupport.vetoed);

    const auto [gatedParam, gatedParamSupport] =
        parseOne(QStringLiteral("S:Mode$ AttackRestrict | IsPresent$ Card.Self | MaxAttackers$ 1\n"));
    EXPECT_TRUE(gatedParam.isSupported());
    EXPECT_TRUE(gatedParam.condition.conditional);
    EXPECT_FALSE(gatedParamSupport.vetoed);

    const auto [badParam, badParamSupport] =
        parseOne(QStringLiteral("S:Mode$ AttackRestrict | MaxAttackers$ 1 | Bogus$ True\n"));
    EXPECT_FALSE(badParam.isSupported());
    EXPECT_TRUE(badParam.reasons.contains(QStringLiteral("param:AttackRestrict.Bogus")));
    EXPECT_TRUE(badParamSupport.vetoed);
}

TEST_F(RestrictionTest, PhasedOutAndFaceDownSourcesDoNotRestrictAttacks)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *arbiter = put(players[2], "Test Arbiter");
    arbiter->setAttribute(AttrPhasedOut, "1");
    EXPECT_TRUE(issues({attack(a, 0, 1), attack(b, 0, 2)}).isEmpty());

    arbiter->setAttribute(AttrPhasedOut, "");
    arbiter->setFaceDown(true);
    EXPECT_TRUE(issues({attack(a, 0, 1), attack(b, 0, 2)}).isEmpty());
}

TEST_F(RestrictionTest, ValidDefenderCardSelfCapsOnlyAttacksOnSourcePermanent)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *bastion = put(players[1], "Test Bastion");
    Server_Card *walker = put(players[1], "Test Walker");

    EXPECT_TRUE(issues({attack(a, 0, 1, {}, bastion->getId())}).isEmpty());
    const auto result = issues({attack(a, 0, 1, {}, bastion->getId()), attack(b, 0, 1, {}, bastion->getId())});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, b->getId());
    EXPECT_TRUE(result[0].reason.contains("Test Bastion"));

    // Attacking its controller or another planeswalker is unaffected.
    EXPECT_TRUE(issues({attack(a, 0, 1, {}, -1), attack(b, 0, 1, {}, walker->getId())}).isEmpty());
}

TEST_F(RestrictionTest, AGrantedAttackRestrictCapsAttacksOnItsReceiver)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    put(players[1], "Test Donor");
    Server_Card *walker = put(players[1], "Test Walker");
    EXPECT_TRUE(issues({attack(a, 0, 1, {}, walker->getId())}).isEmpty());
    const auto result = issues({attack(a, 0, 1, {}, walker->getId()), attack(b, 0, 1, {}, walker->getId())});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, b->getId());
}

TEST_F(RestrictionTest, ValidDefenderYouIgnoresPlaneswalkerAttacks)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *c = put(players[0], "Test Bear");
    put(players[1], "Test Crawl");
    Server_Card *walker = put(players[1], "Test Walker");

    // Two attackers at the player plus one at their planeswalker stay within MaxAttackers$ 2 on You.
    EXPECT_TRUE(issues({attack(a, 0, 1), attack(b, 0, 1), attack(c, 0, 1, {}, walker->getId())}).isEmpty());
}
