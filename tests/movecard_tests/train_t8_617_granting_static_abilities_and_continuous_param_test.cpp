/** @file train_t8_617_granting_static_abilities_and_continuous_param_test.cpp
 *  @brief t8-617: a TargetOnly link's staticAbilities$ gives its targets a combat static
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"goad", "Name:Test Goad\nManaCost:1 R\nTypes:Instant\n"
             "A:SP$ TargetOnly | ValidTgts$ Creature | staticAbilities$ StMust\n"
             "SVar:StMust:Mode$ MustAttack | ValidCreature$ Card.Self\n"},
    {"keywordgoad", "Name:Test Keyword Goad\nManaCost:1 R\nTypes:Instant\n"
                    "A:SP$ TargetOnly | ValidTgts$ Creature | staticAbilities$ StFly\n"
                    "SVar:StFly:Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying\n"},
    {"armor", "Name:Test Armor\nManaCost:1\nTypes:Instant\n"
              "A:SP$ Animate | ValidTgts$ Creature | Power$ 0 | Toughness$ 0 | staticAbilities$ StBuff\n"
              "SVar:StBuff:Mode$ Continuous | AffectedDefined$ Self | AddPower$ X | AddToughness$ X\n"
              "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"ironarmor", "Name:Test Iron Armor\nManaCost:1\nTypes:Artifact Equipment\n"
                  "A:AB$ Animate | Cost$ 0 | Defined$ Self.nonCreature | Power$ 0 | Toughness$ 0 | "
                  "Types$ Creature,Artifact,Construct | Duration$ Permanent | staticAbilities$ StBuff\n"
                  "SVar:StBuff:Mode$ Continuous | AffectedDefined$ Self | AddPower$ X | AddToughness$ X\n"
                  "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"dressdown", "Name:Test Dress Down\nManaCost:1\nTypes:Instant\n"
                  "A:SP$ Animate | ValidTgts$ Creature | RemoveAllAbilities$ True\n"},
    {"badarmor", "Name:Test Bad Armor\nManaCost:1\nTypes:Instant\n"
                 "A:SP$ Animate | ValidTgts$ Creature | Power$ 0 | Toughness$ 0 | staticAbilities$ StBuff\n"
                 "SVar:StBuff:Mode$ Continuous | AffectedDefined$ Self | AddPower$ X | AddToughness$ 1 | "
                 "CharacteristicDefining$ True\n"
                 "SVar:X:Count$Valid Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
        for (const char *name : {"Test Goad", "Test Keyword Goad", "Test Armor", "Test Dress Down"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8617Test : public ::testing::Test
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
                            if (qstrcmp(to, ZoneNames::TABLE) == 0) {
                                moved->setSummoningSick(false);
                            }
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
    static Response::ResponseCode arrow(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell from P0 on @p target and resolves it.
    Response::ResponseCode cast(const QString &spell, Server_Card *target)
    {
        Server_Card *card = put(players[0], spell, ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], card, target), Response::RespOk);
        GameEventStorage ges;
        const auto response = resolve(players[0], card, ges);
        EXPECT_EQ(response, Response::RespOk) << noticeText(ges).toStdString();
        return response;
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

    int bears(Server_Player *player, const char *zoneName)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == "Test Bear" ? 1 : 0;
        }
        return n;
    }
};

TEST_F(T8617Test, TargetOnlyStaticAbilitiesAreSupportedForACombatMode)
{
    const auto lookup = server.library.find("Test Goad");
    ASSERT_TRUE(lookup);
    const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[0]);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported);
    const auto other = server.library.find("Test Keyword Goad");
    ASSERT_TRUE(other);
    const rules::FaceSupport refused = rules::checkSupport(other.script->faces[0]);
    ASSERT_EQ(refused.abilities.size(), 1);
    EXPECT_FALSE(refused.abilities[0].supported) << "a keyword static has no reader on a target-only grant";
}

TEST_F(T8617Test, TargetOnlyMustAttackIsEnforcedAndUndone)
{
    startGame();
    Server_Card *home = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    EXPECT_TRUE(issues({attack(other, 0, 1)}).isEmpty()) << "nothing forces home yet";
    cast("Test Goad", home);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_FALSE(game->getEotBuffs()[0].addStatics.isEmpty());
    const auto result = issues({attack(other, 0, 1)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, home->getId());
    EXPECT_TRUE(issues({attack(other, 0, 1), attack(home, 0, 1)}).isEmpty());
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(issues({attack(other, 0, 1)}).isEmpty());
}

TEST_F(T8617Test, AnimateAddPowerCountIsSupportedButNotAsACharacteristicDefiningLine)
{
    const auto armor = server.library.find("Test Armor");
    ASSERT_TRUE(armor);
    const rules::FaceSupport ok = rules::checkSupport(armor.script->faces[0]);
    ASSERT_EQ(ok.abilities.size(), 1);
    EXPECT_TRUE(ok.abilities[0].supported);
    const auto bad = server.library.find("Test Bad Armor");
    ASSERT_TRUE(bad);
    const rules::FaceSupport refused = rules::checkSupport(bad.script->faces[0]);
    ASSERT_EQ(refused.abilities.size(), 1);
    EXPECT_FALSE(refused.abilities[0].supported);
}

TEST_F(T8617Test, AnimateAddPowerCountFollowsTheBoardAndUndoTakesItBack)
{
    startGame();
    Server_Card *home = put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    cast("Test Armor", home);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_EQ(home->getPT(), QString("2/2")); // base 0/0 plus one per creature you control
    put(players[0], "Test Bear");
    game->recomputeStatics(ges);
    EXPECT_EQ(home->getPT(), QString("3/3"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    game->recomputeStatics(undoGes);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(home->getPT(), QString("2/2"));
}

TEST_F(T8617Test, IronManArmorAnimateOfItselfIsSupported)
{
    const auto armor = server.library.find("Test Iron Armor");
    ASSERT_TRUE(armor);
    const rules::FaceSupport support = rules::checkSupport(armor.script->faces[0]);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported);
}

TEST_F(T8617Test, AnimateAddPowerCountIsLostToALaterRemoveAllAbilities)
{
    startGame();
    Server_Card *home = put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    cast("Test Armor", home);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_EQ(home->getPT(), QString("2/2"));
    cast("Test Dress Down", home);
    put(players[0], "Test Bear");
    game->recomputeStatics(ges);
    EXPECT_EQ(home->getPT(), QString("0/0")) << "the granted +X/+X is an ability a later removal takes away";
}

} // namespace
