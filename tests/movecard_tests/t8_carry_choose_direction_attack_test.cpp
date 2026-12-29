/** @file t8_carry_choose_direction_attack_test.cpp
 *  @brief "Each player may attack only the nearest opponent in the chosen direction": a permanent that chooses left or
 *         right as it enters (ETBReplacement ChooseDirection, Pramikon) and a CantAttack static reading that choice.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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
    {"walker", "Name:Test Walker\nManaCost:2 W\nTypes:Legendary Planeswalker Test\nLoyalty:3\n"},
    {"siege", "Name:Test Siege\nManaCost:2 R\nTypes:Battle Siege\nDefense:4\n"},
    {"wall", "Name:Test Wall\nManaCost:2 W\nTypes:Legendary Creature Wall\nPT:1/5\n"
             "K:ETBReplacement:Other:ChooseDirection\n"
             "SVar:ChooseDirection:DB$ ChooseDirection | SpellDescription$ As CARDNAME enters, choose left or right.\n"
             "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Wall", "main");
    deck.addCard("Test Walker", "main");
    deck.addCard("Test Siege", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}

class DirectionAttackTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *table = zone(player, to);
        for (Server_CardZone *from : {hand, deck}) {
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = table->getCards();
                CardToMove move;
                move.set_card_id(from == deck ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, from, {&move}, table, 0, 0), Response::RespOk);
                for (Server_Card *moved : table->getCards()) {
                    if (!before.contains(moved)) {
                        moved->setPT(name == QLatin1String("Test Wall") ? "1/5" : "2/2");
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode answer(int player, const QString &key)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespInternalError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options.at(i).key == key) {
                cmd.add_option(i);
            }
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[player]->cmdPromptResponse(cmd, rc, ges);
    }

    static CombatAttack attack(const Server_Card *attacker, int attackerPlayer, int defender)
    {
        CombatAttack result;
        result.attackerPlayerId = attackerPlayer;
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defender;
        return result;
    }

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks)
    {
        return combatRestrictionIssues(game, server.library, attacks, false);
    }

    /// Enters the wall under player 2 and chooses @p direction for it.
    void enterWall(const QString &direction)
    {
        Server_Card *wall = put(players[2], "Test Wall", ZoneNames::STACK); // cast: it enters on resolving
        ASSERT_NE(wall, nullptr);
        Command_ResolveCard resolve;
        resolve.set_card_id(wall->getId());
        ResponseContainer rc(0);
        GameEventStorage resolveGes;
        ASSERT_EQ(players[2]->cmdResolveCard(resolve, rc, resolveGes), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the enters-choice question was not asked";
        ASSERT_EQ(answer(2, direction), Response::RespOk);
        ASSERT_EQ(wall->getChosenParity(), direction);
    }
};

TEST(ChooseDirectionAttack, EnterChoiceAndStaticAreReadable)
{
    EXPECT_EQ(faceReasons(QString::fromUtf8(kScripts[1][1])), QStringList{});
}

TEST_F(DirectionAttackTest, LeftLetsEachPlayerAttackOnlyTheNextSeat)
{
    startGame();
    enterWall("Left");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[1], "Test Bear");
    Server_Card *c = put(players[2], "Test Bear");
    EXPECT_TRUE(issues({attack(a, 0, 1), attack(b, 1, 2), attack(c, 2, 0)}).isEmpty());
    const auto bad = issues({attack(a, 0, 2), attack(b, 1, 0)});
    ASSERT_EQ(bad.size(), 2);
    EXPECT_TRUE(bad[0].reason.contains("can't attack because of Test Wall")) << bad[0].reason.toStdString();
}

TEST_F(DirectionAttackTest, RightGoesTheOtherWay)
{
    startGame();
    enterWall("Right");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[1], "Test Bear");
    EXPECT_TRUE(issues({attack(a, 0, 2), attack(b, 1, 0)}).isEmpty());
    EXPECT_EQ(issues({attack(a, 0, 1)}).size(), 1);
}

TEST_F(DirectionAttackTest, BattleIsNeverBarredButPlaneswalkerIsJudgedByController)
{
    startGame();
    enterWall("Left"); // player 0 may attack only player 1
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *siege = put(players[2], "Test Siege");
    Server_Card *walker2 = put(players[2], "Test Walker");
    Server_Card *walker1 = put(players[1], "Test Walker");
    ASSERT_NE(siege, nullptr);
    ASSERT_NE(walker2, nullptr);
    ASSERT_NE(walker1, nullptr);
    CombatAttack onBattle = attack(a, 0, 2);
    onBattle.defenderCardId = siege->getId();
    EXPECT_TRUE(issues({onBattle}).isEmpty());
    CombatAttack farWalker = attack(a, 0, 2);
    farWalker.defenderCardId = walker2->getId();
    EXPECT_EQ(issues({farWalker}).size(), 1);
    CombatAttack nearWalker = attack(a, 0, 1);
    nearWalker.defenderCardId = walker1->getId();
    EXPECT_TRUE(issues({nearWalker}).isEmpty());
}

TEST_F(DirectionAttackTest, ConcededSeatIsSkipped)
{
    startGame();
    enterWall("Left");
    Server_Card *a = put(players[0], "Test Bear");
    players[1]->setConceded(true);
    EXPECT_TRUE(issues({attack(a, 0, 2)}).isEmpty());
}

} // namespace
