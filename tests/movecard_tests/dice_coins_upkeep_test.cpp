/** @file dice_coins_upkeep_test.cpp
 *  @brief W24-12: Dice rolls, coin flips, and cumulative upkeep behavioral, undo, and gap-log tests.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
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

class FixedSeqRng : public RNG_Abstract
{
public:
    unsigned int nextRoll = 1;
    unsigned int rand(int min, int max) override
    {
        if (nextRoll < static_cast<unsigned int>(min)) {
            return static_cast<unsigned int>(min);
        }
        if (nextRoll > static_cast<unsigned int>(max)) {
            return static_cast<unsigned int>(max);
        }
        return nextRoll;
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
    {"aging_wall", "Name:Test Aging Wall\nManaCost:1\nTypes:Enchantment\nK:Cumulative upkeep:1 G\n"},
    {"doubler", "Name:Test Counter Doubler\nManaCost:4 G\nTypes:Enchantment\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
                "EffectOnly$ True | ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | Amount$ Y\n"
                "SVar:Y:ReplaceCount$CounterNum/Twice\n"},
    {"halver", "Name:Test Counter Reducer\nManaCost:3 B\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
               "EffectOnly$ True | ReplaceWith$ MinusOneCounter | Description$ one fewer\n"
               "SVar:MinusOneCounter:DB$ ReplaceCounter | Amount$ Z\n"
               "SVar:Z:ReplaceCount$CounterNum/Minus.1\n"},
    {"blocker", "Name:Test Counter Blocker\nManaCost:2 G\nTypes:Enchantment\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl | "
                "ReplaceWith$ Mystery | Description$ custom\n"
                "SVar:Mystery:DB$ Draw | NumCards$ 1\n"},
    {"roll_unless", "Name:Test Roll Unless\nManaCost:1 U\nTypes:Sorcery\n"
                    "A:SP$ RollDice | Sides$ 6 | ResultSVar$ R | SubAbility$ DBUnless\n"
                    "SVar:DBUnless:DB$ GainLife | LifeAmount$ 5 | UnlessCost$ R | UnlessSwitched$ True\n"},
    {"roll_attraction", "Name:Test Attraction Roll\nManaCost:2 U\nTypes:Sorcery\n"
                        "A:SP$ RollDice | Sides$ 6 | ToVisitYourAttractions$ True\n"},
    {"roll_partial", "Name:Test Roll Custom Side\nManaCost:2 R\nTypes:Sorcery\n"
                     "A:SP$ RollDice | Sides$ 6 | ResultSubAbilities$ 1-3:DBCustom,4-6:DBGain\n"
                     "SVar:DBCustom:DB$ OpenAttraction\n"
                     "SVar:DBGain:DB$ GainLife | LifeAmount$ 4\n"},
    {"coin_prompt", "Name:Test Coin Choice\nManaCost:1 R\nTypes:Sorcery\n"
                    "A:SP$ FlipCoin | WinSubAbility$ DBOpt | LoseSubAbility$ DBLose\n"
                    "SVar:DBOpt:DB$ GainLife | LifeAmount$ 5 | Optional$ True\n"
                    "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2\n"},
    {"roll_watcher", "Name:Test Die Watcher\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ RolledDie | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3\n"},
    {"plain_roll", "Name:Test Plain Roll\nManaCost:R\nTypes:Sorcery\nA:SP$ RollDice | Sides$ 6\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Aging Wall", "Test Counter Doubler", "Test Counter Reducer", "Test Counter Blocker", "Test Roll Unless",
          "Test Attraction Roll", "Test Roll Custom Side", "Test Coin Choice", "Test Die Watcher", "Test Plain Roll"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DiceCoinsUpkeepTest : public ::testing::Test
{
protected:
    FixedSeqRng testRng;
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        return send(player, command);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    void answerPrompt(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        EXPECT_EQ(pending->responderId, player->getPlayerId());
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_option(option);
        ASSERT_EQ(send(player, command), Response::RespOk);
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

    static int ageOf(const Server_Card *card)
    {
        const int id = card->counterIdForType(QStringLiteral("AGE"));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    static void floatMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        ASSERT_GE(id, 0);
        EXPECT_TRUE(player->getCounters().value(id)->setCount(amount));
    }

    static int pool(Server_Player *player, QChar letter)
    {
        return player->getCounters().value(ManaTapper::counterIdFor(player, letter))->getCount();
    }

    static QStringList rollsIn(const GameEventStorage &ges)
    {
        QStringList rolls;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_RollDie::ext)) {
                const Event_RollDie &roll = event.GetExtension(Event_RollDie::ext);
                rolls.append(QStringLiteral("%1:%2").arg(roll.sides()).arg(roll.value()));
            }
        }
        return rolls;
    }

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
    }
};

TEST_F(DiceCoinsUpkeepTest, CumulativeUpkeepWithCounterDoublerScalesPaymentWithReplacedCounters)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Aging Wall");
    put(players[0], "Test Counter Doubler");
    ASSERT_NE(wall, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    floatMana(players[0], 'G', 6);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("x2")))
        << game->getPendingResolve()->spec.text.toStdString();
    answerPrompt(players[0], 0);
    EXPECT_EQ(ageOf(wall), 2);
    EXPECT_EQ(pool(players[0], 'G'), 2) << "doubled age counter means {1}{G} x2 = 4 mana spent";
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(wall));

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(ageOf(wall), 0);
    EXPECT_EQ(pool(players[0], 'G'), 6);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(DiceCoinsUpkeepTest, CumulativeUpkeepWithCounterReducerBecomesFreeWhenZeroAdded)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Aging Wall");
    put(players[0], "Test Counter Reducer");
    ASSERT_NE(wall, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    floatMana(players[0], 'G', 4);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "0 age counters added means x0 (free), no prompt";
    EXPECT_EQ(ageOf(wall), 0);
    EXPECT_EQ(pool(players[0], 'G'), 4);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(wall));

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(ageOf(wall), 0);
    EXPECT_EQ(pool(players[0], 'G'), 4);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(DiceCoinsUpkeepTest, CumulativeUpkeepWithBlockedCounterRefusesAndLogsGapBeforePrompting)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Aging Wall");
    put(players[0], "Test Counter Blocker");
    ASSERT_NE(wall, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    floatMana(players[0], 'G', 4);

    const int gapsBefore = game->gapRecorder().total();
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespContextError);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "must refuse before opening UnlessPay prompt";
    EXPECT_GT(game->gapRecorder().total(), gapsBefore);
    EXPECT_EQ(ageOf(wall), 0);
    EXPECT_EQ(pool(players[0], 'G'), 4);
}

TEST_F(DiceCoinsUpkeepTest, RollDiceResultSVarDrivesUnlessCostAndUndoes)
{
    startGame();
    testRng.nextRoll = 3;
    floatMana(players[0], 'C', 5);
    Server_Card *spell = put(players[0], "Test Roll Unless", ZoneNames::STACK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("{3}")))
        << game->getPendingResolve()->spec.text.toStdString();
    answerPrompt(players[0], 0);
    EXPECT_EQ(pool(players[0], 'C'), 2);
    EXPECT_EQ(players[0]->getLifeTotal(), 45);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(pool(players[0], 'C'), 5);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(DiceCoinsUpkeepTest, UnsupportedRollAndCustomSideEffectsRecordGap)
{
    startGame();
    const int gapsBefore = game->gapRecorder().total();
    Server_Card *attr = put(players[0], "Test Attraction Roll", ZoneNames::STACK);
    GameEventStorage refuseGes;
    EXPECT_EQ(resolve(players[0], attr, refuseGes), Response::RespContextError);
    EXPECT_GT(game->gapRecorder().total(), gapsBefore);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(attr));

    testRng.nextRoll = 2; // picks DBCustom (OpenAttraction)
    const int gapsBeforePartial = game->gapRecorder().total();
    Server_Card *partial = put(players[0], "Test Roll Custom Side", ZoneNames::STACK);
    GameEventStorage partialGes;
    ASSERT_EQ(resolve(players[0], partial, partialGes), Response::RespOk);
    EXPECT_EQ(rollsIn(partialGes), QStringList{"6:2"});
    EXPECT_TRUE(hasNotice(partialGes, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED));
    EXPECT_GT(game->gapRecorder().total(), gapsBeforePartial);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().count(partial), 1);
}

TEST_F(DiceCoinsUpkeepTest, FlipCoinWithPromptKeepsSameFlipAndUndoes)
{
    startGame();
    testRng.nextRoll = 1; // Heads/Win -> DBOpt asks Confirm
    Server_Card *coin = put(players[0], "Test Coin Choice", ZoneNames::STACK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], coin, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);

    // Changing RNG before answering must not re-flip the coin.
    testRng.nextRoll = 2;
    answerPrompt(players[0], 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 45);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(DiceCoinsUpkeepTest, RollDiceTriggersRolledDieAndFullUndoChainWorks)
{
    startGame();
    put(players[0], "Test Die Watcher");
    testRng.nextRoll = 4;
    Server_Card *roll = put(players[0], "Test Plain Roll", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], roll, ges), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);

    GameEventStorage trigGes;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), trigGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 43);

    GameEventStorage undo1;
    ASSERT_EQ(undoResolve(players[0], undo1), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(offers(players[0]).size(), 1);

    GameEventStorage undo2;
    ASSERT_EQ(undoResolve(players[0], undo2), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0);
}

TEST_F(DiceCoinsUpkeepTest, AutomationOffRefusesAndOffersNothing)
{
    startGame(false, false);
    Server_Card *wall = put(players[0], "Test Aging Wall");
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(ageOf(wall), 0);

    Server_Card *roll = put(players[0], "Test Plain Roll", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], roll, ges), Response::RespOk);
    EXPECT_TRUE(rollsIn(ges).isEmpty());
}

} // namespace
