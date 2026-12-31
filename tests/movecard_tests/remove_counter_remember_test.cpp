/** @file remove_counter_remember_test.cpp
 *  @brief `RemoveCounter | RememberRemoved$ True`: the count of counters taken off is remembered for the later
 *         links of the resolve (`Remembered$Amount`), and the whole resolve undoes. Made-up cards.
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The global `RNG_Abstract *rng` is defined once in movecard_rng.cpp (movecard_rng_obj), not here.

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
    {"cultist", "Name:Test Cultist\nManaCost:2 B\nTypes:Creature Eldrazi Horror\nPT:1/3\n"
                "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigRemove\n"
                "SVar:TrigRemove:DB$ RemoveCounter | ValidTgts$ Permanent,Opponent | TargetMin$ 0 | TargetMax$ 1 | "
                "Defined$ Targeted | CounterType$ All | CounterNum$ All | RememberAmount$ True | SubAbility$ DBEffect\n"
                "SVar:X:Count$RememberedNumber\n"
                "SVar:DBEffect:DB$ Effect | StaticAbilities$ ReduceCost | ForgetOnCast$ Card.YouCtrl | "
                "SetChosenNumber$ X | ConditionCheckSVar$ X | SubAbility$ DBCleanup\n"
                "SVar:ReduceCost:Mode$ ReduceCost | Type$ Spell | Activator$ You | Amount$ Count$ChosenNumber\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"gem", "Name:Test Gem\nManaCost:5\nTypes:Artifact\n"},
    {"remover",
     "Name:Test Remover\nManaCost:2\nTypes:Creature Test\nPT:2/2\n"
     "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberRemoved$ True | "
     "SubAbility$ DBDraw\n"
     "A:AB$ RemoveCounter | Cost$ 0 | CounterType$ P1P1 | CounterNum$ All | RememberRemoved$ True | "
     "SubAbility$ DBDraw\n"
     "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | RememberRemoved$ True | "
     "SubAbility$ DBDraw\n"
     "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ Any | CounterNum$ 2 | RememberRemoved$ True | "
     "SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X | SubAbility$ DBClean\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Remembered$Amount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Remover", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Cultist", "main");
        deck.addCard("Test Gem", "main");
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RemoveCounterRememberTest : public ::testing::Test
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    Response::ResponseCode activate(Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode tryActivate(Server_Card *card, int index = 0)
    {
        GameEventStorage ges;
        return activate(card, index, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    void finish(Server_Card *token)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(players[0], cmd.card_id(), ges);
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }

    // ---- Cultist: a cast trigger that takes every counter off a target and discounts the next spell ----

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Moves a card called @p name from library or hand to @p to outside any command (so no cast trigger is offered).
    Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's cast: Command_MoveCard hand -> stack, which offers the card's cast triggers.
    Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(player, command), Response::RespOk);
        return card;
    }

    Server_Card *offer(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// An arrow from the offered trigger to a permanent, or (null card) to a player.
    Response::ResponseCode aim(Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(ZoneNames::TABLE);
            cmd->set_target_card_id(target->getId());
        }
        return send(players[0], command);
    }

    Response::ResponseCode resolveOffer(Server_Card *trigger)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(trigger->getId());
        return send(players[0], command);
    }

    Response::ResponseCode undoCmd()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(players[0], command);
    }

    std::string priced(Server_Card *spell)
    {
        GameEventStorage ges;
        ResponseContainer rc(0);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(true);
        EXPECT_EQ(players[0]->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? response->cost() : "<none>";
    }

    int poison(Server_Player *player)
    {
        return player->getCounters().value(player->getPoisonCounterId())->getCount();
    }
};

TEST_F(RemoveCounterRememberTest, RemovedCountDrawsAndTheWholeResolveUndoes)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Remover"));
    ASSERT_TRUE(card->setCounterByType(QStringLiteral("+1/+1"), 3));
    const int plus = card->counterIdForType(QStringLiteral("+1/+1"));
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(tryActivate(card, 1), Response::RespOk);
    finish(stackTop());
    EXPECT_EQ(card->getCounter(plus), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 3);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(card->getCounter(plus), 3);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(RemoveCounterRememberTest, NothingToRemoveRemembersZeroAndResolvesCleanly)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Remover"));
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(tryActivate(card, 1), Response::RespOk);
    finish(stackTop());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(RemoveCounterRememberTest, FixedAmountRemovesOneAndDraws)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Remover"));
    ASSERT_TRUE(card->setCounterByType(QStringLiteral("+1/+1"), 2));
    const int plus = card->counterIdForType(QStringLiteral("+1/+1"));
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    finish(stackTop());
    EXPECT_EQ(card->getCounter(plus), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

/// Activates ability @p index with @p have +1/+1 counters, undoes it if @p undoes, and checks counters and cards drawn.
#define EXPECT_REMOVE(index, have, left, drawn)                                                                        \
    do {                                                                                                               \
        startGame();                                                                                                   \
        Server_Card *card = put(players[0], QStringLiteral("Test Remover"));                                           \
        if ((have) > 0) {                                                                                              \
            ASSERT_TRUE(card->setCounterByType(QStringLiteral("+1/+1"), (have)));                                      \
        }                                                                                                              \
        const int plus = card->counterIdForType(QStringLiteral("+1/+1"));                                              \
        const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();                                   \
        ASSERT_EQ(tryActivate(card, (index)), Response::RespOk);                                                       \
        finish(stackTop());                                                                                            \
        EXPECT_EQ(plus < 0 ? 0 : card->getCounter(plus), (left));                                                      \
        EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + (drawn));                         \
        if ((have) > 0) {                                                                                              \
            Command_UndoResolve undo;                                                                                  \
            ResponseContainer rc(0);                                                                                   \
            GameEventStorage ges;                                                                                      \
            ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);                                    \
            EXPECT_EQ(card->getCounter(plus), (have));                                                                 \
            EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);                               \
        }                                                                                                              \
    } while (0)

TEST_F(RemoveCounterRememberTest, FixedKindTwoWithOneCounterRemovesOneAndRemembersOne)
{
    EXPECT_REMOVE(2, 1, 0, 1);
}

TEST_F(RemoveCounterRememberTest, FixedKindTwoWithNoCountersResolvesCleanlyRememberingZero)
{
    EXPECT_REMOVE(2, 0, 0, 0);
}

TEST_F(RemoveCounterRememberTest, FixedKindTwoWithThreeRemovesTwo)
{
    EXPECT_REMOVE(2, 3, 1, 2);
}

TEST_F(RemoveCounterRememberTest, AnyKindTwoWithOneCounterRemovesOne)
{
    EXPECT_REMOVE(3, 1, 0, 1);
}

TEST_F(RemoveCounterRememberTest, AnyKindTwoWithNoCountersResolvesCleanly)
{
    EXPECT_REMOVE(3, 0, 0, 0);
}

TEST_F(RemoveCounterRememberTest, AnyKindTwoWithTwoRemovesBothAndUndoes)
{
    EXPECT_REMOVE(3, 2, 0, 2);
}

TEST_F(RemoveCounterRememberTest, AnyKindTwoWithFiveRemovesTwo)
{
    EXPECT_REMOVE(3, 5, 3, 2);
}

TEST_F(RemoveCounterRememberTest, CultistTakesEveryCounterOffAPermanentAndDiscountsTheNextSpell)
{
    startGame();
    Server_Card *target = put(players[0], QStringLiteral("Test Remover"));
    ASSERT_TRUE(target->setCounterByType(QStringLiteral("+1/+1"), 3));
    const int plus = target->counterIdForType(QStringLiteral("+1/+1"));
    cast(players[0], QStringLiteral("Test Cultist"));
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(aim(trigger, players[0], target), Response::RespOk);
    ASSERT_EQ(resolveOffer(trigger), Response::RespOk);
    EXPECT_EQ(target->getCounter(plus), 0);
    Server_Card *first = place(players[0], QStringLiteral("Test Gem"), ZoneNames::STACK);
    Server_Card *second = place(players[0], QStringLiteral("Test Gem"), ZoneNames::STACK);
    EXPECT_EQ(priced(first), "2");
    EXPECT_EQ(priced(second), "5");
}

TEST_F(RemoveCounterRememberTest, CultistUndoRestoresTheCountersAndTheDiscount)
{
    startGame();
    Server_Card *target = put(players[0], QStringLiteral("Test Remover"));
    ASSERT_TRUE(target->setCounterByType(QStringLiteral("+1/+1"), 3));
    const int plus = target->counterIdForType(QStringLiteral("+1/+1"));
    cast(players[0], QStringLiteral("Test Cultist"));
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(aim(trigger, players[0], target), Response::RespOk);
    ASSERT_EQ(resolveOffer(trigger), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(undoCmd(), Response::RespOk);
    EXPECT_EQ(target->getCounter(plus), 3);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    Server_Card *gem = place(players[0], QStringLiteral("Test Gem"), ZoneNames::STACK);
    EXPECT_EQ(priced(gem), "5");
}

TEST_F(RemoveCounterRememberTest, CultistTakesAnOpponentsPoisonAndDiscountsThatMuch)
{
    startGame();
    Server_Player *foe = players[1];
    ASSERT_TRUE(foe->getCounters().value(foe->getPoisonCounterId())->setCount(2));
    cast(players[0], QStringLiteral("Test Cultist"));
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(aim(trigger, foe, nullptr), Response::RespOk);
    ASSERT_EQ(resolveOffer(trigger), Response::RespOk);
    EXPECT_EQ(poison(foe), 0);
    Server_Card *gem = place(players[0], QStringLiteral("Test Gem"), ZoneNames::STACK);
    EXPECT_EQ(priced(gem), "3");
    ASSERT_EQ(undoCmd(), Response::RespOk);
    EXPECT_EQ(poison(foe), 2);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(RemoveCounterRememberTest, CultistWithNoTargetDoesNothingAndGivesNoDiscount)
{
    startGame();
    cast(players[0], QStringLiteral("Test Cultist"));
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolveOffer(trigger), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the up-to-one target is asked for";
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    Command_PromptResponse none;
    none.set_prompt_id(game->getPendingResolve()->promptId);
    ASSERT_EQ(send(players[0],
                   [&] {
                       GameCommand c;
                       c.MutableExtension(Command_PromptResponse::ext)->CopyFrom(none);
                       return c;
                   }()),
              Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(offer(players[0]), nullptr) << "the trigger resolved with no prompt left open";
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    Server_Card *gem = place(players[0], QStringLiteral("Test Gem"), ZoneNames::STACK);
    EXPECT_EQ(priced(gem), "5");
}

TEST_F(RemoveCounterRememberTest, CultistTriggerStillDiscountsWhenTheCultistResolvedFirst)
{
    startGame();
    Server_Card *target = put(players[0], QStringLiteral("Test Remover"));
    ASSERT_TRUE(target->setCounterByType(QStringLiteral("+1/+1"), 3));
    Server_Card *cultist = cast(players[0], QStringLiteral("Test Cultist"));
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(aim(trigger, players[0], target), Response::RespOk);
    GameCommand resolveSpell;
    resolveSpell.MutableExtension(Command_ResolveCard::ext)->set_card_id(cultist->getId());
    ASSERT_EQ(send(players[0], resolveSpell), Response::RespOk);
    trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolveOffer(trigger), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    Server_Card *gem = place(players[0], QStringLiteral("Test Gem"), ZoneNames::STACK);
    EXPECT_EQ(priced(gem), "2");
}

TEST_F(RemoveCounterRememberTest, CultistDiscountOutlivesTheCultistAndNeverPaysColoured)
{
    startGame();
    Server_Card *target = put(players[0], QStringLiteral("Test Remover"));
    ASSERT_TRUE(target->setCounterByType(QStringLiteral("+1/+1"), 3));
    Server_Card *cultist = cast(players[0], QStringLiteral("Test Cultist"));
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(aim(trigger, players[0], target), Response::RespOk);
    ASSERT_EQ(resolveOffer(trigger), Response::RespOk);
    GameCommand resolveSpell;
    resolveSpell.MutableExtension(Command_ResolveCard::ext)->set_card_id(cultist->getId());
    ASSERT_EQ(send(players[0], resolveSpell), Response::RespOk);
    Server_Card *bear = place(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    EXPECT_EQ(priced(bear), "G"); // {1} less, three times over, but only the generic part
}

} // namespace
