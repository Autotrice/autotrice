/** @file train_t5a_remember_other_producers_b_test.cpp
 *  @brief The remaining Remember* producers: ExchangeLife's difference, Goad's goaded permanents and
 *         PutCounterAll's counters. Each is read by the next link of the same resolve. Made-up cards.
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
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"life_exchanger",
     "Name:Test Life Exchanger\nManaCost:0\nTypes:Artifact\n"
     "A:AB$ LoseLife | Cost$ 0 | Defined$ You | LifeAmount$ 5\n"
     "A:AB$ ExchangeLife | Cost$ 0 | ValidTgts$ Opponent | RememberDifference$ True | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X\n"
     "SVar:X:Count$RememberedNumber\n"},
    {"goader", "Name:Test Goader\nManaCost:0\nTypes:Artifact\n"
               "A:AB$ Goad | Cost$ 0 | ValidTgts$ Creature | RememberGoaded$ True | SubAbility$ DBPut\n"
               "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"mass_goader",
     "Name:Test Mass Goader\nManaCost:0\nTypes:Artifact\n"
     "A:AB$ PutCounterAll | Cost$ 0 | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
     "RememberPut$ True | SubAbility$ DBGoad\n"
     "SVar:DBGoad:DB$ Goad | Defined$ Remembered\n"},
    {"svar_rememberer", "Name:Test SVar Rememberer\nManaCost:0\nTypes:Artifact\n"
                        "A:AB$ RollDice | Cost$ 0 | Sides$ 6 | ResultSVar$ Result | SubAbility$ DBImm\n"
                        "SVar:DBImm:DB$ ImmediateTrigger | RememberSVarAmount$ Result | Execute$ TrigDraw\n"
                        "SVar:TrigDraw:DB$ Draw | NumCards$ X\n"
                        "SVar:X:Count$TriggerRememberAmount\n"},
    // TriggerAmount$ alone: the event amount is TriggerCount$Amount, never a remembered number.
    {"amount_regressor", "Name:Test Amount Regressor\nManaCost:0\nTypes:Artifact\n"
                         "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidTgts$ Creature | CounterType$ P1P1 | "
                         "CounterNum$ 3 | RememberAmount$ True | SubAbility$ DBImm\n"
                         "SVar:DBImm:DB$ ImmediateTrigger | TriggerAmount$ Count$RememberedNumber | "
                         "RememberObjects$ Targeted | Execute$ TrigDraw\n"
                         "SVar:TrigDraw:DB$ Draw | NumCards$ X\n"
                         "SVar:X:Remembered$Amount\n"},
    {"own_loss_exchanger", "Name:Test Own Loss Exchanger\nManaCost:0\nTypes:Artifact\n"
                           "A:AB$ ExchangeLife | Cost$ 0 | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | "
                           "RememberOwnLoss$ True | SubAbility$ DBDraw\n"
                           "SVar:DBDraw:DB$ Draw | NumCards$ X\n"
                           "SVar:X:Count$RememberedNumber\n"},
    {"counter_picker", "Name:Test Counter Picker\nManaCost:0\nTypes:Artifact\n"
                       "A:AB$ AddOrRemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ CHARGE | CounterNum$ 2 | "
                       "RememberRemovedCards$ True | SubAbility$ DBImm\n"
                       "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1\n"
                       "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                       "ConditionCompare$ GE1 | Execute$ DBTap\n"
                       "SVar:DBTap:DB$ Tap | Defined$ Self\n"},
    {"surveiller", "Name:Test Surveiller\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ Surveil | Amount$ 1 | RememberMoved$ True | SubAbility$ DBGraveToHand\n"
                   "SVar:DBGraveToHand:DB$ ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | "
                   "ChangeType$ Card.IsRemembered\n"},
    {"surveil_keeper", "Name:Test Surveil Keeper\nManaCost:U\nTypes:Sorcery\n"
                       "A:SP$ Surveil | Amount$ 1 | RememberKept$ True | SubAbility$ DBTutor\n"
                       "SVar:DBTutor:DB$ ChangeZoneAll | Origin$ Library | Destination$ Hand | "
                       "ChangeType$ Card.IsRemembered\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Life Exchanger", "Test Goader", "Test Mass Goader", "Test SVar Rememberer",
                             "Test Amount Regressor", "Test Own Loss Exchanger", "Test Counter Picker",
                             "Test Surveiller", "Test Surveil Keeper", "Test Bear"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The reason of a RESOLVE_REFUSED notice in @p ges, for diagnosing a failed resolve.
QString refusalReason(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(notice.reason());
            }
        }
    }
    return {};
}

class RememberOtherProducersBTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library onto the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *table = zone(player, ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
            return table->getCards().last();
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode activate(Server_Card *card, GameEventStorage &ges, int abilityIndex = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(abilityIndex);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    void drawCardArrow(Server_Card *from, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    void drawPlayerArrow(Server_Card *from, Server_Player *targetPlayer)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    Response::ResponseCode resolve(Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    /// Moves the first card called @p name from the library onto the stack (no mana is paid).
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
            return stack->getCards().last();
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// The prompt asked of the responder in @p ges.
    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    Response::ResponseCode answer(unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(promptId);
        for (unsigned option : options) {
            reply.add_option(option);
        }
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(reply, rc, ges);
    }

    Response::ResponseCode undoResolve()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    static int countersOf(const Server_Card *card, const char *forge)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(forge)));
    }

    static int lifeOf(const Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int handSize(const Server_Player *player)
    {
        return zone(const_cast<Server_Player *>(player), ZoneNames::HAND)->getCards().size();
    }
};

TEST_F(RememberOtherProducersBTest, ExchangeLifeRemembersTheDifferenceForTheNextLink)
{
    startGame();
    Server_Card *exchanger = put(players[0], QStringLiteral("Test Life Exchanger"));
    ASSERT_NE(exchanger, nullptr);

    // First lose 5 life, so the two totals differ.
    GameEventStorage lost;
    ASSERT_EQ(activate(exchanger, lost, 0), Response::RespOk);
    GameEventStorage lostResolved;
    ASSERT_EQ(resolve(stackTop(), lostResolved), Response::RespOk) << refusalReason(lostResolved).toStdString();
    ASSERT_EQ(lifeOf(players[0]), 35);

    const int hand = handSize(players[0]);
    GameEventStorage activated;
    ASSERT_EQ(activate(exchanger, activated, 1), Response::RespOk);
    drawPlayerArrow(stackTop(), players[1]);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_EQ(lifeOf(players[0]), 40); // the totals swapped
    EXPECT_EQ(lifeOf(players[1]), 35);
    EXPECT_EQ(handSize(players[0]), hand + 5); // Count$RememberedNumber was the difference

    // The whole exchange is one undo: the totals and the cards drawn from the remembered number go back.
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), 35);
    EXPECT_EQ(lifeOf(players[1]), 40);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(RememberOtherProducersBTest, GoadRemembersTheGoadedPermanent)
{
    startGame();
    Server_Card *goader = put(players[0], QStringLiteral("Test Goader"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_NE(goader, nullptr);
    ASSERT_NE(bear, nullptr);

    GameEventStorage activated;
    ASSERT_EQ(activate(goader, activated), Response::RespOk);
    drawCardArrow(stackTop(), bear);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    // The next link put a counter on the goaded card, and the goad itself is on it.
    EXPECT_EQ(countersOf(bear, "P1P1"), 1);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, bear->getId());
    EXPECT_EQ(game->getEotBuffs().first().goadedBy, players[0]->getPlayerId());
}

TEST_F(RememberOtherProducersBTest, PutCounterAllRemembersWhatItPutForTheNextLink)
{
    startGame();
    Server_Card *mass = put(players[0], QStringLiteral("Test Mass Goader"));
    Server_Card *first = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *second = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(mass, nullptr);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);

    GameEventStorage activated;
    ASSERT_EQ(activate(mass, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_EQ(countersOf(first, "P1P1"), 1);
    EXPECT_EQ(countersOf(second, "P1P1"), 1);
    ASSERT_EQ(game->getEotBuffs().size(), 2); // both were remembered and goaded
    EXPECT_EQ(game->getEotBuffs()[0].goadedBy, players[0]->getPlayerId());
    EXPECT_EQ(game->getEotBuffs()[1].goadedBy, players[0]->getPlayerId());
}

TEST_F(RememberOtherProducersBTest, TriggerAmountIsNotARememberedNumber)
{
    startGame();
    Server_Card *regressor = put(players[0], QStringLiteral("Test Amount Regressor"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(regressor, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_TRUE(regressor->setCounterByType(QStringLiteral("P1P1"), 3));
    const int hand = handSize(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(regressor, activated), Response::RespOk) << refusalReason(activated).toStdString();
    drawCardArrow(stackTop(), bear);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();
    Server_Card *reflexive = stackTop();
    ASSERT_NE(reflexive, nullptr);
    EXPECT_EQ(reflexive->getOfferedEventAmount(), 3); // TriggerAmount$ still answers TriggerCount$Amount

    GameEventStorage reflexResolved;
    ASSERT_EQ(resolve(reflexive, reflexResolved), Response::RespOk) << refusalReason(reflexResolved).toStdString();
    // Remembered$Amount is the one carried card, not the trigger amount.
    EXPECT_EQ(handSize(players[0]), hand + 1);
}

TEST_F(RememberOtherProducersBTest, ExchangeLifeRemembersTheCastersOwnLoss)
{
    startGame();
    Server_Card *exchanger = put(players[0], QStringLiteral("Test Own Loss Exchanger"));
    ASSERT_NE(exchanger, nullptr);
    GameEventStorage setup;
    players[1]->changeLife(-10, setup); // 30
    const int hand = handSize(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(exchanger, activated), Response::RespOk);
    drawPlayerArrow(stackTop(), players[0]);
    drawPlayerArrow(stackTop(), players[1]);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_EQ(lifeOf(players[0]), 30);
    EXPECT_EQ(lifeOf(players[1]), 40);
    EXPECT_EQ(handSize(players[0]), hand + 10); // the caster lost 10
}

TEST_F(RememberOtherProducersBTest, ExchangeLifeOwnLossIsZeroWhenTheCasterIsNotInTheExchange)
{
    startGame();
    Server_Card *exchanger = put(players[0], QStringLiteral("Test Own Loss Exchanger"));
    ASSERT_NE(exchanger, nullptr);
    GameEventStorage setup;
    players[1]->changeLife(-10, setup); // 30
    players[2]->changeLife(-20, setup); // 20
    const int hand = handSize(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(exchanger, activated), Response::RespOk);
    drawPlayerArrow(stackTop(), players[1]);
    drawPlayerArrow(stackTop(), players[2]);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_EQ(lifeOf(players[1]), 20);
    EXPECT_EQ(lifeOf(players[2]), 30);
    EXPECT_EQ(lifeOf(players[0]), 40);
    EXPECT_EQ(handSize(players[0]), hand); // the caster lost nothing, not the first player's 10
}

TEST_F(RememberOtherProducersBTest, AddOrRemoveCounterAddProducesKnownEmptyMemory)
{
    startGame();
    Server_Card *picker = put(players[0], QStringLiteral("Test Counter Picker"));
    Server_Card *stale = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(picker, nullptr);
    ASSERT_NE(stale, nullptr);
    picker->setRemembered({stale}, {}, true); // an earlier resolve left a card on the permanent
    // One counter is less than CounterNum$ 2, so the link puts counters on instead of taking them off.
    GameEventStorage seed;
    ASSERT_EQ(activate(picker, seed, 1), Response::RespOk);
    GameEventStorage seeded;
    ASSERT_EQ(resolve(stackTop(), seeded), Response::RespOk) << refusalReason(seeded).toStdString();
    ASSERT_EQ(countersOf(picker, "CHARGE"), 1);

    GameEventStorage activated;
    ASSERT_EQ(activate(picker, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_EQ(countersOf(picker, "CHARGE"), 3);
    EXPECT_EQ(stackTop(), nullptr); // the stale remembered bear did not fire the guard
    EXPECT_FALSE(picker->getTapped());
}

TEST_F(RememberOtherProducersBTest, AddOrRemoveCounterRemovesAndRemembersThePermanent)
{
    startGame();
    Server_Card *picker = put(players[0], QStringLiteral("Test Counter Picker"));
    ASSERT_NE(picker, nullptr);
    for (int i = 0; i < 2; ++i) { // two counters: the link asks whether to add or remove
        GameEventStorage seed;
        ASSERT_EQ(activate(picker, seed, 1), Response::RespOk);
        GameEventStorage seeded;
        ASSERT_EQ(resolve(stackTop(), seeded), Response::RespOk) << refusalReason(seeded).toStdString();
    }
    ASSERT_EQ(countersOf(picker, "CHARGE"), 2);

    GameEventStorage activated;
    ASSERT_EQ(activate(picker, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(stackTop(), asked), Response::RespOk) << refusalReason(asked).toStdString();
    const Event_PromptRequest prompt = requestOf(asked);
    ASSERT_TRUE(prompt.has_prompt());
    EXPECT_EQ(prompt.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    GameEventStorage removed;
    ASSERT_EQ(answer(prompt.prompt().prompt_id(), {1}, removed), Response::RespOk) // 1: Remove
        << refusalReason(removed).toStdString();
    EXPECT_EQ(countersOf(picker, "CHARGE"), 0);

    // The remembered permanent is the artifact itself, so the reflexive trigger's condition holds and it taps.
    Server_Card *reflexive = stackTop();
    ASSERT_NE(reflexive, nullptr);
    GameEventStorage reflexResolved;
    ASSERT_EQ(resolve(reflexive, reflexResolved), Response::RespOk) << refusalReason(reflexResolved).toStdString();
    EXPECT_TRUE(picker->getTapped());
}

TEST_F(RememberOtherProducersBTest, SurveilRemembersTheCardItMovedToTheGraveyard)
{
    startGame();
    Server_Card *spell = cast(players[0], QStringLiteral("Test Surveiller"));
    ASSERT_NE(spell, nullptr);
    Server_Card *top = zone(players[0], ZoneNames::DECK)->getCards().first();
    GameEventStorage asked;
    ASSERT_EQ(resolve(spell, asked), Response::RespOk) << refusalReason(asked).toStdString();
    const Event_PromptRequest pick = requestOf(asked);
    ASSERT_TRUE(pick.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(pick.prompt().prompt_id(), {0}, done), Response::RespOk) << refusalReason(done).toStdString();
    // The surveilled card is in the graveyard, and the next link took it from there.
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(top->getId()), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(top->getId()), nullptr);
}

TEST_F(RememberOtherProducersBTest, SurveilRemembersTheCardItKeptOnTop)
{
    startGame();
    Server_Card *spell = cast(players[0], QStringLiteral("Test Surveil Keeper"));
    ASSERT_NE(spell, nullptr);
    Server_Card *top = zone(players[0], ZoneNames::DECK)->getCards().first();
    GameEventStorage asked;
    ASSERT_EQ(resolve(spell, asked), Response::RespOk) << refusalReason(asked).toStdString();
    const Event_PromptRequest pick = requestOf(asked);
    ASSERT_TRUE(pick.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(pick.prompt().prompt_id(), {}, done), Response::RespOk) << refusalReason(done).toStdString();
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(top->getId()), nullptr);
}

TEST_F(RememberOtherProducersBTest, ImmediateTriggerCarriesTheSVarAmount)
{
    startGame();
    Server_Card *rememberer = put(players[0], QStringLiteral("Test SVar Rememberer"));
    ASSERT_NE(rememberer, nullptr);
    const int hand = handSize(players[0]);

    // Roll a die (the test RNG rolls the lowest face, 1) and let the reflexive trigger carry the result.
    GameEventStorage activated;
    ASSERT_EQ(activate(rememberer, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    // The reflexive trigger is on the stack; resolving it draws the carried number of cards.
    Server_Card *reflexive = stackTop();
    ASSERT_NE(reflexive, nullptr);
    GameEventStorage reflexResolved;
    ASSERT_EQ(resolve(reflexive, reflexResolved), Response::RespOk) << refusalReason(reflexResolved).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 1);
}

} // namespace
