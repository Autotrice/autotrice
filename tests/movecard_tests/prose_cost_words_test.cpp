/** @file prose_cost_words_test.cpp
 *  @brief A notice and a prompt that quoted a raw cost part go out with words (web#856).
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "movecard_test_fixture.h"
#include "server_response_containers.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"lifealt", "Name:Test Life Alt\nManaCost:2 G\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
                "EffectZone$ All | Cost$ PayLife<3>\nA:SP$ Draw | NumCards$ 1\n"},
    {"toll", "Name:Test Toll\nManaCost:G\nTypes:Instant\nA:SP$ Draw | NumCards$ 1 | UnlessCost$ PayLife<2> | "
             "UnlessPayer$ You\n"},
};

QList<Event_GameLogNotice> altPaidNotices(const GameEventStorage &ges)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::ALT_COST_PAID) {
            result << event.GetExtension(Event_GameLogNotice::ext);
        }
    }
    return result;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Life Alt", "Test Toll"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Toll", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ProseCostWordsTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck(), .automate = true});
        game->turn().setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *putOnStack(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::STACK), 0, 0),
                              Response::RespOk);
                    return zone(player, ZoneNames::STACK)->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

TEST_F(ProseCostWordsTest, ANoticeQuotesTheCostInWords)
{
    Server_Card *spell = putOnStack(players[0], "Test Life Alt");
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    cmd.set_alt_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPayCost(cmd, rc, ges), Response::RespOk);
    const auto notices = altPaidNotices(ges);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices.first().reason(), "Pay 3 life");
}

TEST_F(ProseCostWordsTest, APromptQuotesTheCostInWords)
{
    Server_Card *spell = putOnStack(players[0], "Test Toll");
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ServerInfo_Prompt prompt;
    game->fillPrompt(&prompt, *pending, true);
    const QString all = QString::fromStdString(prompt.DebugString());
    EXPECT_TRUE(all.contains("2 life")) << prompt.DebugString();
    EXPECT_FALSE(all.contains('<')) << prompt.DebugString();
}

} // namespace
