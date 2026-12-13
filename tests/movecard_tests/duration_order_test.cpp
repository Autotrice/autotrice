/** @file duration_order_test.cpp
 *  @brief DURATION-RECORD: pins the order and notices in which temporary effects end (turn end, next turn's start,
 *  end of combat, a source that left / untapped / changed controller). Made-up cards. Every effect is built through
 *  the helpers below, so the expectations stay the same when the way a buff records its duration changes.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

/// Records the game log notices (type, value) in the order they were sent.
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
                if (notice.notice_type() == Event_GameLogNotice::EOT_BUFFS_CLEARED ||
                    notice.notice_type() == Event_GameLogNotice::EFFECT_STATICS_ENDED) {
                    notices.append({int(notice.notice_type()), int(notice.value())});
                }
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QList<QPair<int, int>> notices;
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
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kEnded = Event_GameLogNotice::EFFECT_STATICS_ENDED;
constexpr int kCleared = Event_GameLogNotice::EOT_BUFFS_CLEARED;

class DurationOrderTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    RecordingUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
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

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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
    }

    /// Moves the top card of the library to @p zone.
    static Server_Card *put(Server_Player *player, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        CardToMove move;
        move.set_card_id(0); // the library addresses cards by position
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
        return to->getCards().last();
    }

    // Effect builders: the only place that spells out how long an effect lasts.
    static EndOfTurnBuff buffOn(const Server_Card *card, int player)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = player;
        buff.targetCardId = card->getId();
        buff.addPower = 1;
        buff.sourceName = QStringLiteral("test");
        return buff;
    }
    static EndOfTurnBuff buffEndOfTurn(const Server_Card *card, int player, int power)
    {
        EndOfTurnBuff buff = buffOn(card, player);
        buff.addPower = power;
        return buff;
    }
    static EndOfTurnBuff buffPermanent(const Server_Card *card, int player)
    {
        EndOfTurnBuff buff = buffOn(card, player);
        buff.addPower = 2;
        buff.duration = serverrules::Duration::permanent();
        return buff;
    }
    static EndOfTurnBuff buffUntilTurnOf(const Server_Card *card, int player, int untilPlayer)
    {
        EndOfTurnBuff buff = buffOn(card, player);
        buff.addPower = 3;
        buff.duration = serverrules::Duration::untilTurnOf(untilPlayer);
        return buff;
    }
    static EndOfTurnBuff buffEndOfCombat(const Server_Card *card, int player)
    {
        EndOfTurnBuff buff = buffOn(card, player);
        buff.addPower = 4;
        buff.duration = serverrules::Duration::endOfCombat();
        return buff;
    }
    /// A buff that lasts while @p source stays (permanent: it survives the turn's end otherwise).
    static EndOfTurnBuff buffWhileSource(const Server_Card *card, int player, const Server_Card *source, bool permanent,
                                         int controller, bool untapped)
    {
        EndOfTurnBuff buff = buffOn(card, player);
        buff.addPower = 5;
        if (permanent) {
            buff.duration = serverrules::Duration::permanent();
        }
        buff.duration.sourceKey = reinterpret_cast<quintptr>(source);
        buff.duration.sourceZoneChanges = source->getZoneChanges();
        buff.duration.sourceController = controller;
        buff.duration.sourceTapped = untapped;
        return buff;
    }
    /// An effect static made by @p card (a permanent on player 0's battlefield, so the prune keeps it).
    static EffectStatic staticEndOfTurn(const Server_Card *card, int controller)
    {
        EffectStatic entry;
        entry.controllerId = controller;
        entry.sourcePlayerId = 0;
        entry.sourceCardId = card->getId();
        return entry;
    }
    static EffectStatic staticPermanent(const Server_Card *card, int controller)
    {
        EffectStatic entry = staticEndOfTurn(card, controller);
        entry.duration = serverrules::Duration::permanent();
        return entry;
    }
    static EffectStatic staticUntilNextTurn(const Server_Card *card, int controller)
    {
        EffectStatic entry = staticEndOfTurn(card, controller);
        entry.duration = serverrules::Duration::untilTurnOf(controller);
        return entry;
    }
    static EffectStatic staticEndOfCombat(const Server_Card *card, int controller)
    {
        EffectStatic entry = staticEndOfTurn(card, controller);
        entry.duration = serverrules::Duration::endOfCombat();
        return entry;
    }

    QList<int> powers() const
    {
        QList<int> result;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            result.append(buff.addPower);
        }
        std::sort(result.begin(), result.end());
        return result;
    }
    int staticCount() const
    {
        return game->getEffectStatics().size();
    }
};

} // namespace

TEST_F(DurationOrderTest, TurnEndThenNextTurnStart)
{
    startGame();
    ASSERT_EQ(game->getActivePlayer(), 0);
    Server_Card *bear = put(players[0], ZoneNames::TABLE);
    Server_Card *source = put(players[1], ZoneNames::TABLE);
    const int id = bear->getId();
    game->addEotBuffs({buffEndOfTurn(bear, 0, 1), buffPermanent(bear, 0), buffUntilTurnOf(bear, 0, 1),
                       buffEndOfCombat(bear, 0), buffWhileSource(bear, 0, source, false, -1, false),
                       buffWhileSource(bear, 0, source, true, -1, false)});
    // power 1: end of turn, 2: permanent, 3: until player 1's turn, 4: until end of combat, 5: while the source
    // stays (ends with the turn unless permanent). The last two have the same power; the permanent one is kept.
    game->addEffectStatic(staticEndOfTurn(bear, 0));
    game->addEffectStatic(staticPermanent(bear, 0));
    game->addEffectStatic(staticUntilNextTurn(bear, 1));
    game->addEffectStatic(staticUntilNextTurn(bear, 0));
    EndStepDuty duty;
    duty.playerId = 0;
    duty.cardId = id;
    duty.card = bear;
    duty.madeInEndStep = true;
    game->addEndStepDuty(duty);
    uis[0]->notices.clear();

    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 1);

    // Turn end: the buffs go first (1, 4 and the non-permanent 5), then the statics (the first one), then, with the new
    // active player set, the until-next-turn ones (player 1's static and the buff until their turn).
    const QList<QPair<int, int>> expected{{kCleared, 3}, {kEnded, 1}, {kEnded, 2}};
    EXPECT_EQ(uis[0]->notices, expected);
    EXPECT_EQ(powers(), (QList<int>{2, 5}));
    EXPECT_EQ(staticCount(), 2); // the permanent one and the one until player 0's next turn
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_FALSE(game->getEndStepDuties().first().madeInEndStep);
}

TEST_F(DurationOrderTest, UntilNextTurnOfTheOtherPlayerOutlastsOnlyUntilThen)
{
    startGame();
    Server_Card *bear = put(players[0], ZoneNames::TABLE);
    game->addEotBuffs({buffUntilTurnOf(bear, 0, 0)});
    game->addEffectStatic(staticUntilNextTurn(bear, 0));
    game->nextTurn(); // player 1's turn: player 0's effects stay
    EXPECT_EQ(powers(), (QList<int>{3}));
    EXPECT_EQ(staticCount(), 1);
    uis[0]->notices.clear();
    game->nextTurn(); // player 0's turn begins: both lapse, one notice counting both
    const QList<QPair<int, int>> expected{{kEnded, 2}};
    EXPECT_EQ(uis[0]->notices, expected);
    EXPECT_TRUE(powers().isEmpty());
    EXPECT_EQ(staticCount(), 0);
}

TEST_F(DurationOrderTest, EndOfCombat)
{
    startGame();
    Server_Card *bear = put(players[0], ZoneNames::TABLE);
    game->addEotBuffs({buffEndOfTurn(bear, 0, 1), buffEndOfCombat(bear, 0), buffPermanent(bear, 0)});
    game->addEffectStatic(staticEndOfCombat(bear, 0));
    game->addEffectStatic(staticEndOfTurn(bear, 0));
    uis[0]->notices.clear();

    serverrules::expireEndOfCombatEffects(game, combat::LAST_PHASE, combat::LAST_PHASE + 1);

    const QList<QPair<int, int>> expected{{kEnded, 2}}; // one notice for the static and the buff together
    EXPECT_EQ(uis[0]->notices, expected);
    EXPECT_EQ(powers(), (QList<int>{1, 2}));
    EXPECT_EQ(staticCount(), 1);
    uis[0]->notices.clear();
    serverrules::expireEndOfCombatEffects(game, combat::LAST_PHASE, combat::LAST_PHASE + 1); // nothing left
    EXPECT_TRUE(uis[0]->notices.isEmpty());
}

TEST_F(DurationOrderTest, SourceLeavesUntapsOrChangesHands)
{
    startGame();
    Server_Card *bear = put(players[0], ZoneNames::TABLE);
    Server_Card *source = put(players[0], ZoneNames::TABLE);
    source->setTapped(true);
    // 1: lasts while the source is on the battlefield; 2: and while it stays tapped; 3: and while player 0 controls it;
    // 4: while it stays controlled by player 1 (it isn't, so it ends at the next recompute).
    game->addEotBuffs({buffWhileSource(bear, 0, source, true, -1, false), buffWhileSource(bear, 0, source, true, -1, true),
                       buffWhileSource(bear, 0, source, true, 0, false), buffEndOfTurn(bear, 0, 9)});
    EndOfTurnBuff wrongHands = buffWhileSource(bear, 0, source, true, 1, false);
    wrongHands.addPower = 6;
    game->addEotBuffs({wrongHands});
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_EQ(powers(), (QList<int>{5, 5, 5, 9}));

    source->setTapped(false);
    game->recomputeStatics(ges);
    EXPECT_EQ(powers(), (QList<int>{5, 5, 9})); // the until-untaps one ended

    CardToMove move;
    move.set_card_id(source->getId());
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, table, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(powers(), (QList<int>{9})); // the source left: every while-source buff ended
}
