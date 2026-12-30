/** @file train_t5a_remember_other_producers_a_test.cpp
 *  @brief `RememberAmount` on PutCounter/RemoveCounter/PutCounterAll, `RememberPumped` on Pump, and the remembered
 *         memory an Optional$ producer leaves behind. Made-up cards.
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
    {"amount_putter",
     "Name:Test Amount Putter\nManaCost:0\nTypes:Artifact\n"
     "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | RememberAmount$ True | "
     "SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X\n"
     "SVar:X:Count$RememberedNumber\n"},
    {"amount_remover",
     "Name:Test Amount Remover\nManaCost:0\nTypes:Artifact\n"
     "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberAmount$ True | "
     "SubAbility$ DBGain\n"
     "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 3\n"
     "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
     "SVar:X:Count$RememberedNumber\n"},
    {"pumper", "Name:Test Pumper\nManaCost:0\nTypes:Artifact\n"
               "A:AB$ Pump | Cost$ 0 | Defined$ Self | NumAtt$ +1 | RememberPumped$ True | SubAbility$ DBTap\n"
               "SVar:DBTap:DB$ Tap | Defined$ Remembered\n"},
    {"optional_putter",
     "Name:Test Optional Putter\nManaCost:0\nTypes:Artifact\n"
     "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberPut$ True | "
     "Optional$ True | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X\n"
     "SVar:X:Count$RememberedSize\n"},
    {"mass_putter",
     "Name:Test Mass Putter\nManaCost:0\nTypes:Artifact\n"
     "A:AB$ PutCounterAll | Cost$ 0 | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
     "RememberAmount$ True | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionCheckSVar$ X | ConditionSVarCompare$ GE2\n"
     "SVar:X:Count$RememberedNumber\n"},
    {"controller", "Name:Test Controller\nManaCost:0\nTypes:Artifact\n"
                   "A:AB$ GainControl | Cost$ 0 | Defined$ Self | ValidTgts$ Opponent | LoseControl$ EOT | "
                   "RememberControlled$ True | SubAbility$ DBDraw\n"
                   "SVar:DBDraw:DB$ Draw | NumCards$ X\n"
                   "SVar:X:Count$RememberedSize\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Amount Putter", "Test Amount Remover", "Test Pumper", "Test Optional Putter",
                             "Test Mass Putter", "Test Controller", "Test Bear"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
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

class RememberOtherProducersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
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

    /// Draws an arrow from @p from (on the stack) to a player (no target zone: the target is the player itself).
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

    Response::ResponseCode answer(Command_PromptResponse reply, GameEventStorage &ges)
    {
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

TEST_F(RememberOtherProducersTest, PutCounterRemembersTheAmountForTheNextLink)
{
    startGame();
    Server_Card *putter = put(players[0], QStringLiteral("Test Amount Putter"));
    ASSERT_NE(putter, nullptr);
    const int hand = handSize(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(putter, activated), Response::RespOk);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);
    EXPECT_TRUE(token->isOfferedAbility());
    GameEventStorage resolved;
    ASSERT_EQ(resolve(token, resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_EQ(countersOf(putter, "P1P1"), 2);
    EXPECT_EQ(handSize(players[0]), hand + 2); // Count$RememberedNumber was 2
}

TEST_F(RememberOtherProducersTest, UndoRestoresTheCountersAndTheRememberedDraw)
{
    startGame();
    Server_Card *putter = put(players[0], QStringLiteral("Test Amount Putter"));
    ASSERT_NE(putter, nullptr);
    const int hand = handSize(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(putter, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();
    ASSERT_EQ(countersOf(putter, "P1P1"), 2);
    ASSERT_EQ(handSize(players[0]), hand + 2);

    // The whole resolve is one undo: the counters and the cards drawn from the remembered number go back.
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(putter, "P1P1"), 0);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(RememberOtherProducersTest, RemoveCounterRemembersTheAmountForTheNextLink)
{
    startGame();
    Server_Card *remover = put(players[0], QStringLiteral("Test Amount Remover"));
    ASSERT_NE(remover, nullptr);
    // Ability 1 puts three counters first; ability 0 removes one and remembers how many.
    GameEventStorage putActivated;
    ASSERT_EQ(activate(remover, putActivated, 1), Response::RespOk);
    GameEventStorage putResolved;
    ASSERT_EQ(resolve(stackTop(), putResolved), Response::RespOk) << refusalReason(putResolved).toStdString();
    ASSERT_EQ(countersOf(remover, "P1P1"), 3);
    const int life = lifeOf(players[0]);

    GameEventStorage activated;
    ASSERT_EQ(activate(remover, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_EQ(countersOf(remover, "P1P1"), 2); // 3 put, 1 removed
    EXPECT_EQ(lifeOf(players[0]), life + 1);   // Count$RememberedNumber was 1
}

TEST_F(RememberOtherProducersTest, PutCounterAllRemembersTheTotalAmount)
{
    startGame();
    Server_Card *mass = put(players[0], QStringLiteral("Test Mass Putter"));
    Server_Card *one = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(mass, nullptr);
    ASSERT_NE(one, nullptr);
    const int hand = handSize(players[0]);

    // One creature: one counter, so the "two or more" condition is false.
    GameEventStorage first;
    ASSERT_EQ(activate(mass, first), Response::RespOk);
    GameEventStorage resolvedOne;
    ASSERT_EQ(resolve(stackTop(), resolvedOne), Response::RespOk);
    EXPECT_EQ(countersOf(one, "P1P1"), 1);
    EXPECT_EQ(handSize(players[0]), hand);

    // Two creatures: two counters, so the draw happens.
    Server_Card *two = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(two, nullptr);
    GameEventStorage second;
    ASSERT_EQ(activate(mass, second), Response::RespOk);
    GameEventStorage resolvedTwo;
    ASSERT_EQ(resolve(stackTop(), resolvedTwo), Response::RespOk);
    EXPECT_EQ(countersOf(two, "P1P1"), 1);
    EXPECT_EQ(handSize(players[0]), hand + 1);
}

TEST_F(RememberOtherProducersTest, PumpRemembersWhatItPumped)
{
    startGame();
    Server_Card *pumper = put(players[0], QStringLiteral("Test Pumper"));
    ASSERT_NE(pumper, nullptr);
    ASSERT_FALSE(pumper->getTapped());

    GameEventStorage activated;
    ASSERT_EQ(activate(pumper, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk);

    EXPECT_TRUE(pumper->getTapped()); // DB$ Tap | Defined$ Remembered found the pumped card
}

TEST_F(RememberOtherProducersTest, GainControlRemembersWhatItTook)
{
    startGame();
    Server_Card *controller = put(players[0], QStringLiteral("Test Controller"));
    ASSERT_NE(controller, nullptr);
    const int hand = handSize(players[0]);
    // Take it with a targeted control change: the next link draws one card for the one remembered permanent.
    GameEventStorage activated;
    ASSERT_EQ(activate(controller, activated), Response::RespOk) << refusalReason(activated).toStdString();
    drawPlayerArrow(stackTop(), players[1]);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 1);
}

TEST_F(RememberOtherProducersTest, DeclinedOptionalProducerLeavesKnownEmptyMemory)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Optional Putter"));
    ASSERT_NE(card, nullptr);
    const int hand = handSize(players[0]);

    // Say no: no counter, and the remembered size is a known 0 (no draw).
    GameEventStorage activated;
    ASSERT_EQ(activate(card, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(stackTop(), asked), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(asked);
    ASSERT_TRUE(prompt.has_prompt());
    Command_PromptResponse no;
    no.set_prompt_id(prompt.prompt().prompt_id());
    no.add_option(1); // Yes, No
    GameEventStorage declined;
    ASSERT_EQ(answer(no, declined), Response::RespOk);
    EXPECT_EQ(countersOf(card, "P1P1"), 0);
    EXPECT_EQ(handSize(players[0]), hand);

    // Say yes: one counter, one card.
    GameEventStorage again;
    ASSERT_EQ(activate(card, again), Response::RespOk);
    GameEventStorage askedAgain;
    ASSERT_EQ(resolve(stackTop(), askedAgain), Response::RespOk);
    const Event_PromptRequest promptAgain = requestOf(askedAgain);
    ASSERT_TRUE(promptAgain.has_prompt());
    Command_PromptResponse yes;
    yes.set_prompt_id(promptAgain.prompt().prompt_id());
    yes.add_option(0);
    GameEventStorage accepted;
    ASSERT_EQ(answer(yes, accepted), Response::RespOk);
    EXPECT_EQ(countersOf(card, "P1P1"), 1);
    EXPECT_EQ(handSize(players[0]), hand + 1);
}

} // namespace
