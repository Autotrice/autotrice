/** @file count_expr_1909_test.cpp
 *  @brief #1909: counts that read this resolve's ChooseCard picks (Spry and Mighty) or a zone an earlier link of the
 *  resolve changes (Roiling Terrain) give the right number or stay manual, never a wrong one. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"giant", "Name:Test Giant\nManaCost:4 G\nTypes:Creature Giant\nPT:5/5\n"},
    {"land", "Name:Test Land\nTypes:Land\n"},
    // Spry and Mighty's script: X is the difference between the two chosen creatures' powers.
    {"spry",
     "Name:Test Spry\nManaCost:4 G\nTypes:Sorcery\n"
     "A:SP$ ChooseCard | Mandatory$ True | Choices$ Creature.YouCtrl | ChoiceZone$ Battlefield | SubAbility$ DBDraw | "
     "Amount$ 2\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X | SubAbility$ DBPump\n"
     "SVar:DBPump:DB$ Pump | Defined$ ChosenCard | NumAtt$ +X | NumDef$ +X | KW$ Trample | ConditionCheckSVar$ Z | "
     "ConditionSVarCompare$ EQ2\n"
     "SVar:X:Count$Valid Creature.ChosenCard$GreatestCardPower/Minus.Y\n"
     "SVar:Y:Count$Valid Creature.ChosenCard$LeastCardPower\n"
     "SVar:Z:ChosenCard$Amount\n"},
    // Roiling Terrain's script: the count is read after the Destroy, so the destroyed land counts.
    {"roiling", "Name:Test Roiling\nManaCost:2 R R\nTypes:Sorcery\n"
                "A:SP$ Destroy | ValidTgts$ Land | SubAbility$ DBDamage\n"
                "SVar:DBDamage:DB$ DealDamage | Defined$ TargetedController | NumDmg$ X\n"
                "SVar:X:TargetedController$LandsInGraveyard\n"},
    // a board count after a Destroy: the destroyed creature is no longer on the battlefield
    {"purge", "Name:Test Purge\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | NumCards$ X\n"
              "SVar:X:Count$Valid Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Giant", "main");
        deck.addCard("Test Land", "main");
    }
    for (const char *name : {"Test Spry", "Test Roiling", "Test Purge"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CountExpr1909Test : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(Server_Player *who, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return who->cmdPromptResponse(cmd, rc, ges);
    }

    Response::ResponseCode answerAmount(Server_Player *who, int amount, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_amount(amount);
        ResponseContainer rc(0);
        return who->cmdPromptResponse(cmd, rc, ges);
    }

    static int handSize(Server_Player *p)
    {
        return zone(p, ZoneNames::HAND)->getCards().size();
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(CountExpr1909Test, SpryAndMightyReadsThisResolvesPicks)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *spell = put(players[0], "Test Spry", ZoneNames::STACK);
    ASSERT_TRUE(bear && giant && spell);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    for (int i = 0; i < 3 && game->getPendingResolve(); ++i) {
        GameEventStorage more;
        ASSERT_EQ(answer(players[0], 0, more), Response::RespOk) << noticeText(more).toStdString();
    }
    // Either the difference (5 - 2 = 3) or nothing at all; never 0 cards drawn as if the picks were empty.
    const QString refused = noticeText(ges);
    if (refused.isEmpty()) {
        EXPECT_EQ(handSize(players[0]), hand + 3);
        // Both chosen creatures get +3/+3 until end of turn.
        const auto buffOf = [&](const Server_Card *card) {
            int power = 0;
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                if (buff.targetCardId == card->getId()) {
                    power += buff.addPower;
                }
            }
            return power;
        };
        EXPECT_EQ(buffOf(bear), 3);
        EXPECT_EQ(buffOf(giant), 3);
    } else {
        EXPECT_EQ(handSize(players[0]), hand) << refused.toStdString();
    }
    EXPECT_TRUE(refused.isEmpty()) << "Spry and Mighty resolves: " << refused.toStdString();
}

TEST_F(CountExpr1909Test, RoilingTerrainCountsTheDestroyedLand)
{
    startGame();
    put(players[1], "Test Land", ZoneNames::GRAVE);
    Server_Card *land = put(players[1], "Test Land");
    Server_Card *spell = put(players[0], "Test Roiling", ZoneNames::STACK);
    ASSERT_TRUE(land && spell);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    const int life = players[1]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    for (int i = 0; i < 3 && game->getPendingResolve(); ++i) {
        GameEventStorage more;
        ASSERT_EQ(answer(players[0], 0, more), Response::RespOk) << noticeText(more).toStdString();
    }
    const QString refused = noticeText(ges);
    if (refused.isEmpty()) {
        EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::GRAVE));
        // The land in the graveyard already and the one just destroyed: 2, not 1.
        EXPECT_EQ(players[1]->getLifeTotal(), life - 2);
    } else {
        EXPECT_EQ(players[1]->getLifeTotal(), life) << refused.toStdString();
    }
    EXPECT_TRUE(refused.isEmpty()) << "Roiling Terrain resolves: " << refused.toStdString();
}

TEST_F(CountExpr1909Test, ABoardCountAfterADestroyLeavesTheDestroyedCreatureOut)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    ASSERT_TRUE(victim && other && spell);
    ASSERT_EQ(arrow(players[0], spell, victim), Response::RespOk);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(noticeText(ges).isEmpty()) << noticeText(ges).toStdString();
    EXPECT_EQ(victim->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(handSize(players[0]), hand + 1) << "one creature is left, not two";
}

} // namespace
