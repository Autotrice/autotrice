/** @file phasing_imprint_test.cpp
 *  @brief Phasing: Imprinted cleanup when a card phases out
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_phasing.h"
#include "game/server_player.h"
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
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PhasingImprintTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

TEST_F(PhasingImprintTest, PhasingOutKeepsTheImprint)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(bear && kept);
    bear->setImprintedCards({kept});
    ASSERT_EQ(bear->getImprintedCards().size(), 1);

    GameEventStorage ges;
    phasing::phaseOut(ges, bear);
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_EQ(bear->getImprintedCards().size(), 1); // CR 702.26d: phasing is not a zone change

    phasing::phaseIn(ges, bear);
    ASSERT_EQ(bear->getImprintedCards().size(), 1); // same object comes back with its imprint
    EXPECT_EQ(bear->getImprintedCards().first(), kept);
}

TEST_F(PhasingImprintTest, PhasingOutKeepsChosenCards)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *picked = put(players[0], "Test Bear");
    ASSERT_TRUE(bear && picked);
    bear->setChosenCards({picked});
    GameEventStorage ges;
    phasing::phaseOut(ges, bear);
    phasing::phaseIn(ges, bear);
    ASSERT_EQ(bear->getChosenCards().size(), 1);
    EXPECT_EQ(bear->getChosenCards().first(), picked);
}

TEST_F(PhasingImprintTest, AttachedCardPhasedOutWithItKeepsItsImprint)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(host && aura && kept);
    aura->setImprintedCards({kept});
    aura->setParentCard(host);

    GameEventStorage ges;
    phasing::phaseOut(ges, host);
    EXPECT_TRUE(aura->getPhasedOutIndirectly());
    EXPECT_EQ(aura->getImprintedCards().size(), 1);
    phasing::phaseIn(ges, host);
    EXPECT_FALSE(aura->getPhasedOut());
    EXPECT_EQ(aura->getImprintedCards().size(), 1);
}

TEST_F(PhasingImprintTest, PhasedInCardKeepsAnImprintMadeAfterwards)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(bear && kept);
    GameEventStorage ges;
    phasing::phaseOut(ges, bear);
    phasing::phaseIn(ges, bear);
    bear->setImprintedCards({kept});
    EXPECT_EQ(bear->getImprintedCards().size(), 1);
}

TEST_F(PhasingImprintTest, OtherCardsImprintIsUntouched)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(bear && other && kept);
    other->setImprintedCards({kept});
    GameEventStorage ges;
    phasing::phaseOut(ges, bear);
    EXPECT_EQ(other->getImprintedCards().size(), 1);
}

} // namespace

TEST_F(PhasingImprintTest, PhasingOutKeepsRememberedCardsAndPlayers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(bear && kept);
    bear->setRemembered({kept}, {1}, true);

    GameEventStorage ges;
    phasing::phaseOut(ges, bear);
    EXPECT_EQ(bear->getRememberedCards(), QList<Server_Card *>({kept})); // phasing is not a zone change
    phasing::phaseIn(ges, bear);
    EXPECT_EQ(bear->getRememberedCards(), QList<Server_Card *>({kept}));
    EXPECT_EQ(bear->getRememberedPlayers(), QList<int>({1}));
    EXPECT_TRUE(bear->isRememberedKnown());
}

TEST_F(PhasingImprintTest, AttachedCardPhasedOutWithItKeepsItsRememberedCards)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(host && aura && kept);
    aura->setRemembered({kept}, {}, true);
    aura->setParentCard(host);

    GameEventStorage ges;
    phasing::phaseOut(ges, host);
    ASSERT_TRUE(aura->getPhasedOutIndirectly());
    phasing::phaseIn(ges, host);
    EXPECT_EQ(aura->getRememberedCards(), QList<Server_Card *>({kept}));
    EXPECT_TRUE(aura->isRememberedKnown());
}
