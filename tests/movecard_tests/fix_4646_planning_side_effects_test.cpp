/**
 * @file fix_4646_planning_side_effects_test.cpp
 * @brief Planning a resolve must not leave anything behind when it pauses at a prompt. The trigger events
 *        (FacesDilemma, GiveGift, PayCumulativeUpkeep), the "chooses at random" chat line, the optional-cost answer
 *        (instants and permanent spells), a paid X and a lost-target bestow are only recorded when the resolve
 *        commits.
 * @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using QuietUserInterface = movecard_test::NoticeRecordingUserInterface;

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Two choices in a row: the first answer is planned while the second question is still open.
    {"twochoice", "Name:Test Two Dilemmas\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ GenericChoice | Choices$ DBGain,DBDrain | SubAbility$ DBSecond\n"
                  "SVar:DBSecond:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
                  "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                  "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    {"dilemmawatch", "Name:Test Dilemma Watch\nManaCost:1 W\nTypes:Enchantment\n"
                     "T:Mode$ FacesDilemma | ValidPlayer$ You | Execute$ TrigLife | TriggerZones$ Battlefield\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // A random Charm whose modes each ask a question afterwards.
    {"randomask", "Name:Test Random Asker\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ Charm | Choices$ ModeA,ModeB | Random$ True\n"
                  "SVar:ModeA:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
                  "SVar:ModeB:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
                  "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                  "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    // The optional-cost question, then a choice.
    {"gainask", "Name:Test Blight Asker\nManaCost:G\nTypes:Instant\n"
                "S:Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | Cost$ Blight<1> | "
                "Description$ You may blight 1.\n"
                "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBBonus\n"
                "SVar:DBBonus:DB$ GainLife | LifeAmount$ 4 | Condition$ OptionalCost | ConditionOptionalPaid$ True | "
                "SubAbility$ DBChoice\n"
                "SVar:DBChoice:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    {"giftwatch", "Name:Test Gift Watcher\nManaCost:2\nTypes:Creature Hamster Citizen\nPT:2/3\n"
                  "T:Mode$ GiveGift | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                  "SVar:TrigDraw:DB$ Draw\n"},
    // A gift spell that asks a question after the gift is given.
    {"giftask", "Name:Test Gift Asker\nManaCost:1 U\nTypes:Sorcery\nK:Gift\n"
                "SVar:GiftAbility:DB$ Draw | Defined$ Promised | NumCards$ 1\n"
                "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBChoice\n"
                "SVar:DBChoice:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    // CR 702.24a: cumulative upkeep, then a choice; paying is noted for PayCumulativeUpkeep (CR 702.24b).
    {"upkeepask",
     "Name:Test Upkeep Asker\nManaCost:1 B\nTypes:Enchantment\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigAge | "
     "TriggerDescription$ Cumulative upkeep {1}.\n"
     "SVar:TrigAge:DB$ PutCounter | Defined$ Self | CounterType$ AGE | CounterNum$ 1 | SubAbility$ DBUpkeep\n"
     "SVar:DBUpkeep:DB$ Sacrifice | Defined$ Self | UnlessCost$ 1 | UnlessPayer$ You | "
     "UnlessPerCounter$ AGE | CumulativeUpkeep$ True | SubAbility$ DBChoice\n"
     "SVar:DBChoice:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
     "T:Mode$ PayCumulativeUpkeep | ValidCard$ Card.Self | Paid$ True | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
     "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    // A trigger whose own cost has a paid X (CR 107.3), then a choice.
    {"xask", "Name:Test X Asker\nManaCost:3 W\nTypes:Artifact\n"
             "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigA\n"
             "SVar:TrigA:AB$ GainLife | Cost$ PayLife<X> | LifeAmount$ X | SubAbility$ DBChoice\n"
             "SVar:DBChoice:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
             "SVar:X:Count$xPaid\n"
             "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
             "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    // A permanent spell with an optional additional cost (CR 601.2b/f) and an enter choice asked after it.
    {"kickbear", "Name:Test Kicked Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                 "S:Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | Cost$ Blight<1> | "
                 "Description$ You may blight 1.\n"
                 "K:ETBReplacement:Other:C\n"
                 "SVar:C:DB$ ChooseEvenOdd | Defined$ You\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                 "Execute$ TrigGain\n"
                 "SVar:TrigGain:DB$ GainLife | LifeAmount$ 4 | Condition$ OptionalCost\n"},
    // CR 702.103e: a bestowed spell whose target is gone resolves as a creature; it asks an enter choice.
    {"bestowask", "Name:Test Bestow Asker\nManaCost:1 B\nTypes:Enchantment Creature Spirit\nPT:1/1\n"
                  "K:Bestow:4 B\n"
                  "K:ETBReplacement:Other:C\n"
                  "SVar:C:DB$ ChooseEvenOdd | Defined$ You\n"},
    // Fizzle tests: vanished target and Ward-countered target for GiveGift / FacesDilemma.
    {"wardbear", "Name:Test Ward Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Ward:2\n"},
    {"gifttgt", "Name:Test Gift Target\nManaCost:1 U\nTypes:Sorcery\nK:Gift\n"
                "SVar:GiftAbility:DB$ Draw | Defined$ Promised | NumCards$ 1\n"
                "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"charmtgt", "Name:Test Charm Target\nManaCost:1 B\nTypes:Sorcery\n"
                 "A:SP$ Charm | Choices$ ModeA,ModeB\n"
                 "SVar:ModeA:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"
                 "SVar:ModeB:DB$ GainLife | LifeAmount$ 3\n"},
    // #4646: post-reveal GenericChoice (REVEAL-THEN-CHOICE in resolve_segment.cpp) with multiple choosers.
    {"revealchoice", "Name:Test Reveal Dilemma\nManaCost:1 B\nTypes:Sorcery\n"
                     "A:SP$ PeekAndReveal | PeekAmount$ 1 | RememberRevealed$ True | NoPeek$ True | "
                     "SubAbility$ DBChoice\n"
                     "SVar:DBChoice:DB$ GenericChoice | Defined$ Player | Choices$ DBGain,DBDrain\n"
                     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                     "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Two Dilemmas", "Test Dilemma Watch", "Test Random Asker", "Test Blight Asker", "Test Gift Watcher",
          "Test Gift Asker", "Test Upkeep Asker", "Test X Asker", "Test Kicked Bear", "Test Bestow Asker",
          "Test Ward Bear", "Test Gift Target", "Test Charm Target", "Test Reveal Dilemma"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlanningSideEffectsTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    ResponseContainer rc{0};
    QString lastNotice;

    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()}, rc);
        if (HasFatalFailure()) {
            return;
        }
        ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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
                move.set_card_id(index);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Runs @p command through the command path (so noted events are offered) and returns the chat lines it said.
    Response::ResponseCode send(Server_Player *player, const GameCommand &command, QStringList *said = nullptr)
    {
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (said && event.HasExtension(Event_GameSay::ext)) {
                said->append(QString::fromStdString(event.GetExtension(Event_GameSay::ext).message()));
            }
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                lastNotice = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, QStringList *said = nullptr)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command, said);
    }

    /// Answers the open prompt with @p option (negative cancels it).
    Response::ResponseCode answer(Server_Player *player, int option, QStringList *said = nullptr)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (pending == nullptr) {
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        if (option < 0) {
            cmd->set_cancel(true);
        } else {
            cmd->add_option(static_cast<unsigned>(option));
        }
        return send(player, command, said);
    }

    /// Answers the open number prompt (PickAmounts) with @p amount.
    Response::ResponseCode answerAmount(Server_Player *player, int amount)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (pending == nullptr) {
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_amount(amount);
        return send(player, command);
    }

    Response::ResponseCode upkeep(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(1);
        return send(player, command);
    }

    static void floatMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        ASSERT_GE(id, 0);
        EXPECT_TRUE(player->getCounters().value(id)->setCount(amount));
    }

    /// The offered trigger of @p source on @p player's stack, or null.
    static Server_Card *offerFrom(Server_Player *player, const Server_Card *source)
    {
        for (Server_Card *offer : offers(player)) {
            if (offer->getOfferedTriggerSource() == source) {
                return offer;
            }
        }
        return nullptr;
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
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

    static int countRandom(const QStringList &said)
    {
        int n = 0;
        for (const QString &line : said) {
            n += line.contains(QStringLiteral("at random")) ? 1 : 0;
        }
        return n;
    }
};

// The first choice's dilemma is not offered while the second question is open; both are offered once it commits.
TEST_F(PlanningSideEffectsTest, ADilemmaIsNotOfferedWhileTheResolveIsPaused)
{
    startGame();
    place(players[0], "Test Dilemma Watch", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Two Dilemmas", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the first choice asks";
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the second choice asks";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the first answer is only planned, nothing was chosen yet";
    EXPECT_FALSE(game->hasPendingTriggerEvents());
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    int members = 0;
    for (const Server_Card *offer : offers(players[0])) {
        members += offer->getOfferCount();
    }
    EXPECT_EQ(members, 2) << "one dilemma per choice, each offered once";
}

// Cancelling the second question leaves no dilemma behind.
TEST_F(PlanningSideEffectsTest, CancellingLeavesNoDilemma)
{
    startGame();
    place(players[0], "Test Dilemma Watch", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Two Dilemmas", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(players[0], -1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_FALSE(game->hasPendingTriggerEvents());
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

// The random pick is announced when the resolve commits, not while its mode's question is open, and only once.
TEST_F(PlanningSideEffectsTest, TheRandomPickIsAnnouncedOnlyOnCommit)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Random Asker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    QStringList saidAtResolve;
    ASSERT_EQ(resolve(players[0], spell, &saidAtResolve), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the picked mode asks";
    EXPECT_EQ(countRandom(saidAtResolve), 0) << "nothing is said while the resolve is paused";
    QStringList saidAtAnswer;
    ASSERT_EQ(answer(players[0], 0, &saidAtAnswer), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countRandom(saidAtAnswer), 1) << "the pick is announced once, when the resolve happens";
}

// A cancelled random resolve says nothing.
TEST_F(PlanningSideEffectsTest, ACancelledRandomPickIsNotAnnounced)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Random Asker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    QStringList said;
    ASSERT_EQ(resolve(players[0], spell, &said), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(players[0], -1, &said);
    EXPECT_EQ(countRandom(said), 0);
}

// The optional-cost answer stays off the card while a later question is open, and undo takes it back off.
TEST_F(PlanningSideEffectsTest, TheOptionalCostAnswerIsNotKeptWhilePaused)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Blight Asker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "was the cost paid?";
    ASSERT_EQ(answer(players[0], 0), Response::RespOk); // paid
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the choice asks";
    EXPECT_EQ(spell->getOptionalCostPaid(), -1) << "the answer is only planned";
    ASSERT_EQ(answer(players[0], -1), Response::RespOk);
    EXPECT_EQ(spell->getOptionalCostPaid(), -1) << "cancelled: nothing changed";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);

    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 48) << "+1, +4 for the paid cost, +3";
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::GRAVE)); // leaving the stack clears the answer
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(spell->getOptionalCostPaid(), -1) << "undo restores the unanswered state";
}

// The gift is not given (no GiveGift offer) while the spell's later question is open.
TEST_F(PlanningSideEffectsTest, GiveGiftIsNotOfferedWhilePaused)
{
    startGame();
    place(players[0], "Test Gift Watcher", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Gift Asker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setGiftPromisedTo(players[1]->getPlayerId());
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the choice asks";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the gift is only planned";
    EXPECT_FALSE(game->hasPendingTriggerEvents());
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(offers(players[0]).size(), 1) << "given once the resolve commits";
}

// CR 702.24b: paying cumulative upkeep is not noted while a later question of the same resolve is open, nor after a
// cancel. It is offered once the resolve commits.
TEST_F(PlanningSideEffectsTest, PaidCumulativeUpkeepIsNotNotedWhilePaused)
{
    startGame();
    Server_Card *keeper = place(players[0], "Test Upkeep Asker", ZoneNames::TABLE);
    ASSERT_NE(keeper, nullptr);
    ASSERT_EQ(upkeep(players[0]), Response::RespOk);
    Server_Card *offer = offerFrom(players[0], keeper);
    ASSERT_NE(offer, nullptr) << "the upkeep trigger is offered";
    floatMana(players[0], 'B', 1);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk); // pay {1}
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the choice asks";
    EXPECT_FALSE(game->hasPendingTriggerEvents()) << "the payment is only planned";
    EXPECT_EQ(offerFrom(players[0], keeper), offer) << "no PayCumulativeUpkeep offer yet";
    ASSERT_EQ(answer(players[0], -1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(game->hasPendingTriggerEvents()) << "cancelled: nothing was paid";
    EXPECT_EQ(offers(players[0]).size(), 1) << "only the upkeep trigger, still offered";

    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(keeper->getZone()->getName(), QString(ZoneNames::TABLE)) << "paid, so kept";
    Server_Card *paid = offerFrom(players[0], keeper);
    ASSERT_NE(paid, nullptr) << "PayCumulativeUpkeep is offered once the resolve commits";
    EXPECT_EQ(offers(players[0]).size(), 1) << "and only once";
}

// CR 107.3: the X picked for a trigger's own cost stays off the card while a later question is open and after a
// cancel; the committed resolve uses it.
TEST_F(PlanningSideEffectsTest, APaidXIsNotKeptWhilePaused)
{
    startGame();
    Server_Card *source = place(players[0], "Test X Asker", ZoneNames::TABLE);
    ASSERT_NE(source, nullptr);
    ASSERT_EQ(upkeep(players[0]), Response::RespOk);
    Server_Card *offer = offerFrom(players[0], source);
    ASSERT_NE(offer, nullptr);
    const int offerX = offer->getXPaid();
    const int sourceX = source->getXPaid();
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts) << "X is picked";
    ASSERT_EQ(answerAmount(players[0], 3), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the choice asks";
    EXPECT_EQ(offer->getXPaid(), offerX) << "X is only planned";
    EXPECT_EQ(source->getXPaid(), sourceX);
    ASSERT_EQ(answer(players[0], -1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(offer->getXPaid(), offerX) << "cancelled: nothing changed";
    EXPECT_EQ(source->getXPaid(), sourceX);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);

    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    ASSERT_EQ(answerAmount(players[0], 3), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 43) << "paid 3 life, gained X (3) and 3";
}

// CR 601.2b/f: a permanent spell's optional-cost answer stays off the card while its enter choice is open and after
// a cancel at that prompt.
TEST_F(PlanningSideEffectsTest, APermanentSpellsOptionalCostAnswerIsNotKeptWhilePaused)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Kicked Bear", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(spell->getOptionalCostPaid(), -1);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "was the cost paid?";
    ASSERT_EQ(answer(players[0], 0), Response::RespOk); // paid
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the enter choice asks";
    EXPECT_EQ(spell->getOptionalCostPaid(), -1) << "the answer is only planned";
    ASSERT_EQ(answer(players[0], -1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(spell->getOptionalCostPaid(), -1) << "cancelled: nothing changed";
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));

    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(spell->getOptionalCostPaid(), 1) << "kept once the resolve commits";
}

// CR 702.103e: a bestowed spell whose target is gone is planned as a creature. When that plan pauses at its enter
// choice, the spell stays a bestowed Aura spell on the stack, so a cancel leaves it as cast; the committed resolve
// keeps the bestow for undo.
TEST_F(PlanningSideEffectsTest, ALostTargetBestowIsKeptWhilePaused)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Bestow Asker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setCastMode(CastMode::Bestow);
    spell->setVanishedTargets(1); // cast targeting a creature that has since left
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the enter choice asks";
    EXPECT_TRUE(spell->castAs().mode == CastMode::Bestow) << "the spell is still on the stack as cast";
    ASSERT_EQ(answer(players[0], -1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(spell->castAs().mode == CastMode::Bestow) << "cancelled: nothing changed";
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));

    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::TABLE)) << "entered as a creature";
    EXPECT_FALSE(spell->castAs().mode == CastMode::Bestow);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_TRUE(spell->castAs().mode == CastMode::Bestow) << "undo restores the bestowed spell";
}

// A targeted Gift spell that fizzles (all targets gone) does not give the gift or offer GiveGift.
TEST_F(PlanningSideEffectsTest, FizzledGiveGiftDoesNotOfferGiveGift)
{
    startGame();
    place(players[0], "Test Gift Watcher", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Gift Target", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setGiftPromisedTo(players[1]->getPlayerId());
    spell->setVanishedTargets(1); // targeted creature left before resolve (CR 608.2b)
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a fizzled spell must not fire GiveGift triggers";
    EXPECT_FALSE(game->hasPendingTriggerEvents());
}

// A targeted Charm spell countered by inline Ward still fires FacesDilemma because modes are chosen on cast
// (CR 601.2b).
TEST_F(PlanningSideEffectsTest, FizzledFacesDilemmaStillOffersFacesDilemma)
{
    startGame();
    place(players[0], "Test Dilemma Watch", ZoneNames::TABLE);
    Server_Card *warded = place(players[1], "Test Ward Bear", ZoneNames::TABLE);
    ASSERT_NE(warded, nullptr);
    Server_Card *spell = place(players[0], "Test Charm Target", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    // No arrow drawn: Charm asks its mode and target at resolve time so inline Ward runs.
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "Charm chooses its mode";
    ASSERT_EQ(answer(players[0], 0), Response::RespOk); // ModeA (targeted DealDamage)
    ASSERT_NE(game->getPendingResolve(), nullptr) << "ModeA chooses its target";
    ASSERT_EQ(answer(players[0], 0), Response::RespOk); // Test Ward Bear
    ASSERT_NE(game->getPendingResolve(), nullptr) << "Ward asks whether to pay {2}";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    ASSERT_EQ(answer(players[0], 1), Response::RespOk); // decline Ward
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::GRAVE));
    const QList<Server_Card *> triggered = offers(players[0]);
    ASSERT_EQ(triggered.size(), 1) << "FacesDilemma still fires when the chosen mode is later countered by Ward";
    EXPECT_EQ(triggered.first()->getOfferCount(), 1);
    EXPECT_FALSE(game->hasPendingTriggerEvents());
}

// #4646: post-reveal GenericChoice (resolve_segment.cpp) defers FacesDilemma until the segment commits, so pausing or
// cancelling at a later chooser leaves no dilemma behind.
TEST_F(PlanningSideEffectsTest, PostRevealGenericChoiceDefersFacesDilemmaUntilCommit)
{
    startGame();
    place(players[0], "Test Dilemma Watch", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Reveal Dilemma", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    ASSERT_EQ(resolve(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "first chooser is asked after the reveal";
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_FALSE(game->hasPendingTriggerEvents());

    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "second chooser is asked before commit";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "FacesDilemma must not fire while a later chooser is pending";
    EXPECT_FALSE(game->hasPendingTriggerEvents());

    ASSERT_EQ(answer(players[1], -1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "cancelling after the first chooser leaves no dilemma behind";
    EXPECT_FALSE(game->hasPendingTriggerEvents());

    // Re-running to completion commits FacesDilemma for the watcher's controller (player 0).
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[1], 0), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[2], 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    const QList<Server_Card *> triggered = offers(players[0]);
    ASSERT_EQ(triggered.size(), 1);
    EXPECT_EQ(triggered.first()->getOfferCount(), 1);
    EXPECT_FALSE(game->hasPendingTriggerEvents());
}

} // namespace
