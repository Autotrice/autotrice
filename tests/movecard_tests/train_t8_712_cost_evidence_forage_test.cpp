/** @file train_t8_712_cost_evidence_forage_test.cpp
 *  @brief Tests for the payability check of a `CollectEvidence<N>` unless cost (CR 701.59b): the graveyard's mana
 *         values must total N, not merely be non-empty, and a dying card the cost exiles first does not count.
 *         Scripts are made up.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_trigger_event.h"
#include "game/server_unless_cost.h"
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
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// Grouped test: `RNG_Abstract *rng` is defined once for the group (movecard_rng.cpp); flash-gate looks for this
// mention.
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EvidenceTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool commander = false, bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .commander = commander, .automate = automate});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Server_Card *toGrave(const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(players[0], ZoneNames::GRAVE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move},
                                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(players[0], ZoneNames::GRAVE)->getCards()) {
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

    bool payable(const char *cost, const Server_Card *alsoExiled = nullptr)
    {
        const QMap<QString, QString> svars;
        const rules::UnlessSpec spec =
            rules::UnlessSpec::parse(rules::UnlessSpec::fromTriggerCost(rules::ScriptAbility::parse(
                                         QStringLiteral("AB$ Draw | Cost$ %1").arg(QString::fromLatin1(cost)))),
                                     &svars);
        EXPECT_TRUE(spec.isSupported());
        for (const rules::CostPart &part : spec.allParts()) {
            if (part.kind == QLatin1String("CollectEvidence")) {
                return unlessOnePartPayable(part, server.library, players[0], players[0], nullptr, nullptr, alsoExiled);
            }
        }
        ADD_FAILURE() << "no CollectEvidence part";
        return false;
    }
};

TEST_F(EvidenceTest, EmptyGraveyardIsNotPayable)
{
    startGame();
    EXPECT_FALSE(payable("CollectEvidence<2>"));
}

TEST_F(EvidenceTest, LandsAloneDoNotReachTheTotal)
{
    startGame();
    toGrave("Forest");
    toGrave("Forest");
    EXPECT_FALSE(payable("CollectEvidence<2>"));
}

TEST_F(EvidenceTest, TotalBelowNIsNotPayableAndAtNIsPayable)
{
    startGame();
    toGrave("Test Bear");
    EXPECT_FALSE(payable("CollectEvidence<4>"));
    EXPECT_TRUE(payable("CollectEvidence<2>"));
    toGrave("Test Bear");
    EXPECT_TRUE(payable("CollectEvidence<4>"));
}

TEST_F(EvidenceTest, ACardTheCostExilesFirstDoesNotCount)
{
    startGame();
    Server_Card *dying = toGrave("Test Bear");
    EXPECT_TRUE(payable("CollectEvidence<2>"));
    EXPECT_FALSE(payable("CollectEvidence<2>", dying));
    toGrave("Test Bear");
    EXPECT_TRUE(payable("CollectEvidence<2>", dying));
}

// The whole-cost entry point: the event's new card (the dying card in the graveyard) is what ExileAnyGrave exiles
// first, and cardPtr() is null for it once it has moved, so it must be newCardPtr() that is left out of the total.
TEST_F(EvidenceTest, UnlessPartPayableLeavesOutTheTriggerEventsNewCard)
{
    startGame();
    Server_Card *dying = toGrave("Test Bear");
    TriggerEventRecord event;
    event.newCard = dying;
    event.newCardZoneChanges = dying->getZoneChanges();
    ASSERT_EQ(event.newCardPtr(), dying);
    EXPECT_EQ(event.cardPtr(), nullptr);

    const QMap<QString, QString> svars;
    const rules::UnlessSpec spec =
        rules::UnlessSpec::parse(rules::UnlessSpec::fromTriggerCost(rules::ScriptAbility::parse(QStringLiteral(
                                     "AB$ Draw | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> CollectEvidence<2>"))),
                                 &svars);
    ASSERT_TRUE(spec.isSupported());
    // The dying bear alone: exiling it leaves nothing to collect evidence with.
    EXPECT_FALSE(unlessPartPayable(spec, server.library, players[0], players[0], nullptr, &event));
    toGrave("Test Bear");
    EXPECT_TRUE(unlessPartPayable(spec, server.library, players[0], players[0], nullptr, &event));
}

} // namespace
