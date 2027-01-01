/** @file facedown_selector_test.cpp
 *  @brief faceDown selector predicate (Creature.faceDown+YouCtrl) and its last-known state when a creature leaves
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "movecard_test_fixture.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"urn",
     "Name:Test Urn\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.faceDown+YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigLife | TriggerDescription$ Gain 1 life.\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i < 3 ? "Test Urn" : "Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FacedownSelectorTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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
};

TEST_F(FacedownSelectorTest, FaceDownPermanentMatchesSelector)
{
    startGame();
    Server_Card *down = put(players[0], "Test Bear");
    ASSERT_NE(down, nullptr);
    down->setFaceDown(true);
    const rules::ValidSelector sel = rules::ValidSelector::parse("Creature.faceDown+YouCtrl");
    ASSERT_TRUE(sel.isSupported());
    const rules::CardFacts facts = serverrules::factsOf(server.library, down, true);
    EXPECT_TRUE(facts.faceDownKnown);
    EXPECT_TRUE(facts.faceDown);
    EXPECT_EQ(sel.matches(facts), rules::Match::Yes);
    // Controlled by someone else: not "you control".
    EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, down, false)), rules::Match::No);
}

TEST_F(FacedownSelectorTest, FaceUpPermanentDoesNotMatch)
{
    startGame();
    Server_Card *up = put(players[0], "Test Bear");
    ASSERT_NE(up, nullptr);
    const rules::CardFacts facts = serverrules::factsOf(server.library, up, true);
    EXPECT_TRUE(facts.faceDownKnown);
    EXPECT_FALSE(facts.faceDown);
    EXPECT_EQ(rules::ValidSelector::parse("Creature.faceDown+YouCtrl").matches(facts), rules::Match::No);
    EXPECT_EQ(rules::ValidSelector::parse("Creature.!faceDown+YouCtrl").matches(facts), rules::Match::Yes);
}

// LKI: a face-down creature that leaves the battlefield is judged as it was (face down), not as the face-up card it
// becomes in the graveyard.
TEST_F(FacedownSelectorTest, FaceDownCreatureLeavingBattlefieldMatchesLastKnownState)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Urn"), nullptr);
    Server_Card *down = put(players[0], "Test Bear");
    ASSERT_NE(down, nullptr);
    down->setFaceDown(true);
    CardToMove move;
    move.set_card_id(down->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    game->offerTriggers(ges);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(FacedownSelectorTest, FaceUpCreatureLeavingBattlefieldDoesNotTrigger)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Urn"), nullptr);
    Server_Card *up = put(players[0], "Test Bear");
    ASSERT_NE(up, nullptr);
    CardToMove move;
    move.set_card_id(up->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    game->offerTriggers(ges);
    EXPECT_EQ(offers(players[0]).size(), 0);
}

} // namespace
