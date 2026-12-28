/** @file unearth_timing_test.cpp
 *  @brief D4 UNEARTH-TIMING: the exile of an unearthed permanent is a delayed trigger of the next end step (CR
 *         702.84a): it can be undone, offers leaves triggers and follows the permanent.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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

constexpr int kExiled = Event_GameLogNotice::ALT_CAST_EXILED;
constexpr int kCleared = Event_GameLogNotice::EOT_BUFFS_CLEARED;
constexpr int kEnded = Event_GameLogNotice::EFFECT_STATICS_ENDED;
constexpr int kControl = Event_GameLogNotice::CONTROL_CHANGED;
const QList<int> kWatched{kExiled, kCleared, kEnded, kControl};

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class RecordingUserInterface : public Server_AbstractUserInterface
{
public:
    RecordingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (kWatched.contains(int(notice.notice_type()))) {
                    notices.append({int(notice.notice_type()), int(notice.value())});
                    reasons.append(QString::fromStdString(notice.reason()));
                }
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QList<QPair<int, int>> notices; ///< the watched notices in the order they came: type and value
    QStringList reasons;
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
    {"phoenix",
     "Name:Test Phoenix\nManaCost:2 R\nTypes:Creature Bird\nPT:2/2\nK:Unearth:R\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigDraw "
     "| TriggerDescription$ When this leaves the battlefield, draw a card.\n"
     "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"purge", "Name:Test Purge\nManaCost:1\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
    {"whip", "Name:Test Whip\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | AtEOT$ Sacrifice\n"},
    {"steal", "Name:Test Steal\nManaCost:1\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Eot", "Test Phoenix", "Test Purge", "Test Whip", "Test Steal"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UnearthTimingTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    RecordingUserInterface *uis[3] = {};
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
            uis[i] = new RecordingUserInterface(&server, users[i]);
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
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoMana(cmd, rc, ges);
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
    Server_CardZone *zoneOf(int player, const char *zone) const
    {
        return players[player]->getZones().value(zone);
    }
    /// Player 0 puts the Phoenix in the graveyard and unearths it without paying.
    Server_Card *unearthPhoenix()
    {
        Server_Card *card = put(players[0], "Test Phoenix", ZoneNames::GRAVE);
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(ZoneNames::GRAVE);
        cmd.set_unearth(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::TABLE));
        return card;
    }
    /// Resolves the spell @p name of @p caster with @p target as its target.
    void pointAndResolve(Server_Player *caster, const char *name, const Server_Card *target)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        ASSERT_EQ(resolve(caster, spell), Response::RespOk);
    }

    int exiledNotices() const
    {
        return int(uis[0]->notices.count({kExiled, 0}));
    }
    int offers(int player) const
    {
        int count = 0;
        for (const Server_Card *card : zoneOf(player, ZoneNames::STACK)->getCards()) {
            count += card->isOfferedTrigger() ? 1 : 0;
        }
        return count;
    }
};

} // namespace

TEST_F(UnearthTimingTest, ItIsExiledAtTheEndStepWithItsNotice)
{
    startGame();
    Server_Card *card = unearthPhoenix();
    ASSERT_EQ(duties(), 1);
    EXPECT_EQ(game->getEndStepDuties().first().source, "unearth");
    EXPECT_TRUE(serverrules::effectDescriptions(game, server.library).join('\n').contains("next end step"));
    game->setActivePhase(9);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::TABLE));
    game->setActivePhase(10);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE));
    EXPECT_EQ(duties(), 0);
    EXPECT_EQ(exiledNotices(), 1);
    EXPECT_TRUE(uis[0]->reasons.contains("unearth"));
}

TEST_F(UnearthTimingTest, ItIsStillExiledWhenItWouldLeaveEarlyAndUndoKeepsItsDuty)
{
    startGame();
    Server_Card *card = unearthPhoenix();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Purge", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE)) << "destroyed, so exiled instead (CR 702.84a)";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(card->getZone(), zoneOf(0, ZoneNames::TABLE));
    EXPECT_TRUE(card->isUnearthed());
    game->setActivePhase(10);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE)) << "undoing the early exit leaves the end step's exile";
    EXPECT_EQ(exiledNotices(), 1);
}

TEST_F(UnearthTimingTest, UndoingItsEarlyExitAfterTheEndStepExilesItWhenTheTurnEnds)
{
    startGame();
    Server_Card *card = unearthPhoenix();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Purge", ZoneNames::STACK)), Response::RespOk);
    game->setActivePhase(10);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(card->getZone(), zoneOf(0, ZoneNames::TABLE));
    advance(1);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE));
    EXPECT_EQ(exiledNotices(), 1);
}

TEST_F(UnearthTimingTest, UndoingAnotherEndStepEffectOnItKeepsItsExile)
{
    startGame();
    Server_Card *card = unearthPhoenix();
    pointAndResolve(players[0], "Test Whip", card);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(duties(), 1);
    game->setActivePhase(10);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE));
}

TEST_F(UnearthTimingTest, LeavingEarlyIsNotExiledAgainAtTheEndStep)
{
    startGame();
    (void)unearthPhoenix();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Purge", ZoneNames::STACK)), Response::RespOk);
    game->setActivePhase(10);
    EXPECT_EQ(zoneOf(0, ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(duties(), 0);
    EXPECT_EQ(exiledNotices(), 0) << "the end step had nothing to exile";
}

TEST_F(UnearthTimingTest, TheExileOffersLeavesTriggers)
{
    startGame();
    (void)unearthPhoenix();
    ASSERT_EQ(offers(0), 0);
    game->setActivePhase(10);
    EXPECT_EQ(offers(0), 1);
}

TEST_F(UnearthTimingTest, UndoPutsItBackWithItsDutyAndItsFlag)
{
    startGame();
    Server_Card *card = unearthPhoenix();
    game->setActivePhase(10);
    ASSERT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(card->getZone(), zoneOf(0, ZoneNames::TABLE));
    EXPECT_TRUE(card->isUnearthed());
    EXPECT_EQ(duties(), 1);
    advance(1);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE)) << "ending the turn exiles it again";
    EXPECT_EQ(exiledNotices(), 2);
}

TEST_F(UnearthTimingTest, UndoOfTheActivationPutsItBackAndRemovesItsBuffAndDuty)
{
    startGame();
    Server_Card *card = unearthPhoenix();
    ASSERT_EQ(duties(), 1);
    EXPECT_TRUE(game->eotKeywordsOf(0, card->getId()).contains("Haste"));
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::GRAVE)) << "the unearth move is undone";
    EXPECT_FALSE(card->isUnearthed());
    EXPECT_EQ(duties(), 0) << "its exile duty goes with the activation";
    EXPECT_FALSE(game->eotKeywordsOf(0, card->getId()).contains("Haste"));
    game->setActivePhase(10);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::GRAVE)) << "nothing is left to exile it";
    EXPECT_EQ(exiledNotices(), 0);
}

TEST_F(UnearthTimingTest, UndoOfTheActivationIsRefusedOnceItLeftTheBattlefield)
{
    startGame();
    Server_Card *card = unearthPhoenix();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Purge", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE));
    EXPECT_EQ(undoMana(players[0]), Response::RespContextError);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE)) << "a refusal changes nothing";
}

TEST_F(UnearthTimingTest, UndoOfTheActivationIsRefusedAfterTheTurnChanged)
{
    startGame();
    game->setActivePhase(10);
    Server_Card *card = unearthPhoenix();
    advance(1); // made during an end step, the exile waits for the next one: it is still there
    ASSERT_EQ(card->getZone(), zoneOf(0, ZoneNames::TABLE));
    EXPECT_EQ(undoMana(players[0]), Response::RespContextError);
    EXPECT_TRUE(card->isUnearthed());
}

TEST_F(UnearthTimingTest, AfterAControlChangeItGoesToItsOwnersExile)
{
    startGame();
    Server_Card *card = unearthPhoenix();
    pointAndResolve(players[1], "Test Steal", card);
    ASSERT_EQ(card->getZone(), zoneOf(1, ZoneNames::TABLE));
    game->setActivePhase(10);
    EXPECT_TRUE(zoneOf(1, ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_TRUE(zoneOf(1, ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE));
    EXPECT_EQ(duties(), 0);
    EXPECT_EQ(exiledNotices(), 1);
}

TEST_F(UnearthTimingTest, ABlinkedPermanentIsLeftAlone)
{
    startGame();
    Server_Card *card = unearthPhoenix();
    for (const char *to : {ZoneNames::EXILE, ZoneNames::TABLE}) {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, card->getZone(), {&move}, zoneOf(0, to), 0, 0), Response::RespOk);
    }
    ASSERT_EQ(card->getZone(), zoneOf(0, ZoneNames::TABLE));
    game->setActivePhase(10);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::TABLE)) << "a new object (CR 400.7)";
    EXPECT_EQ(duties(), 0);
    EXPECT_EQ(exiledNotices(), 0);
}

TEST_F(UnearthTimingTest, ASkippedEndStepStillExilesItOnce)
{
    startGame();
    Server_Card *card = unearthPhoenix();
    game->setActivePhase(9);
    advance(1);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE));
    game->setActivePhase(10);
    EXPECT_EQ(exiledNotices(), 1);
    EXPECT_EQ(duties(), 0);
}

TEST_F(UnearthTimingTest, UnearthedDuringAnEndStepItWaitsForTheNextOne)
{
    startGame();
    game->setActivePhase(10);
    Server_Card *card = unearthPhoenix();
    advance(1);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::TABLE));
    game->setActivePhase(10);
    EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::EXILE));
}
