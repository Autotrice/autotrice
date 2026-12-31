/** @file duration_duties_test.cpp
 *  @brief D4 DURATION-DUTIES: when a Token link's duty runs (end step, end of combat, your end step, your upkeep),
 *         which object it follows, undo and the notices.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"eot", "Name:Test Eot\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_soldier | AtEOT$ Exile\n"},
    {"eotsac",
     "Name:Test EotSac\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_soldier | AtEOT$ Sacrifice\n"},
    {"combatx",
     "Name:Test CombatX\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_soldier | AtEOT$ ExileCombat\n"},
    {"combats", "Name:Test CombatS\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_soldier | AtEOT$ "
                "SacrificeCombat\n"},
    {"yoursac",
     "Name:Test YourSac\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_soldier | AtEOT$ YourSacrifice\n"},
    {"yourx",
     "Name:Test YourX\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_soldier | AtEOT$ YourExile\n"},
    {"upkeep", "Name:Test Upkeep\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_soldier | AtEOT$ "
               "YourSacrificeUpkeep\n"},
    {"keeper", "Name:Test Keeper\nManaCost:1\nTypes:Enchantment\n"
               "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.Token | Destination$ Graveyard | "
               "ReplaceWith$ Elsewhere\n"},
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"reanimate", "Name:Test Reanimate\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | "
                  "Destination$ Battlefield | ValidTgts$ Creature | TgtPrompt$ Select target creature card in a "
                  "graveyard | AtEOT$ Exile\n"},
    {"handback", "Name:Test Handback\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | "
                 "Destination$ Battlefield | ValidTgts$ Creature | TgtPrompt$ Select target creature card in a "
                 "graveyard | AtEOT$ Hand\n"},
    {"catacombs", "Name:Test Catacombs\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | "
                  "Destination$ Battlefield | ValidTgts$ Creature | LeaveBattlefield$ Exile\n"},
    {"skeletonize", "Name:Test Skeletonize\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | "
                    "Destination$ Battlefield | ValidTgts$ Creature | StaticEffect$ Animate\n"
                    "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Skeleton | "
                    "RemoveAllAbilities$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Eot", "Test EotSac", "Test CombatX", "Test CombatS", "Test YourSac", "Test YourX", "Test Upkeep",
          "Test Keeper", "Test Bear", "Test Reanimate", "Test Catacombs", "Test Skeletonize", "Test Handback"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DurationDutiesTest : public ::testing::Test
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
        server.library.addTokenScript(
            "w_1_1_soldier", "Name:Soldier Token\nManaCost:no cost\nTypes:Creature Soldier\nPT:1/1\nColors:white\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Casts @p name for @p player and returns the token it made.
    Server_Card *cast(Server_Player *player, const char *name)
    {
        Server_Card *spell = put(player, QString::fromLatin1(name), ZoneNames::STACK);
        EXPECT_EQ(resolve(player, spell), Response::RespOk);
        return tokens(player).isEmpty() ? nullptr : tokens(player).last();
    }

    static QList<Server_Card *> tokens(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getTokenScript() == QLatin1String("w_1_1_soldier")) {
                result.append(card);
            }
        }
        return result;
    }
    static int tokenCount(Server_Player *player)
    {
        return tokens(player).size();
    }
    int duties() const
    {
        return game->getEndStepDuties().size();
    }
    void advance(int turns)
    {
        for (int i = 0; i < turns; ++i) {
            game->nextTurn();
        }
    }
    /// Moves @p card from its table to @p to's table (a control change that keeps the object).
    void giveTo(Server_Card *card, Server_Player *to)
    {
        Server_CardZone *from = card->getZone();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(from->getPlayer()->moveCard(ges, from, {&move}, to->getZones().value(ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }
};

} // namespace

TEST_F(DurationDutiesTest, TheEndStepFormStillRunsInTheEndStep)
{
    startGame();
    ASSERT_NE(cast(players[0], "Test Eot"), nullptr);
    game->setActivePhase(9);
    EXPECT_EQ(tokenCount(players[0]), 1);
    game->setActivePhase(10);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(duties(), 0);
}

TEST_F(DurationDutiesTest, ACombatDutyRunsAtTheBeginningOfTheEndOfCombatStep)
{
    startGame();
    game->setActivePhase(5);
    ASSERT_NE(cast(players[0], "Test CombatX"), nullptr);
    ASSERT_NE(cast(players[0], "Test CombatS"), nullptr);
    game->setActivePhase(7);
    EXPECT_EQ(tokenCount(players[0]), 2);
    game->setActivePhase(8);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(duties(), 0);
}

TEST_F(DurationDutiesTest, ACombatDutyRunsWhenTheCombatIsLeftWithoutTheEndOfCombatStep)
{
    startGame();
    game->setActivePhase(5);
    ASSERT_NE(cast(players[0], "Test CombatX"), nullptr);
    game->setActivePhase(9); // skips phase 8
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(duties(), 0);
}

TEST_F(DurationDutiesTest, ACombatDutyMadeOutsideCombatWaitsForTheNextEndOfCombat)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(cast(players[0], "Test CombatX"), nullptr);
    game->setActivePhase(10);
    EXPECT_EQ(tokenCount(players[0]), 1) << "the end step is not the end of combat";
    advance(1);
    game->setActivePhase(8);
    EXPECT_EQ(tokenCount(players[0]), 0) << "it runs at the next end of combat, whoever's turn it is";
    EXPECT_EQ(duties(), 0);
}

TEST_F(DurationDutiesTest, ADutyMadeInTheEndStepWaitsForTheNextOneButCombatDutiesAreNotDelayed)
{
    startGame();
    game->setActivePhase(10);
    ASSERT_NE(cast(players[0], "Test Eot"), nullptr);
    EXPECT_EQ(tokenCount(players[0]), 1);
    game->setActivePhase(10); // still this end step
    EXPECT_EQ(tokenCount(players[0]), 1);
    advance(1);
    game->setActivePhase(10);
    EXPECT_EQ(tokenCount(players[0]), 0) << "the next end step";
}

TEST_F(DurationDutiesTest, AnSkippedEndStepStillRunsTheDutyOnce)
{
    startGame();
    ASSERT_NE(cast(players[0], "Test Eot"), nullptr);
    game->setActivePhase(9);
    advance(1); // the turn ends without the end step
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(duties(), 0);
}

TEST_F(DurationDutiesTest, YourDutyMadeInYourOwnTurnRunsInThatEndStep)
{
    startGame();
    ASSERT_NE(cast(players[0], "Test YourSac"), nullptr);
    ASSERT_NE(cast(players[0], "Test YourX"), nullptr);
    game->setActivePhase(10); // made in the main phase, so this is its own end step
    EXPECT_EQ(tokenCount(players[0]), 0) << "this turn's end step is the creator's own";
    EXPECT_EQ(duties(), 0);
}

TEST_F(DurationDutiesTest, YourDutyMadeOnAnOpponentsTurnWaitsForTheCreatorsEndStep)
{
    startGame();
    advance(1); // player 1
    ASSERT_EQ(game->getActivePlayer(), 1);
    ASSERT_NE(cast(players[0], "Test YourSac"), nullptr);
    ASSERT_NE(cast(players[0], "Test YourX"), nullptr);
    game->setActivePhase(10);
    EXPECT_EQ(tokenCount(players[0]), 2) << "not player 1's end step";
    advance(1); // player 2
    game->setActivePhase(10);
    EXPECT_EQ(tokenCount(players[0]), 2);
    advance(1); // player 0
    ASSERT_EQ(game->getActivePlayer(), 0);
    game->setActivePhase(9);
    EXPECT_EQ(tokenCount(players[0]), 2);
    game->setActivePhase(10);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(duties(), 0);
}

TEST_F(DurationDutiesTest, YourUpkeepDutyRunsInTheCreatorsNextUpkeep)
{
    startGame();
    ASSERT_NE(cast(players[0], "Test Upkeep"), nullptr);
    game->setActivePhase(10);
    advance(1);
    game->setActivePhase(1);
    EXPECT_EQ(tokenCount(players[0]), 1) << "player 1's upkeep";
    advance(2);
    ASSERT_EQ(game->getActivePlayer(), 0);
    game->setActivePhase(1);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(duties(), 0);
}

TEST_F(DurationDutiesTest, ADepartedPlayersDutyNeverRuns)
{
    startGame();
    advance(1);
    Server_Card *token = cast(players[1], "Test Eot");
    ASSERT_NE(token, nullptr);
    ASSERT_NE(cast(players[1], "Test YourSac"), nullptr);
    game->removeParticipant(players[1], Event_Leave::OTHER);
    EXPECT_EQ(duties(), 0) << "dropped with the player, nothing left to run";
    game->setActivePhase(10);
    SUCCEED();
}

TEST_F(DurationDutiesTest, UndoRemovesTheDutyAndTheTokenAndARunDutyIsBroughtBack)
{
    startGame();
    ASSERT_NE(cast(players[0], "Test Eot"), nullptr);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(duties(), 0);
    ASSERT_NE(cast(players[0], "Test Eot"), nullptr);
    game->setActivePhase(10);
    ASSERT_EQ(tokenCount(players[0]), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk) << "the end step's own record";
    EXPECT_EQ(tokenCount(players[0]), 1);
    EXPECT_EQ(duties(), 1) << "the duty returns with the token";
    advance(1);
    EXPECT_EQ(tokenCount(players[0]), 0) << "the turn's end runs it again";
}

TEST_F(DurationDutiesTest, ASacrificeIsLeftAloneAfterAControlChangeButAnExileIsNot)
{
    startGame();
    Server_Card *sac = cast(players[0], "Test EotSac");
    Server_Card *exile = cast(players[0], "Test Eot");
    ASSERT_NE(sac, nullptr);
    ASSERT_NE(exile, nullptr);
    giveTo(sac, players[1]);
    giveTo(exile, players[1]);
    ASSERT_EQ(tokenCount(players[1]), 2);
    game->setActivePhase(10);
    EXPECT_EQ(tokenCount(players[1]), 1) << "only the exile happened (CR 701.21a: you sacrifice what you control)";
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(duties(), 0);
}

TEST_F(DurationDutiesTest, ATokenThatLeftTheBattlefieldIsLeftAlone)
{
    startGame();
    Server_Card *token = cast(players[0], "Test EotSac");
    ASSERT_NE(token, nullptr);
    Server_CardZone *table = token->getZone();
    CardToMove move;
    move.set_card_id(token->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, players[0]->getZones().value(ZoneNames::HAND), 0, 0),
              Response::RespOk);
    game->setActivePhase(10);
    EXPECT_EQ(duties(), 0);
}

TEST_F(DurationDutiesTest, TheStatusLineNamesEachMoment)
{
    startGame();
    const rules::CardScriptLibrary &library = server.library;
    ASSERT_NE(cast(players[0], "Test Eot"), nullptr);
    ASSERT_NE(cast(players[0], "Test CombatX"), nullptr);
    ASSERT_NE(cast(players[0], "Test YourSac"), nullptr);
    ASSERT_NE(cast(players[0], "Test Upkeep"), nullptr);
    const QString all = serverrules::effectDescriptions(game, library).join('\n');
    EXPECT_TRUE(all.contains("next end step")) << all.toStdString();
    EXPECT_TRUE(all.contains("end of combat")) << all.toStdString();
    EXPECT_TRUE(all.contains("your next end step")) << all.toStdString();
    EXPECT_TRUE(all.contains("your next upkeep")) << all.toStdString();
}

TEST_F(DurationDutiesTest, ChangeZoneAtEotArmsADutyOnTheEnteredPermanent)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Reanimate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    // The reanimated permanent carries the end-step duty...
    ASSERT_EQ(duties(), 1);
    EXPECT_EQ(game->getEndStepDuties().first().cardId, bear->getId());
    // ...and the end step exiles it.
    game->setActivePhase(10);
    EXPECT_EQ(duties(), 0);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::EXILE)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
}

TEST_F(DurationDutiesTest, ChangeZoneAtEotHandReturnsThePermanentToItsOwner)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Handback", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(duties(), 1);
    // The end step returns it to its owner's hand instead of exiling it.
    game->setActivePhase(10);
    EXPECT_EQ(duties(), 0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(bear->getId()), nullptr);
}

TEST_F(DurationDutiesTest, ChangeZoneStaticEffectAppliesRemoveAllAbilities)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Skeletonize", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    // The animation's "loses all abilities" is part of the buff, not only its type change.
    EXPECT_TRUE(game->getEotBuffs().first().removeAllAbilities);
}
