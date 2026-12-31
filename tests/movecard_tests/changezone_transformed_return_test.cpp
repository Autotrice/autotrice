/** @file changezone_transformed_return_test.cpp
 *  @brief "When this dies, return it to the battlefield tapped and transformed under its owner's control":
 *         `ChangeZone | Defined$ TriggeredCard | Origin$ Graveyard | Transformed$ True | Tapped$ True`.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

#define DIES_TRIGGER                                                                                                   \
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "                     \
    "Execute$ TrigReturn\n"                                                                                            \
    "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Graveyard | Destination$ Battlefield | "        \
    "Transformed$ True | Tapped$ True"
#define BACK(name) "\nAlternateMode:DoubleFaced\n\nALTERNATE\n\nName:" name "\nManaCost:no cost\nTypes:Land\n"
const char *kGod =
    "Name:Test God\nManaCost:2 R R\nTypes:Legendary Creature God\nPT:4/4\n" DIES_TRIGGER BACK("Test Temple");
// Returns with counters on the back face.
const char *kTimeGod = "Name:Test Time God\nManaCost:2 U U\nTypes:Legendary Creature God\nPT:4/3\n" DIES_TRIGGER
                       " | WithCountersType$ TIME | WithCountersAmount$ 3" BACK("Test Time Temple");

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test God", "Test Time God"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneTransformedReturnTest
    : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        server.library.addScript("god", kGod);
        server.library.addScript("timegod", kTimeGod);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p name onto the battlefield, has it die and returns the offered dies trigger.
    Server_Card *die(const QString &name)
    {
        Server_Card *card = put(players[0], name, ZoneNames::TABLE);
        if (!card) {
            return nullptr;
        }
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *offer : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger()) {
                return offer;
            }
        }
        ADD_FAILURE() << "no dies trigger offered";
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(ChangeZoneTransformedReturnTest, ReturnsTappedWithItsBackFaceUp)
{
    startGame();
    Server_Card *offer = die("Test God");
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *entered = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(entered->getActiveFace(), QStringLiteral("Test Temple"));
    EXPECT_TRUE(entered->getTapped());
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(ChangeZoneTransformedReturnTest, EntersWithTheNamedCounters)
{
    startGame();
    Server_Card *offer = die("Test Time God");
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *entered = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(entered->getActiveFace(), QStringLiteral("Test Time Temple"));
    EXPECT_FALSE(entered->getCounters().isEmpty());
}

TEST_F(ChangeZoneTransformedReturnTest, UndoPutsTheFrontFaceBackInTheGraveyard)
{
    startGame();
    Server_Card *offer = die("Test God");
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getName(), QStringLiteral("Test God"));
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getActiveFace().isEmpty());
}

TEST_F(ChangeZoneTransformedReturnTest, DoesNothingOnceTheCardHasLeftTheGraveyard)
{
    startGame();
    Server_Card *offer = die("Test God");
    ASSERT_NE(offer, nullptr);
    Server_CardZone *grave = zone(players[0], ZoneNames::GRAVE);
    Server_CardZone *exile = zone(players[0], ZoneNames::EXILE);
    // Out to exile and back: a new object in the same graveyard (CR 400.7).
    for (auto [from, to] : {std::pair{grave, exile}, std::pair{exile, grave}}) {
        CardToMove move;
        move.set_card_id(from->getCards().first()->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, from, {&move}, to, 0, 0), Response::RespOk);
    }
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(grave->getCards().size(), 1);
}

} // namespace
