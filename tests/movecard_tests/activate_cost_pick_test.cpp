/** @file activate_cost_pick_test.cpp
 *  @brief Activating an ability whose cost needs a pick (which land to sacrifice) asks for it, pays with the answer and
 *         does not resolve while the question is open. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_response_containers.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // The ability is the card's own.
    {"quarry", "Name:Test Quarry\nManaCost:3\nTypes:Artifact\n"
               "A:AB$ Draw | Cost$ 1 T Sac<1/Land> | NumCards$ 2\n"},
    // The same ability, granted to the card by its station static.
    {"hulk", "Name:Test Hulk\nManaCost:3\nTypes:Artifact Spacecraft\nK:Station\n"
             "S:Mode$ Continuous | AffectedDefined$ Self | Station$ 2 | AddAbility$ HulkDraw\n"
             "SVar:HulkDraw:AB$ Draw | Cost$ 1 T Sac<1/Land> | NumCards$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Quarry", "main");
    deck.addCard("Test Hulk", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    return QStringLiteral("(no such notice)");
}

class ActivateCostPickTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck()});
        p = players[0];
    }

    Server_CardZone *zone(const char *name) const
    {
        return p->getZones().value(name, nullptr);
    }

    int count(const char *name) const
    {
        return int(zone(name)->getCards().size());
    }

    Server_Card *put(const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(ZoneNames::TABLE)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(p->moveCard(ges, zone(from), {&move}, zone(ZoneNames::TABLE), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Server_Counter *green() const
    {
        for (Server_Counter *c : p->getCounters()) {
            if (c->getName() == QLatin1String("g")) {
                return c;
            }
        }
        return nullptr;
    }

    /// Ability 0 of @p source with pay_cost, or the one with @p key, through the dispatcher as a client sends it.
    Response::ResponseCode activate(const Server_Card *source, GameEventStorage &ges, const QString &key = {})
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(source->getId());
        cmd->set_ability_index(0);
        if (!key.isEmpty()) {
            cmd->set_ability_key(key.toStdString());
        }
        cmd->set_pay_cost(true);
        ResponseContainer rc(0);
        return p->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode resolveTop(GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(zone(ZoneNames::STACK)->getCards().first()->getId());
        ResponseContainer rc(0);
        return p->cmdResolveCard(cmd, rc, ges);
    }

    /// Answers the open question with the card @p cardId, or cancels it when negative.
    void answer(int cardId)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (cardId < 0) {
            cmd.set_cancel(true);
        }
        for (int i = 0; cardId >= 0 && i < prompt->spec.options.size(); ++i) {
            if (prompt->spec.options[i].cardId == cardId) {
                cmd.add_option(i);
            }
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(p->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    /// Activates with two lands out, and checks that the question comes before the resolve and that the answer pays.
    void expectAskedPaidAndResolved(Server_Card *source, const QString &key = {})
    {
        Server_Card *kept = put("Forest");
        Server_Card *given = put("Forest");
        ASSERT_TRUE(kept && given);
        const int keptId = kept->getId();
        const int givenId = given->getId();
        green()->setCount(1);
        const int hand = count(ZoneNames::HAND);

        GameEventStorage ges;
        ASSERT_EQ(activate(source, ges, key), Response::RespOk);
        EXPECT_EQ(reasonOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED), QStringLiteral("choose what pays the cost"));
        ASSERT_EQ(count(ZoneNames::STACK), 1);
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr) << "the land is asked for";
        EXPECT_EQ(prompt->spec.options.size(), 2);
        EXPECT_FALSE(source->getTapped()) << "nothing is paid before the answer";
        EXPECT_EQ(green()->getCount(), 1);

        GameEventStorage early;
        EXPECT_EQ(resolveTop(early), Response::RespContextError) << "not while the cost question is open";
        EXPECT_TRUE(reasonOf(early, Event_GameLogNotice::RESOLVE_REFUSED).contains("choose what pays the cost first"));
        EXPECT_NE(game->getPendingResolve(), nullptr) << "the question stays";
        EXPECT_EQ(count(ZoneNames::HAND), hand);

        answer(givenId);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(zone(ZoneNames::TABLE)->getCard(givenId), nullptr) << "sacrificed";
        EXPECT_NE(zone(ZoneNames::TABLE)->getCard(keptId), nullptr);
        EXPECT_TRUE(source->getTapped());
        EXPECT_EQ(green()->getCount(), 0);

        GameEventStorage resolved;
        EXPECT_EQ(resolveTop(resolved), Response::RespOk);
        EXPECT_EQ(count(ZoneNames::HAND), hand + 2);
        EXPECT_EQ(count(ZoneNames::STACK), 0);
    }

    Server_Player *p = nullptr;
};

} // namespace

TEST_F(ActivateCostPickTest, AnOwnAbilityAsksWhichLandToSacrificeBeforeItResolves)
{
    expectAskedPaidAndResolved(put("Test Quarry"));
}

TEST_F(ActivateCostPickTest, AGrantedAbilityAsksWhichLandToSacrificeBeforeItResolves)
{
    Server_Card *hulk = put("Test Hulk");
    ASSERT_NE(hulk, nullptr);
    ASSERT_TRUE(hulk->setCounterByType(QStringLiteral("charge"), 2));
    expectAskedPaidAndResolved(hulk, QStringLiteral("G:%1:%2:HulkDraw").arg(p->getPlayerId()).arg(hulk->getId()));
}

TEST_F(ActivateCostPickTest, CancellingTheQuestionLeavesTheCostToThePlayer)
{
    Server_Card *quarry = put("Test Quarry");
    put("Forest");
    put("Forest");
    green()->setCount(1);
    const int hand = count(ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(activate(quarry, ges), Response::RespOk);
    answer(-1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(green()->getCount(), 1) << "nothing was paid";
    ASSERT_EQ(count(ZoneNames::STACK), 1) << "the ability stays, to be paid by hand";

    GameEventStorage resolved;
    EXPECT_EQ(resolveTop(resolved), Response::RespOk) << "playing by hand never gets stuck";
    EXPECT_EQ(count(ZoneNames::HAND), hand + 2);
}

TEST_F(ActivateCostPickTest, UndoingTheAnsweredPaymentBringsTheLandBack)
{
    Server_Card *quarry = put("Test Quarry");
    put("Forest");
    const int landId = put("Forest")->getId();
    green()->setCount(1);
    GameEventStorage ges;
    ASSERT_EQ(activate(quarry, ges), Response::RespOk);
    answer(landId);
    ASSERT_EQ(zone(ZoneNames::TABLE)->getCard(landId), nullptr);

    Command_UndoMana cmd;
    ResponseContainer rc(0);
    GameEventStorage undo;
    ASSERT_EQ(p->cmdUndoMana(cmd, rc, undo), Response::RespOk);
    EXPECT_EQ(count(ZoneNames::TABLE), 3) << "the artifact and both lands";
    EXPECT_FALSE(quarry->getTapped());
    EXPECT_EQ(green()->getCount(), 1);
    EXPECT_EQ(count(ZoneNames::STACK), 1);
}

TEST_F(ActivateCostPickTest, AShortPoolAsksNothing)
{
    Server_Card *quarry = put("Test Quarry");
    put("Forest");
    put("Forest");
    GameEventStorage ges;
    ASSERT_EQ(activate(quarry, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the mana comes first";
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED).contains("cost not paid"));
}
