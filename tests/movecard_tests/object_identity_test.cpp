/** @file object_identity_test.cpp
 *  @brief S5-1: buffs, effects and remembered cards follow the object, not its place (CR 400.7).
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

#include <QCoreApplication>
#include <QEvent>
#include <QPointer>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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
    {"steal", "Name:Test Steal\nManaCost:1\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"growth",
     "Name:Test Growth\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n"},
    {"boon",
     "Name:Test Boon\nManaCost:1 G\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | "
     "ExileOnMoved$ Battlefield | StaticAbilities$ Big\n"
     "SVar:Big:Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 4 | AddToughness$ 4\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Eot", "Test Steal", "Test Growth", "Test Boon", "Test Bear"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ObjectIdentityTest : public ::testing::Test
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
        const Response::ResponseCode code = player->cmdUndoResolve(cmd, rc, ges);
        player->getGame()->recomputeStatics(ges); // as every command ends
        return code;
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
    Server_CardZone *zoneOf(int player, const char *zone) const
    {
        return players[player]->getZones().value(zone);
    }
    /// @p caster resolves the spell @p name on @p target.
    void castAt(Server_Player *caster, const char *name, const Server_Card *target, bool endCommand = true)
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
        if (endCommand) {
            recompute(); // as every command ends
        }
    }
    void steal(int thief, const Server_Card *target)
    {
        castAt(players[thief], "Test Steal", target);
        ASSERT_EQ(target->getZone(), zoneOf(thief, ZoneNames::TABLE));
    }
    /// Moves @p card to its holder's zone @p to, without the recompute that ends a command.
    static void shift(Server_Card *card, const char *to)
    {
        auto *holder = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(holder->moveCard(ges, card->getZone(), {&move}, holder->getZones().value(to), 0, 0),
                  Response::RespOk);
    }
    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
    using Duration = serverrules::Duration;
    void buff(const Server_Card *card, int power, const Duration &duration)
    {
        EndOfTurnBuff entry;
        entry.targetPlayerId = card->getZone()->getPlayer()->getPlayerId();
        entry.targetCardId = card->getId();
        entry.addPower = power;
        entry.sourceName = QStringLiteral("test");
        entry.duration = duration;
        game->addEotBuffs({entry});
    }
    EffectStatic entryFrom(const Server_Card *source, int controller)
    {
        EffectStatic entry;
        entry.controllerId = controller;
        entry.sourcePlayerId = source->getZone()->getPlayer()->getPlayerId();
        entry.sourceCardId = source->getId();
        entry.duration = Duration::permanent();
        return entry;
    }
    QList<int> powers() const
    {
        QList<int> result;
        for (const EndOfTurnBuff &entry : game->getEotBuffs()) {
            result.append(entry.addPower);
        }
        std::sort(result.begin(), result.end());
        return result;
    }
};

} // namespace

TEST_F(ObjectIdentityTest, ABuffFollowsTheCreatureThroughTwoControllersAndEndsWithTheTurn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    castAt(players[1], "Test Growth", bear);
    ASSERT_EQ(bear->getPT(), "5/5");
    steal(0, bear);
    EXPECT_EQ(bear->getPT(), "5/5");
    EXPECT_EQ(game->eotSummaryOf(0, bear->getId()), "+3/+3");
    steal(2, bear);
    EXPECT_EQ(bear->getPT(), "5/5");
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().targetPlayerId, 2);
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, bear->getId());

    game->nextTurn();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(bear->getPT(), "2/2");
}

TEST_F(ObjectIdentityTest, UndoingTheControlChangeKeepsTheBuffAndTheBuffStillUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    castAt(players[1], "Test Growth", bear);
    steal(0, bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zoneOf(1, ZoneNames::TABLE));
    EXPECT_EQ(bear->getPT(), "5/5");
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(bear->getPT(), "2/2");
}

TEST_F(ObjectIdentityTest, AnUndoThatNamesTheOldPlaceStillFindsTheBuff)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    EndOfTurnBuff entry; // what an undo step recorded before the creature changed hands
    entry.targetPlayerId = 1;
    entry.targetCardId = bear->getId();
    entry.addPower = 1;
    entry.sourceName = QStringLiteral("test");
    buff(bear, 1, Duration());
    buff(bear, 2, Duration());
    steal(0, bear);
    EXPECT_EQ(powers(), (QList<int>{1, 2}));
    game->removeEotBuffs({entry});
    EXPECT_EQ(powers(), (QList<int>{2}));
}

TEST_F(ObjectIdentityTest, ABuffEndsWhenTheCreatureLeavesAndReturnsTheSameTurn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    castAt(players[1], "Test Growth", bear);
    shift(bear, ZoneNames::EXILE);
    shift(bear, ZoneNames::TABLE);
    EXPECT_TRUE(game->eotSummaryOf(1, bear->getId()).isEmpty()) << "before any recompute";
    recompute();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(bear->getPT(), "2/2");
}

TEST_F(ObjectIdentityTest, ABuffIsReadWhereItsCreatureIsWithinTheSameCommand)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    castAt(players[1], "Test Growth", bear);
    castAt(players[0], "Test Steal", bear, false);
    EXPECT_EQ(game->eotSummaryOf(0, bear->getId()), "+3/+3");
    shift(bear, ZoneNames::GRAVE);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(ObjectIdentityTest, AStolenCreatureThatLeavesLosesItsBuff)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    castAt(players[1], "Test Growth", bear);
    steal(0, bear);
    shift(bear, ZoneNames::EXILE);
    shift(bear, ZoneNames::TABLE);
    recompute();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(bear->getPT(), "2/2");
}

TEST_F(ObjectIdentityTest, AMustBlockNamesItsAttackerWhereverItIsUntilItIsANewObject)
{
    startGame();
    Server_Card *attacker = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *blocker = put(players[2], "Test Bear", ZoneNames::TABLE);
    EndOfTurnBuff entry;
    entry.targetPlayerId = 2;
    entry.targetCardId = blocker->getId();
    entry.mustBlockAttackerPlayerId = 1;
    entry.mustBlockAttackerCardId = attacker->getId();
    game->addEotBuffs({entry});
    steal(0, attacker);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().mustBlockAttackerPlayerId, 0);
    EXPECT_EQ(game->getEotBuffs().first().mustBlockAttackerCardId, attacker->getId());
    shift(attacker, ZoneNames::EXILE);
    shift(attacker, ZoneNames::TABLE);
    recompute();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_LT(game->getEotBuffs().first().mustBlockAttackerCardId, 0);
    game->removeEotBuffs({entry});
    EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "its undo still finds it";
}

TEST_F(ObjectIdentityTest, ARememberedCreatureIsStillRememberedUnderANewControllerAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    castAt(players[1], "Test Boon", bear);
    ASSERT_EQ(bear->getPT(), "6/6");
    steal(0, bear);
    EXPECT_EQ(bear->getPT(), "6/6");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "6/6");
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "2/2");
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(ObjectIdentityTest, ARememberedCreatureIsStillRememberedUnderAThirdController)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    castAt(players[1], "Test Boon", bear);
    steal(0, bear);
    steal(2, bear);
    EXPECT_EQ(bear->getPT(), "6/6");
    ASSERT_EQ(undoResolve(players[2]), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zoneOf(0, ZoneNames::TABLE));
    EXPECT_EQ(bear->getPT(), "6/6");
}

TEST_F(ObjectIdentityTest, ARememberedCreatureThatLeftAndCameBackInOneCommandIsForgotten)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    castAt(players[1], "Test Boon", bear);
    shift(bear, ZoneNames::EXILE);
    shift(bear, ZoneNames::TABLE);
    recompute();
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(bear->getPT(), "2/2");
}

TEST_F(ObjectIdentityTest, AnExileLinkEndsWhenItsCardLeftExileEvenIfItIsExiledAgain)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *exiled = put(players[1], "Test Bear", ZoneNames::EXILE);
    for (const bool link : {true, false}) {
        EffectStatic entry = entryFrom(host, 0);
        entry.sourceCard = host;
        entry.exileLink = link;
        entry.exiledWith = !link;
        entry.remembers = true;
        entry.remembered.append({exiled, exiled->getId(), ZoneNames::EXILE}); // the handlers record no count
        game->addEffectStatic(entry);
    }
    recompute();
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    shift(exiled, ZoneNames::GRAVE);
    shift(exiled, ZoneNames::EXILE);
    recompute();
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(ObjectIdentityTest, AnEffectOutlastsItsSourceChangingHandsAndDying)
{
    startGame();
    Server_Card *source = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int id = game->addEffectStatic(entryFrom(source, 1));
    recompute(); // as the command that made it ends
    steal(0, source);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(serverrules::effectSourceCard(game, game->getEffectStatics().first()), source);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    steal(2, source);
    shift(source, ZoneNames::GRAVE);
    recompute();
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "it doesn't depend on the permanent that made it";
    EXPECT_EQ(game->getEffectStatics().first().id, id);
}

TEST_F(ObjectIdentityTest, ADeletedTokenLeavesNothingBehindToFollow)
{
    int argc = 1;
    char name[] = "object_identity_test";
    char *argv[] = {name, nullptr};
    QCoreApplication app(argc, argv); // deleteLater is only carried out while there is one
    startGame();
    ASSERT_NE(cast(players[0], "Test Eot"), nullptr);
    QPointer<Server_Card> token = tokens(players[0]).last();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    buff(token, 1, Duration());
    buff(token, 2, Duration::permanent());
    buff(bear, 4, Duration());
    castAt(players[0], "Test Boon", token);
    EffectStatic delayed = entryFrom(token, 0);
    delayed.sourceCard = token;
    delayed.delayed = true;
    game->addEffectStatic(delayed);
    game->addEffectStatic(entryFrom(token, 0));

    shift(token, ZoneNames::GRAVE);
    QCoreApplication::sendPostedEvents(token.data(), QEvent::DeferredDelete);
    ASSERT_TRUE(token.isNull()) << "the object is really gone";
    recompute();
    EXPECT_EQ(powers(), (QList<int>{4}));
    game->nextTurn();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(bear->getPT(), "2/2");
}
