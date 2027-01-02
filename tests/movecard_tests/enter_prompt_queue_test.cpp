/** @file enter_prompt_queue_test.cpp
 *  @brief The questions permanents ask as they enter the battlefield wait in one queue. They are asked one at a
 *         time, the active player's first and then in turn order (CR 616.1); a card's enters triggers wait for its
 *         answer and fire once; a question nobody answers has a fixed outcome. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/game_state_rules.h"
#include "game/game_state_snapshot.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mutators.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "game/undo_entries.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using ScriptedServer = movecard_test::PromptTimeoutScriptedServer<5>;

const char *kScripts[][2] = {
    {"raise", "Name:Test Raise\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
              "Battlefield | TargetMin$ 1 | TargetMax$ 3 | ValidTgts$ Creature,Land,Enchantment\n"},
    {"mirror", "Name:Test Mirror\nManaCost:U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature\n"},
    {"shock",
     "Name:Test Shock\nManaCost:no cost\nTypes:Land Island Swamp\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | ReplacementResult$ "
     "Updated | Description$ As CARDNAME enters, you may pay 2 life. If you don't, it enters tapped.\n"
     "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You\n"},
    {"chooser", "Name:Test Chooser\nManaCost:2\nTypes:Creature Golem\nPT:1/1\n"
                "K:ETBReplacement:Other:ChooseColor\nSVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
                "TrigGain | TriggerDescription$ enters\nSVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"painted",
     "Name:Test Painted\nManaCost:no cost\nTypes:Land\n"
     "K:ETBReplacement:Other:ChooseColor\nSVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | ReplacementResult$ "
     "Updated | Description$ As CARDNAME enters, you may pay 2 life. If you don't, it enters tapped.\n"
     "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You\n"},
    {"clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"},
    {"devourer", "Name:Test Devourer\nManaCost:3 R\nTypes:Creature Dragon\nPT:1/1\nK:Devour:2\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature,Land | "
                "TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ any\n"
                "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"saga", "Name:Test Saga\nManaCost:2\nTypes:Enchantment Saga\nK:Chapter:3:DBOne,DBTwo,DBThree\n"
             "SVar:DBOne:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
             "SVar:DBTwo:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"
             "SVar:DBThree:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"season", "Name:Test Season\nManaCost:4 G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
               "ReplaceWith$ DoubleCounters | Description$ twice\n"
               "SVar:DoubleCounters:DB$ ReplaceCounter | Amount$ Y\n"
               "SVar:Y:ReplaceCount$CounterNum/Twice\n"},
    {"siege", "Name:Test Siege\nManaCost:1 U R\nTypes:Enchantment\nK:ETBReplacement:Other:SiegeChoice\n"
              "SVar:SiegeChoice:DB$ GenericChoice | Choices$ North,South | Defined$ You | SetChosenMode$ True | "
              "ShowChoice$ ExceptSelf\nSVar:North:DB$ Nothing | SpellDescription$ North\n"
              "SVar:South:DB$ Nothing | SpellDescription$ South\n"},
    {"boon", "Name:Test Boon\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 2 | Optional$ True\n"},
    {"morphchoice",
     "Name:Test Morph Choice\nManaCost:1 G\nTypes:Creature Shapeshifter\nPT:*/*\nK:Morph:1 G\n"
     "R:Event$ TurnFaceUp | ValidCard$ Card.Self | ActiveZones$ Battlefield | Layer$ Copy | Secondary$ True | "
     "ReplaceWith$ MorphChoice | Description$ As CARDNAME is turned face up, it becomes your choice of 5/1 or 1/5.\n"
     "SVar:MorphChoice:DB$ GenericChoice | Defined$ You | Choices$ BigTough,BigPower\n"
     "SVar:BigPower:DB$ Clone | Defined$ Self | SetPower$ 5 | SetToughness$ 1 | SpellDescription$ CARDNAME is 5/1\n"
     "SVar:BigTough:DB$ Clone | Defined$ Self | SetPower$ 1 | SetToughness$ 5 | SpellDescription$ CARDNAME is 1/5\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString name = QString(script[1]).section('\n', 0, 0).mid(5);
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EnterPromptQueueTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    QList<int> closedReasons; ///< how the questions the last command closed ended

    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    static QList<Server_Card *> cards(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards();
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> library = deck->getCards();
        for (int i = 0; i < library.size(); ++i) {
            if (library[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, player->getZones().value(zone), 0, 0), Response::RespOk);
                return library[i];
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts players[0]'s @p spellName on the stack and targets @p targets where they are.
    Server_Card *aim(const char *spellName, const QList<Server_Card *> &targets)
    {
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        for (const Server_Card *target : targets) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(players[0]->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrow.set_target_zone(target->getZone()->getName().toStdString());
            arrow.set_target_card_id(target->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        }
        return spell;
    }

    Response::ResponseCode send(const GameCommand &command, int player = 0)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode result = players[player]->processGameCommand(command, rc, ges);
        closedReasons.clear();
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptClosed::ext)) {
                closedReasons.append(event.GetExtension(Event_PromptClosed::ext).reason());
            }
        }
        return result;
    }

    /// Moves a batch of cards by hand, as a multi-card drag does.
    void dragBatch(const QList<Server_Card *> &batchCards, const char *toZone)
    {
        if (batchCards.isEmpty()) {
            return;
        }
        const int player = batchCards.first()->getZone()->getPlayer()->getPlayerId();
        const QString startZone = batchCards.first()->getZone()->getName();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player);
        cmd->set_start_zone(startZone.toStdString());
        cmd->set_target_player_id(player);
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        for (Server_Card *card : batchCards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        ASSERT_EQ(send(command, player), Response::RespOk);
    }

    /// Moves a card by hand, as a client's drag does.
    void drag(Server_Card *card, const char *toZone)
    {
        const int player = card->getZone()->getPlayer()->getPlayerId();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player);
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player);
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ASSERT_EQ(send(command, player), Response::RespOk);
    }

    /// Who is asked now, or -1 without a question.
    int asked() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->responderId : -1;
    }

    void cancel()
    {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(game->getPendingResolve()->promptId);
        cmd->set_cancel(true);
        ASSERT_EQ(send(command, asked()), Response::RespOk);
    }

    void letItTimeOut()
    {
        const int promptId = game->getPendingResolve()->promptId;
        for (int i = 0; i < 10 && game->getPendingResolve() && game->getPendingResolve()->promptId == promptId; ++i) {
            QMetaObject::invokeMethod(game, "pingClockTimeout", Qt::DirectConnection);
        }
    }

    void setLife(Server_Player *player, int life)
    {
        GameEventStorage ges;
        QList<ResolveUndoStep> steps;
        mutators::changeLife(player, ges, life - player->getLifeTotal(), &steps);
        ASSERT_EQ(player->getLifeTotal(), life);
    }

    static int lore(const Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("lore")), 0);
    }

    void resolve(const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ASSERT_EQ(send(command), Response::RespOk);
    }

    /// Answers the open question with the options labelled @p labels (none: decline).
    void answer(const QStringList &labels)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        QSet<int> used;
        for (const QString &label : labels) {
            bool found = false;
            for (int i = 0; i < pending->spec.options.size() && !found; ++i) {
                if (pending->spec.options[i].label == label && !used.contains(i)) {
                    cmd->add_option(i);
                    used.insert(i);
                    found = true;
                }
            }
            EXPECT_TRUE(found) << label.toStdString();
        }
        ASSERT_EQ(send(command, asked()), Response::RespOk);
    }

    QStringList optionLabels() const
    {
        QStringList labels;
        if (const PendingResolve *pending = game->getPendingResolve()) {
            for (const PromptOption &option : pending->spec.options) {
                labels.append(option.label);
            }
        }
        labels.sort();
        return labels;
    }

    void undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(command), Response::RespOk);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> found;
        for (Server_Card *card : cards(player, ZoneNames::STACK)) {
            if (card->isOfferedTrigger()) {
                found.append(card);
            }
        }
        return found;
    }

    /// How many triggers @p player's offers stand for (identical ones from one event share a token).
    static int memberCount(Server_Player *player)
    {
        int members = 0;
        for (const Server_Card *offer : offers(player)) {
            members += offer->getOfferCount();
        }
        return members;
    }

    static int plusCounters(const Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("P1P1")), 0);
    }

    static Server_Card *token(Server_Player *player)
    {
        for (Server_Card *card : cards(player, ZoneNames::TABLE)) {
            if (card->getDestroyOnZoneChange()) {
                return card;
            }
        }
        return nullptr;
    }
};

} // namespace

TEST_F(EnterPromptQueueTest, TwoPayLifeLandsEnteringTogetherWithLifeForOnlyOne)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Shock", ZoneNames::GRAVE);
    Server_Card *second = put(players[0], "Test Shock", ZoneNames::GRAVE);
    setLife(players[0], 3);
    resolve(aim("Test Raise", {first, second}));
    EXPECT_TRUE(offers(players[2]).isEmpty()) << "neither has finished entering";
    answer({"Pay 2 life"});
    EXPECT_EQ(players[0]->getLifeTotal(), 1);
    EXPECT_EQ(asked(), -1) << "1 life does not pay for the second";
    EXPECT_NE(first->getTapped(), second->getTapped()) << "one was paid for, the other entered tapped";
    EXPECT_EQ(memberCount(players[2]), 2) << "each land entered once";
}

TEST_F(EnterPromptQueueTest, QuestionsOfSeveralPlayersAreAskedInTurnOrder)
{
    startGame();
    game->turn().setActivePlayer(1);
    Server_Card *lands[3];
    for (int i = 0; i < 3; ++i) {
        lands[i] = put(players[i], "Test Shock", ZoneNames::GRAVE);
    }
    resolve(aim("Test Raise", {lands[0], lands[1], lands[2]}));
    for (const int player : {1, 2, 0}) {
        ASSERT_EQ(asked(), player);
        EXPECT_TRUE(cards(players[player], ZoneNames::TABLE).isEmpty());
        answer({"Enter tapped"});
    }
    for (const int player : {1, 2, 0}) {
        EXPECT_TRUE(lands[player]->getTapped());
    }
    EXPECT_EQ(asked(), -1);
}

TEST_F(EnterPromptQueueTest, EveryKindOfQuestionOfOneBatchIsAsked)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::GRAVE);
    Server_Card *chooser = put(players[0], "Test Chooser", ZoneNames::GRAVE);
    Server_Card *devourer = put(players[0], "Test Devourer", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {clone, chooser, devourer}));
    QSet<QString> askedPrompts;
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << i;
        const PendingResolve open = *game->getPendingResolve();
        askedPrompts.insert(open.spec.text);
        answer({open.spec.options.first().label});
    }
    EXPECT_EQ(askedPrompts.size(), 3);
    EXPECT_EQ(asked(), -1);
    EXPECT_FALSE(clone->getCopyOf().isEmpty());
    EXPECT_EQ(plusCounters(devourer), 2);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the Chooser's own trigger";
}

TEST_F(EnterPromptQueueTest, AChoosersOwnEntersTriggerFiresOnceAfterTheAnswer)
{
    startGame();
    Server_Card *chooser = put(players[0], "Test Chooser", ZoneNames::HAND);
    drag(chooser, ZoneNames::TABLE);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(chooser)) << "the move happens first";
    ASSERT_EQ(asked(), 0);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "it has not finished entering";
    answer({game->getPendingResolve()->spec.options.first().label});
    EXPECT_EQ(offers(players[0]).size(), 1);

    undo();
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the trigger goes with the choice";
}

TEST_F(EnterPromptQueueTest, AnotherPlayersWatcherWaitsForTheAnswer)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *chooser = put(players[0], "Test Chooser", ZoneNames::HAND);
    drag(chooser, ZoneNames::TABLE);
    EXPECT_TRUE(offers(players[2]).isEmpty());
    drag(put(players[1], "Test Bear", ZoneNames::HAND), ZoneNames::GRAVE); // an unrelated command changes nothing
    ASSERT_EQ(asked(), 0);
    EXPECT_TRUE(offers(players[2]).isEmpty());
    answer({game->getPendingResolve()->spec.options.first().label});
    EXPECT_EQ(offers(players[2]).size(), 1);
    drag(put(players[1], "Test Bear", ZoneNames::HAND), ZoneNames::GRAVE);
    EXPECT_EQ(offers(players[2]).size(), 1) << "once";
}

TEST_F(EnterPromptQueueTest, ALandsEntersTriggerWaitsUntilItIsTappedOrPaidFor)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    drag(put(players[0], "Test Shock", ZoneNames::HAND), ZoneNames::TABLE);
    ASSERT_EQ(asked(), 0);
    EXPECT_TRUE(offers(players[2]).isEmpty());
    answer({"Pay 2 life"});
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    EXPECT_EQ(offers(players[2]).size(), 1);
    undo();
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_TRUE(offers(players[2]).isEmpty());
}

TEST_F(EnterPromptQueueTest, ATokenCopyOfAChooserIsAsked)
{
    startGame();
    resolve(aim("Test Mirror", {put(players[1], "Test Chooser", ZoneNames::TABLE)}));
    Server_Card *copy = token(players[0]);
    ASSERT_NE(copy, nullptr);
    ASSERT_EQ(asked(), 0);
    EXPECT_EQ(game->getPendingResolve()->cardId, copy->getId());
    EXPECT_TRUE(offers(players[0]).isEmpty());
    answer({game->getPendingResolve()->spec.options.first().label});
    EXPECT_EQ(offers(players[0]).size(), 1);

    undo(); // the choice
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_NE(token(players[0]), nullptr);
    undo(); // the copy
    EXPECT_EQ(token(players[0]), nullptr);
    EXPECT_EQ(asked(), -1);
}

TEST_F(EnterPromptQueueTest, ATokenCopyOfACloneMayCopySomethingElse)
{
    startGame();
    put(players[2], "Test Bear", ZoneNames::TABLE);
    resolve(aim("Test Mirror", {put(players[1], "Test Clone", ZoneNames::TABLE)}));
    Server_Card *copy = token(players[0]);
    ASSERT_NE(copy, nullptr);
    ASSERT_EQ(asked(), 0);
    answer({"Test Bear"});
    ASSERT_EQ(token(players[0]), copy);
    EXPECT_EQ(copy->getCopyOf(), QString("Test Bear"));
    undo();
    EXPECT_EQ(copy->getCopyOf(), QString("Test Clone"));
}

TEST_F(EnterPromptQueueTest, CancellingAChoiceStillFiresTheTriggersOnce)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    drag(put(players[0], "Test Chooser", ZoneNames::HAND), ZoneNames::TABLE);
    cancel();
    EXPECT_EQ(asked(), -1);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[2]).size(), 1);
    drag(put(players[1], "Test Bear", ZoneNames::HAND), ZoneNames::GRAVE);
    EXPECT_EQ(asked(), -1) << "it is not asked again";
    EXPECT_EQ(offers(players[2]).size(), 1);
}

TEST_F(EnterPromptQueueTest, ACancelledPayLifeQuestionTapsTheLandAndAsksTheNext)
{
    startGame();
    Server_Card *first = put(players[0], "Test Shock", ZoneNames::GRAVE);
    Server_Card *second = put(players[0], "Test Shock", ZoneNames::GRAVE);
    drag(first, ZoneNames::TABLE);
    drag(second, ZoneNames::TABLE);
    ASSERT_EQ(asked(), 0);
    cancel();
    EXPECT_TRUE(first->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    ASSERT_EQ(asked(), 0);
    answer({"Pay 2 life"});
    EXPECT_FALSE(second->getTapped());
}

TEST_F(EnterPromptQueueTest, ATimeoutHasTheSameOutcome)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *land = put(players[0], "Test Shock", ZoneNames::GRAVE);
    Server_Card *chooser = put(players[0], "Test Chooser", ZoneNames::GRAVE);
    drag(land, ZoneNames::TABLE);
    drag(chooser, ZoneNames::TABLE);
    ASSERT_EQ(asked(), 0);
    letItTimeOut();
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(offers(players[2]).size(), 1);
    ASSERT_EQ(asked(), 0);
    letItTimeOut();
    EXPECT_EQ(asked(), -1);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[2]).size(), 2);
}

TEST_F(EnterPromptQueueTest, WhenTheAskedPlayerConcedesTheNextIsAsked)
{
    startGame();
    game->turn().setActivePlayer(1);
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *first = put(players[1], "Test Shock", ZoneNames::GRAVE);
    Server_Card *second = put(players[2], "Test Shock", ZoneNames::GRAVE);
    drag(first, ZoneNames::TABLE);
    drag(second, ZoneNames::TABLE);
    ASSERT_EQ(asked(), 1);
    GameCommand command;
    command.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(send(command, 1), Response::RespOk);
    ASSERT_EQ(asked(), 2);
    answer({"Enter tapped"});
    EXPECT_TRUE(second->getTapped());
    EXPECT_EQ(offers(players[2]).size(), 2) << "both lands entered";
    EXPECT_EQ(asked(), -1);
}

TEST_F(EnterPromptQueueTest, WhenTheAskedPlayerLeavesTheNextIsAsked)
{
    startGame();
    game->turn().setActivePlayer(1);
    Server_Card *first = put(players[1], "Test Shock", ZoneNames::GRAVE);
    Server_Card *second = put(players[2], "Test Shock", ZoneNames::GRAVE);
    Server_Card *third = put(players[0], "Test Chooser", ZoneNames::GRAVE);
    drag(first, ZoneNames::TABLE);
    drag(second, ZoneNames::TABLE);
    drag(third, ZoneNames::TABLE);
    ASSERT_EQ(asked(), 1);
    game->removeParticipant(players[1], Event_Leave::OTHER);
    ASSERT_EQ(asked(), 2);
    answer({"Enter tapped"});
    ASSERT_EQ(asked(), 0);
    answer({game->getPendingResolve()->spec.options.first().label});
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(EnterPromptQueueTest, ACardMovedAwayBeforeItsAnswerStillEntered)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *chooser = put(players[0], "Test Chooser", ZoneNames::HAND);
    drag(chooser, ZoneNames::TABLE);
    ASSERT_EQ(asked(), 0);
    drag(chooser, ZoneNames::EXILE);
    EXPECT_EQ(asked(), -1) << "nothing is left to choose for";
    EXPECT_EQ(offers(players[2]).size(), 1) << "it entered all the same";
    EXPECT_EQ(offers(players[0]).size(), 1) << "its own trigger too";
    drag(put(players[1], "Test Bear", ZoneNames::HAND), ZoneNames::GRAVE);
    EXPECT_EQ(offers(players[2]).size(), 1);
}

TEST_F(EnterPromptQueueTest, ACardMovedAwayAndBackIsANewObjectAndAskedAgain)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *chooser = put(players[0], "Test Chooser", ZoneNames::HAND);
    drag(chooser, ZoneNames::TABLE);
    const int firstPrompt = game->getPendingResolve()->promptId;
    drag(chooser, ZoneNames::EXILE);
    drag(chooser, ZoneNames::TABLE);
    ASSERT_EQ(asked(), 0);
    EXPECT_NE(game->getPendingResolve()->promptId, firstPrompt);
    answer({game->getPendingResolve()->spec.options.first().label});
    EXPECT_EQ(offers(players[2]).size(), 2) << "it entered twice";
    EXPECT_EQ(offers(players[0]).size(), 2) << "its own trigger too";
}

TEST_F(EnterPromptQueueTest, AWaitingCardMovedAwayIsNotAskedAboutLater)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Shock", ZoneNames::GRAVE);
    Server_Card *second = put(players[0], "Test Shock", ZoneNames::GRAVE);
    dragBatch({first, second}, ZoneNames::TABLE);
    ASSERT_EQ(asked(), 0);
    drag(second, ZoneNames::EXILE);
    EXPECT_EQ(offers(players[2]).size(), 1) << "it entered, and nothing holds its event any more";
    answer({"Enter tapped"});
    EXPECT_EQ(asked(), -1);
    EXPECT_EQ(offers(players[2]).size(), 2);
}

TEST_F(EnterPromptQueueTest, ASagaUnderACounterDoublerStartsWithTwoLoreCountersAndBothChapters)
{
    startGame();
    put(players[0], "Test Season", ZoneNames::TABLE);
    Server_Card *saga = put(players[0], "Test Saga", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {saga}));
    EXPECT_EQ(lore(saga), 2);
    EXPECT_EQ(offers(players[0]).size(), 2);
    undo();
    EXPECT_TRUE(cards(players[0], ZoneNames::GRAVE).contains(saga));
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(EnterPromptQueueTest, ADoublerEnteringWithTheSagaDoesNotDoubleIts)
{
    startGame();
    Server_Card *season = put(players[0], "Test Season", ZoneNames::GRAVE);
    Server_Card *saga = put(players[0], "Test Saga", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {season, saga}));
    EXPECT_EQ(lore(saga), 1);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(EnterPromptQueueTest, UndoWhileTheQuestionsWaitTakesBackTheWholeBatchAndTheQuestions)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *land = put(players[0], "Test Shock", ZoneNames::GRAVE);
    Server_Card *chooser = put(players[1], "Test Chooser", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {land, chooser}));
    ASSERT_EQ(asked(), 1);
    EXPECT_FALSE(game->hasResolveHistory()) << "pre-move prompts move nothing before final answer";
    EXPECT_TRUE(cards(players[0], ZoneNames::GRAVE).contains(land));
    EXPECT_TRUE(cards(players[1], ZoneNames::GRAVE).contains(chooser));
    answer({game->getPendingResolve()->spec.options.first().label});
    ASSERT_EQ(asked(), 0);
    answer({"Enter tapped"});
    EXPECT_EQ(asked(), -1);
    EXPECT_EQ(memberCount(players[2]), 2);
    undo();
    EXPECT_TRUE(cards(players[0], ZoneNames::GRAVE).contains(land));
    EXPECT_TRUE(cards(players[1], ZoneNames::GRAVE).contains(chooser));
    for (Server_Player *player : players) {
        EXPECT_TRUE(offers(player).isEmpty()) << "what was undone never entered";
    }
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(EnterPromptQueueTest, ADeclinedAnswersTriggersAreWithdrawnWithTheResolveThatPutTheCardThere)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *land = put(players[0], "Test Shock", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {land}));
    answer({"Enter tapped"});
    EXPECT_EQ(offers(players[2]).size(), 1);
    undo();
    EXPECT_TRUE(cards(players[0], ZoneNames::GRAVE).contains(land));
    EXPECT_TRUE(offers(players[2]).isEmpty());
}

// A concession clears the history between two questions about one card. The second answer finds no record to
// join, so its change gets an entry of its own.
TEST_F(EnterPromptQueueTest, AnAnswerWhoseRecordIsGoneMakesItsOwnEntry)
{
    startGame();
    Server_Card *land = put(players[0], "Test Painted", ZoneNames::HAND);
    drag(land, ZoneNames::TABLE);
    ASSERT_EQ(asked(), 0);
    answer({optionLabels().first()}); // the colour
    ASSERT_EQ(asked(), 0) << "the life is asked next";
    undoentries::forgetHistory(game);
    ASSERT_FALSE(game->hasUndoEntries());
    cancel();
    EXPECT_EQ(asked(), -1);
    ASSERT_TRUE(land->getTapped());
    ASSERT_TRUE(game->hasUndoEntries());
    undo();
    EXPECT_FALSE(land->getTapped());
}

// The question a resolve asked is about the spell on the stack. Moving that spell off by hand ends it, and the
// permanent is asked what a card moved from the hand is asked.
TEST_F(EnterPromptQueueTest, DraggingAWaitingPermanentSpellToTheBattlefieldAsksItsEnterQuestion)
{
    startGame();
    Server_Card *siege = put(players[0], "Test Siege", ZoneNames::STACK);
    resolve(siege);
    ASSERT_EQ(asked(), 0);
    ASSERT_TRUE(cards(players[0], ZoneNames::STACK).contains(siege)) << "the resolve waits for the answer";
    const int resolveQuestion = game->getPendingResolve()->promptId;

    drag(siege, ZoneNames::TABLE);
    EXPECT_EQ(closedReasons, QList<int>{Event_PromptClosed::STALE});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_NE(game->getPendingResolve()->promptId, resolveQuestion);
    EXPECT_TRUE(game->getPendingResolve()->enterCopy);
    EXPECT_EQ(game->getPendingResolve()->cardId, siege->getId());
    answer({"South"});
    EXPECT_EQ(asked(), -1);
    EXPECT_EQ(siege->getChosenMode(), QString("South"));
}

TEST_F(EnterPromptQueueTest, MovingAWaitingSpellOffTheStackEndsItsQuestion)
{
    startGame();
    for (const char *zone : {ZoneNames::HAND, ZoneNames::GRAVE, ZoneNames::EXILE}) {
        Server_Card *siege = put(players[0], "Test Siege", ZoneNames::STACK);
        resolve(siege);
        ASSERT_EQ(asked(), 0) << zone;
        drag(siege, zone);
        EXPECT_EQ(closedReasons, QList<int>{Event_PromptClosed::STALE}) << zone;
        EXPECT_EQ(asked(), -1) << zone;
        drag(siege, ZoneNames::DECK);
    }
    Server_Card *boon = put(players[0], "Test Boon", ZoneNames::STACK);
    resolve(boon);
    ASSERT_EQ(asked(), 0);
    drag(boon, ZoneNames::GRAVE);
    EXPECT_EQ(asked(), -1);
    EXPECT_FALSE(game->stepsWaitOnPlayer());
}

TEST_F(EnterPromptQueueTest, MovingAnotherCardLeavesTheWaitingSpellsQuestionOpen)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    Server_Card *siege = put(players[0], "Test Siege", ZoneNames::STACK);
    resolve(siege);
    ASSERT_EQ(asked(), 0);
    const int question = game->getPendingResolve()->promptId;
    drag(bear, ZoneNames::GRAVE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->promptId, question);
    answer({"South"});
    EXPECT_TRUE(cards(players[0], ZoneNames::TABLE).contains(siege));
    EXPECT_EQ(siege->getChosenMode(), QString("South"));
}

// #4644: queued TurnUpEntry items in EnterPromptQueue::turnUps are detected by GameStateDelta::diff and restored.
TEST_F(EnterPromptQueueTest, TurnUpEntrySurvivesSnapshotDiffRoundTrip)
{
    startGame();
    Server_Card *first = put(players[0], "Test Morph Choice", ZoneNames::TABLE);
    Server_Card *second = put(players[0], "Test Morph Choice", ZoneNames::TABLE);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(first, second);

    const gamestate::GameStateSnapshot emptySnap = gamestate::GameStateSnapshot::capture(game);
    ASSERT_TRUE(game->getEnterPrompts().holdTurnUp(game, first, true));
    EXPECT_TRUE(game->getEnterPrompts().hasPendingTurnUp(first));
    const gamestate::GameStateSnapshot oneSnap = gamestate::GameStateSnapshot::capture(game);
    EXPECT_FALSE(emptySnap.sameAs(oneSnap));
    const gamestate::GameStateDelta diffEmptyToOne = gamestate::GameStateDelta::diff(emptySnap, oneSnap);
    ASSERT_FALSE(diffEmptyToOne.isEmpty());
    ASSERT_TRUE(diffEmptyToOne.rules && diffEmptyToOne.rules->prompts);

    // Queue a second entry while turnUps is already non-empty: diff must still catch the change.
    ASSERT_TRUE(game->getEnterPrompts().holdTurnUp(game, second, true));
    const gamestate::GameStateSnapshot twoSnap = gamestate::GameStateSnapshot::capture(game);
    EXPECT_FALSE(oneSnap.sameAs(twoSnap));
    const gamestate::GameStateDelta diffOneToTwo = gamestate::GameStateDelta::diff(oneSnap, twoSnap);
    ASSERT_FALSE(diffOneToTwo.isEmpty());
    ASSERT_TRUE(diffOneToTwo.rules && diffOneToTwo.rules->prompts);

    // Round-trip back to one entry, then back to empty, then forward to two entries.
    ASSERT_TRUE(diffOneToTwo.apply(game));
    EXPECT_TRUE(game->getEnterPrompts().hasPendingTurnUp(first));
    EXPECT_FALSE(game->getEnterPrompts().hasPendingTurnUp(second));
    // sameEnterQueue intentionally compares non-empty queues as unequal, so diffs always preserve them.
    EXPECT_FALSE(oneSnap.sameAs(gamestate::GameStateSnapshot::capture(game)));

    ASSERT_TRUE(diffEmptyToOne.apply(game));
    EXPECT_FALSE(game->getEnterPrompts().hasPendingTurnUp(first));
    EXPECT_FALSE(game->getEnterPrompts().hasPendingTurnUp(second));
    EXPECT_TRUE(emptySnap.sameAs(gamestate::GameStateSnapshot::capture(game)));

    ASSERT_TRUE(twoSnap.restore(game));
    EXPECT_TRUE(game->getEnterPrompts().hasPendingTurnUp(first));
    EXPECT_TRUE(game->getEnterPrompts().hasPendingTurnUp(second));
}
