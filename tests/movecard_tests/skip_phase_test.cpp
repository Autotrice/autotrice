/** @file skip_phase_test.cpp
 *  @brief SkipPhase (SKIP-PHASE): skipping the draw step and the combat phase for the caster and a target player:
 *         spans, stacking, extra combats, phase stops and triggers, and undo.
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
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

const QList<std::pair<QString, QString>> kScripts = {
    {"angel", "Name:Test Angel\nManaCost:3 W W\nTypes:Creature Angel\nPT:2/4\n"
              "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
              "Execute$ TrigSkip | TriggerZones$ Battlefield | TriggerDescription$ That player skips their next "
              "combat phase.\n"
              "SVar:TrigSkip:DB$ SkipPhase | Defined$ TriggeredTarget | Phase$ BeginCombat\n"},
    {"patriarch", "Name:Test Patriarch\nManaCost:4 B\nTypes:Creature Spirit\nPT:4/3\n"
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                  "Execute$ SkipCombat | TriggerDescription$ If W was spent, target player skips combat.\n"
                  "SVar:SkipCombat:DB$ SkipPhase | ValidTgts$ Player | ConditionManaSpent$ W | Phase$ BeginCombat | "
                  "IsCurse$ True\n"},
    {"sanctuary", "Name:Test Sanctuary\nManaCost:1 G\nTypes:Enchantment\n"
                  "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                  "OptionalDecider$ You | Execute$ TrigChange | TriggerDescription$ Search, then skip your draw.\n"
                  "SVar:TrigChange:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic | "
                  "ChangeTypeDesc$ basic land | SubAbility$ DBSkipDraw | ShuffleNonMandatory$ True\n"
                  "SVar:DBSkipDraw:DB$ SkipPhase | Defined$ You | Step$ Draw | Duration$ EndOfTurn\n"},
    {"fatigue", "Name:Test Fatigue\nManaCost:1 U\nTypes:Sorcery\n"
                "A:SP$ SkipPhase | ValidTgts$ Player | Step$ Draw | SpellDescription$ Skip the next draw step.\n"},
    {"rest", "Name:Test Rest\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ SkipPhase | Defined$ You | Phase$ BeginCombat | SpellDescription$ Skip your next combat.\n"},
    {"silence", "Name:Test Silence\nManaCost:W\nTypes:Instant\n"
                "A:SP$ SkipPhase | ValidTgts$ Player | Phase$ BeginCombat | Duration$ NextThisTurn | "
                "SpellDescription$ Skip the next combat this turn.\n"},
    {"peace", "Name:Test Peace\nManaCost:W\nTypes:Sorcery\n"
              "A:SP$ SkipPhase | ValidTgts$ Player | Phase$ BeginCombat | Start$ FromNext | "
              "Duration$ UntilTheEndOfTargetedNextTurn | SpellDescription$ Skip every combat of the next turn.\n"},
    {"untapper", "Name:Test Untapper\nManaCost:W\nTypes:Sorcery\n"
                 "A:SP$ SkipPhase | ValidTgts$ Player | Step$ Untap | SpellDescription$ Skip the next untap step.\n"},
    {"drummer", "Name:Test Drummer\nManaCost:R\nTypes:Creature Human\nPT:1/1\n"
                "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | "
                "Execute$ TrigLife | TriggerDescription$ At the beginning of combat on your turn, gain 1 life.\n"
                "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 2; ++i) {
        for (const char *name : {"Test Angel", "Test Patriarch", "Test Sanctuary", "Test Fatigue", "Test Rest",
                                 "Test Silence", "Test Peace", "Test Untapper", "Test Drummer", "Test Bear"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SkipPhaseTest : public ::testing::Test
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
                        // The server only knows P/T from the client's card database; tests set it.
                        static const QMap<QString, QString> pts = {{"Test Angel", "2/4"}, {"Test Bear", "2/2"}};
                        card->setPT(pts.value(name));
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static constexpr int kUpkeep = 1;
    static constexpr int kDraw = 2;
    static constexpr int kMain1 = 3;
    static constexpr int kBeginCombat = 4;
    static constexpr int kDeclareAttackers = 5;
    static constexpr int kEndCombat = 8;
    static constexpr int kMain2 = 9;
    using Span = Server_Game::PhaseSkipSpan;

    /// The phase the game is in after a client asks for @p phase.
    int go(int phase)
    {
        game->setActivePhase(phase);
        return game->getActivePhase();
    }

    int skips(int player) const
    {
        return game->getPhaseSkipCount(player);
    }

    /// Resolves @p card of player 0, with an arrow to player @p target unless that is -1.
    Response::ResponseCode resolve(Server_Card *card, int target = -1)
    {
        if (target != -1) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(0);
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(card->getId());
            arrow.set_target_player_id(target);
            GameEventStorage ges;
            EXPECT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdResolveCard(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode cast(const QString &name, int target = -1)
    {
        return resolve(place(players[0], name, ZoneNames::STACK), target);
    }

    QStringList reasonsOf(const QString &name) const
    {
        QStringList all;
        for (const rules::CardFace &face : server.library.find(name).script->faces) {
            for (const auto &ability : rules::checkSupport(face).abilities) {
                all += ability.reasons;
            }
        }
        return all;
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

TEST_F(SkipPhaseTest, WholeCardsAreSupportedOrKeepTheirReason)
{
    for (const char *name : {"Test Patriarch", "Test Sanctuary", "Test Fatigue", "Test Rest", "Test Silence",
                             "Test Peace", "Test Untapper"}) {
        EXPECT_EQ(reasonsOf(name), QStringList{}) << name;
    }
    // TRIGGERED-PLAYER-DEFINED: a combat-damage trigger names the damaged player, so TriggeredTarget stands.
    EXPECT_EQ(reasonsOf("Test Angel"), QStringList{});
    startGame();
    EXPECT_EQ(cast("Test Untapper", 1), Response::RespOk);
    EXPECT_EQ(skips(1), 1);
}

TEST_F(SkipPhaseTest, ATargetSkipsTheirNextDrawStepOnce)
{
    startGame();
    ASSERT_EQ(cast("Test Fatigue", 1), Response::RespOk);
    EXPECT_EQ(skips(0), 0);
    EXPECT_EQ(skips(1), 1);
    EXPECT_EQ(go(kUpkeep), kUpkeep);
    EXPECT_EQ(go(kDraw), kDraw) << "another player's draw step is not skipped";

    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_EQ(go(kUpkeep), kUpkeep);
    const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
    EXPECT_EQ(go(kDraw), kMain1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(skips(1), 0);

    for (int i = 0; i < 3; ++i) {
        game->nextTurn();
    }
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_EQ(go(kDraw), kDraw) << "only one draw step";
}

TEST_F(SkipPhaseTest, YouSkipYourNextCombatAcrossTheOpponentsTurns)
{
    startGame();
    go(kMain2);
    ASSERT_EQ(cast("Test Rest"), Response::RespOk);
    for (int other : {1, 2}) {
        game->nextTurn();
        ASSERT_EQ(game->getActivePlayer(), other);
        EXPECT_EQ(go(kMain1), kMain1);
        EXPECT_EQ(go(kBeginCombat), kBeginCombat);
    }
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 0);
    EXPECT_EQ(go(kMain1), kMain1);
    EXPECT_EQ(go(kBeginCombat), kMain2);
    EXPECT_EQ(skips(0), 0);
}

TEST_F(SkipPhaseTest, AJumpPastCombatUsesTheSkipAndGoingStraightToAttackersSkips)
{
    startGame();
    game->addPhaseSkip(0, kBeginCombat, kEndCombat, Span::NextOne);
    go(kMain1);
    EXPECT_EQ(go(kMain2), kMain2);
    EXPECT_EQ(skips(0), 0) << "a manual jump past combat uses the skip";
    game->addPhaseSkip(0, kBeginCombat, kEndCombat, Span::NextOne);
    EXPECT_EQ(go(kMain1), kMain1);
    EXPECT_EQ(go(kDeclareAttackers), kMain2);
    EXPECT_EQ(skips(0), 0);
}

TEST_F(SkipPhaseTest, AnEntersTriggerGatedOnManaSkipsOnlyWhenItWasSpent)
{
    startGame();
    for (const bool white : {false, true}) {
        Server_Card *patriarch = place(players[0], "Test Patriarch", ZoneNames::TABLE);
        patriarch->setManaSpent(white ? QList<int>{1, 0, 0, 0, 0, 0} : QList<int>{0, 0, 1, 0, 0, 0});
        GameEventStorage ges;
        game->offerTriggers(ges);
        const QList<Server_Card *> mine = offers(players[0]);
        ASSERT_EQ(mine.size(), 1);
        ASSERT_EQ(resolve(mine[0], 1), Response::RespOk);
        EXPECT_EQ(skips(1), white ? 1 : 0);
    }
}

TEST_F(SkipPhaseTest, TwoSkipsTakeTheNextTwoCombats)
{
    startGame();
    ASSERT_EQ(cast("Test Rest"), Response::RespOk);
    ASSERT_EQ(cast("Test Rest"), Response::RespOk);
    EXPECT_EQ(skips(0), 2);
    for (int left : {1, 0}) {
        go(kMain1);
        EXPECT_EQ(go(kBeginCombat), kMain2);
        EXPECT_EQ(skips(0), left);
        for (int i = 0; i < 3; ++i) {
            game->nextTurn();
        }
    }
    go(kMain1);
    EXPECT_EQ(go(kBeginCombat), kBeginCombat);
}

TEST_F(SkipPhaseTest, ThisTurnSpansEndWithTheTurn)
{
    startGame();
    ASSERT_EQ(cast("Test Silence", 0), Response::RespOk);
    ASSERT_EQ(cast("Test Silence", 1), Response::RespOk); // never gets a combat this turn
    game->addPhaseSkip(0, kDraw, kDraw, Span::WholeTurn);
    EXPECT_EQ(skips(0), 2);
    game->nextTurn();
    EXPECT_EQ(skips(0), 0);
    EXPECT_EQ(skips(1), 0);
    go(kMain1);
    EXPECT_EQ(go(kBeginCombat), kBeginCombat);
}

TEST_F(SkipPhaseTest, TheWholeTurnSpanSkipsEveryCombatOfTheTurn)
{
    startGame();
    const int id = game->addPhaseSkip(0, kBeginCombat, kEndCombat, Span::WholeTurn);
    go(kMain1);
    EXPECT_TRUE(game->phaseSkipUnused(id));
    EXPECT_EQ(go(kBeginCombat), kMain2);
    EXPECT_FALSE(game->phaseSkipUnused(id));
    EXPECT_FALSE(game->removePhaseSkip(id));
    game->addExtraPhase(kMain2, kBeginCombat, kEndCombat, -1, 2);
    EXPECT_EQ(go(10), 10) << "both inserted combats are skipped too";
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

TEST_F(SkipPhaseTest, TheNextTurnSpanWaitsForThatTurnAndEndsWithIt)
{
    startGame();
    ASSERT_EQ(cast("Test Peace", 0), Response::RespOk); // the caster's own turn now: their next one counts
    ASSERT_EQ(cast("Test Peace", 1), Response::RespOk);
    go(kMain1);
    EXPECT_EQ(go(kBeginCombat), kBeginCombat);
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 1);
    go(kMain1);
    EXPECT_EQ(go(kBeginCombat), kMain2);
    game->addExtraPhase(kMain2, kBeginCombat, kEndCombat, -1, 1);
    EXPECT_EQ(go(10), 10);
    game->nextTurn();
    EXPECT_EQ(skips(1), 0);
    EXPECT_EQ(skips(0), 1);
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 0);
    go(kMain1);
    EXPECT_EQ(go(kBeginCombat), kMain2);
    game->nextTurn();
    EXPECT_EQ(skips(0), 0);
}

TEST_F(SkipPhaseTest, ASkipAfterTheFirstCombatSkipsTheExtraOne)
{
    startGame();
    go(kEndCombat);
    bool began = false;
    game->addExtraPhase(kEndCombat, kBeginCombat, kEndCombat, -1, 1, [&began] { began = true; });
    game->addPhaseSkip(0, kBeginCombat, kEndCombat, Span::NextOne);
    EXPECT_EQ(go(kMain2), kMain2);
    EXPECT_FALSE(began);
    EXPECT_EQ(skips(0), 0);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

TEST_F(SkipPhaseTest, AnExtraCombatBeforeTheRegularOneIsSkippedFirst)
{
    startGame();
    go(kMain1);
    game->addExtraPhase(kMain1, kBeginCombat, kEndCombat, -1, 1);
    game->addPhaseSkip(0, kBeginCombat, kEndCombat, Span::NextOne);
    EXPECT_EQ(go(kBeginCombat), kBeginCombat); // the inserted one is gone, this is the regular combat
    EXPECT_EQ(skips(0), 0);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);

    for (int i = 0; i < 3; ++i) {
        game->nextTurn();
    }
    go(kMain1);
    game->addExtraPhase(kMain1, kBeginCombat, kEndCombat, -1, 1);
    game->addPhaseSkip(0, kBeginCombat, kEndCombat, Span::NextOne);
    game->addPhaseSkip(0, kBeginCombat, kEndCombat, Span::NextOne);
    EXPECT_EQ(go(kBeginCombat), kMain2);
    EXPECT_EQ(skips(0), 0);
}

TEST_F(SkipPhaseTest, OneSkipOfTwoInsertedCombatsLeavesTheSecond)
{
    startGame();
    go(kEndCombat);
    int began = 0;
    game->addExtraPhase(kEndCombat, kBeginCombat, kEndCombat, -1, 2, [&began] { ++began; });
    game->addPhaseSkip(0, kBeginCombat, kEndCombat, Span::NextOne);
    EXPECT_EQ(go(kMain2), kBeginCombat);
    EXPECT_EQ(began, 1);
    go(kEndCombat);
    EXPECT_EQ(go(kMain2), kMain2);
}

TEST_F(SkipPhaseTest, NothingTriggersOrStopsInASkippedCombat)
{
    startGame();
    place(players[0], "Test Drummer", ZoneNames::TABLE);
    game->setPhaseStops(1, 1u << kBeginCombat);
    go(kMain1);
    game->addPhaseSkip(0, kBeginCombat, kEndCombat, Span::NextOne);
    EXPECT_EQ(go(kBeginCombat), kMain2);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_FALSE(uis[1]->notices.contains(int(Event_GameLogNotice::PHASE_STOP)));

    for (int i = 0; i < 3; ++i) {
        game->nextTurn();
    }
    go(kMain1);
    go(kBeginCombat);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_TRUE(uis[1]->notices.contains(int(Event_GameLogNotice::PHASE_STOP)));
}

TEST_F(SkipPhaseTest, APassedTurnHaltsOnlyAtAStopThatIsNotSkipped)
{
    startGame();
    go(kMain1);
    game->setPhaseStops(1, 1u << kBeginCombat);
    game->addPhaseSkip(0, kBeginCombat, kEndCombat, Span::NextOne);
    EXPECT_FALSE(game->passTurn());
    EXPECT_EQ(game->getActivePlayer(), 1);

    game->nextTurn();
    game->nextTurn();
    go(kMain1);
    game->setPhaseStops(1, (1u << kBeginCombat) | (1u << kMain2));
    game->addPhaseSkip(0, kBeginCombat, kEndCombat, Span::NextOne);
    EXPECT_TRUE(game->passTurn());
    EXPECT_EQ(game->getActivePhase(), kMain2);
    EXPECT_FALSE(game->passTurn());
}

TEST_F(SkipPhaseTest, UndoTakesTheSkipBackUntilItWasUsed)
{
    startGame();
    go(kMain1);
    ASSERT_EQ(cast("Test Rest"), Response::RespOk);
    ASSERT_EQ(skips(0), 1);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(skips(0), 0);

    ASSERT_EQ(cast("Test Rest"), Response::RespOk);
    EXPECT_EQ(go(kBeginCombat), kMain2);
    EXPECT_NE(undo(), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), kMain2);
}

TEST_F(SkipPhaseTest, ALeavingPlayersSkipsAreDropped)
{
    startGame();
    game->addPhaseSkip(2, kDraw, kDraw, Span::NextOne);
    game->removeParticipant(players[2], Event_Leave::OTHER);
    EXPECT_EQ(skips(2), 0);
}

} // namespace
