/** @file any_graveyard_pick_test.cpp
 *  @brief #4829: a pick from "a graveyard" that names no player offers every graveyard; one that says "your graveyard"
 *         offers the picker's own. Made-up scripts with the shapes of the real cards; the real scripts are played in
 *         tests/scenarios/issue-4829-any-graveyard-pick.json.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_exiled_with.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_response_containers.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:5 R\nTypes:Creature Giant\nPT:6/6\n"},
    // Cemetery Prowler
    {"prowler", "Name:Test Prowler\nManaCost:1 G G\nTypes:Creature Wolf\nPT:3/4\n"
                "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigExile\n"
                "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Card | "
                "ChangeNum$ 1 | Mandatory$ True | Hidden$ True\n"
                "S:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Amount$ AffectedX | Activator$ You\n"
                "SVar:AffectedX:Count$TypesSharedWith ValidExile Card.ExiledWithSource\n"},
    {"own", "Name:Test Own\nManaCost:B\nTypes:Sorcery\n"
            "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Card.YouOwn | ChangeNum$ 1 | "
            "Hidden$ True\n"},
    // Deadly Cover-Up
    {"opposing", "Name:Test Opposing\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Mandatory$ True | ChangeType$ Card.OppCtrl | Hidden$ True | Origin$ Graveyard | "
                 "Destination$ Exile\n"},
    // Fossil Find: "a card at random from your graveyard", with no ChangeType$ to say whose.
    {"untyped", "Name:Test Untyped\nManaCost:R\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | Hidden$ True | AtRandom$ True | Origin$ Graveyard | Destination$ Hand\n"},
    // Davriel, Soul Broker: "with the highest mana value from among cards in your graveyard".
    {"highest", "Name:Test Highest\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature.cmcEQV | "
                "ChangeNum$ 1 | Hidden$ True | Mandatory$ True | AtRandom$ True\n"
                "SVar:V:Count$ValidGraveyard Creature.YouOwn$GreatestCardManaCost\n"},
    // Stitcher Geralf
    {"stitcher", "Name:Test Stitcher\nManaCost:U\nTypes:Sorcery\n"
                 "A:SP$ Mill | Defined$ Player | NumCards$ 1 | RememberMilled$ True | SubAbility$ DBExile\n"
                 "SVar:DBExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | "
                 "ChangeType$ Creature.IsRemembered | Hidden$ True | ChangeNum$ 2 | SubAbility$ DBCleanup\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Prowler", "Test Own", "Test Opposing", "Test Untyped", "Test Highest", "Test Stitcher"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Giant", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AnyGraveyardPickTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck()});
    }

    static QList<Server_Card *> cards(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards();
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        const QList<Server_Card *> deck = cards(player, ZoneNames::DECK);
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == name) {
                const QList<Server_Card *> before = cards(player, zone);
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, player->getZones().value(ZoneNames::DECK), {&move},
                                           player->getZones().value(zone), 0, 0),
                          Response::RespOk);
                for (Server_Card *card : cards(player, zone)) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// The attack trigger of @p source on A's stack.
    Server_Card *offer(Server_Card *source)
    {
        GameEventStorage ges;
        return effectsupport::createAbilityOffer(players[0], players[0]->getZones().value(ZoneNames::STACK),
                                                 {source->getName()}, QString(), AbilityTokenMark{source, -1, 0}, ges);
    }

    /// Resolves @p card for A; the prompt it opens is kept in `prompt` (no options: nothing was asked).
    Response::ResponseCode resolve(Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->cmdResolveCard(cmd, rc, ges);
        prompt.Clear();
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                prompt = event.GetExtension(Event_PromptRequest::ext).prompt();
            }
        }
        return code;
    }

    /// The players whose cards the prompt offers, in its order.
    QList<int> offeredPlayers() const
    {
        QList<int> ids;
        for (const auto &option : prompt.options()) {
            ids.append(option.player_id());
        }
        return ids;
    }

    Response::ResponseCode answer(unsigned option)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt.prompt_id());
        cmd.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// The cards the static of @p source reads as exiled with it.
    QSet<const Server_Card *> exiledWith(const Server_Card *source)
    {
        return serverrules::exiledWithHost(game, server.library, source).value_or(QSet<const Server_Card *>());
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    ServerInfo_Prompt prompt;
};

TEST_F(AnyGraveyardPickTest, OnlyAnOpponentsGraveyardIsFilled)
{
    Server_Card *prowler = put(players[0], "Test Prowler", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Giant", ZoneNames::GRAVE);
    const QList<Server_Card *> grave = cards(players[1], ZoneNames::GRAVE);
    Server_Card *trigger = offer(prowler);
    ASSERT_EQ(resolve(trigger), Response::RespOk);
    ASSERT_EQ(prompt.options_size(), 2);
    EXPECT_EQ(prompt.min(), 1u) << "Mandatory$";
    EXPECT_NE(prompt.text().find("from a graveyard to exile"), std::string::npos) << prompt.text();
    ASSERT_EQ(answer(0), Response::RespOk);

    ASSERT_EQ(cards(players[1], ZoneNames::EXILE).size(), 1) << "its owner's exile";
    Server_Card *exiled = cards(players[1], ZoneNames::EXILE).first();
    EXPECT_TRUE(cards(players[0], ZoneNames::EXILE).isEmpty());
    EXPECT_TRUE(exiledWith(prowler).contains(exiled)) << "exiled with the source";

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE), grave) << "back in its owner's graveyard, in its place";
    EXPECT_TRUE(cards(players[1], ZoneNames::EXILE).isEmpty());
    EXPECT_TRUE(cards(players[0], ZoneNames::GRAVE).isEmpty());
    EXPECT_TRUE(exiledWith(prowler).isEmpty());

    ASSERT_EQ(resolve(trigger), Response::RespOk) << "and it can be resolved again";
    ASSERT_EQ(prompt.options_size(), 2);
    ASSERT_EQ(answer(1), Response::RespOk);
    EXPECT_EQ(cards(players[1], ZoneNames::EXILE).size(), 1);
}

TEST_F(AnyGraveyardPickTest, EveryPlayersGraveyardIsOffered)
{
    Server_Card *prowler = put(players[0], "Test Prowler", ZoneNames::TABLE);
    for (Server_Player *player : players) {
        put(player, "Test Bear", ZoneNames::GRAVE);
    }
    ASSERT_EQ(resolve(offer(prowler)), Response::RespOk);
    EXPECT_EQ(offeredPlayers(),
              (QList<int>{players[0]->getPlayerId(), players[1]->getPlayerId(), players[2]->getPlayerId()}));
    ASSERT_EQ(answer(2), Response::RespOk);
    EXPECT_EQ(cards(players[2], ZoneNames::EXILE).size(), 1);
    EXPECT_EQ(cards(players[0], ZoneNames::GRAVE).size(), 1);
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE).size(), 1);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(cards(players[2], ZoneNames::GRAVE).size(), 1);
    EXPECT_TRUE(cards(players[2], ZoneNames::EXILE).isEmpty());
}

TEST_F(AnyGraveyardPickTest, EmptyGraveyardsAskNothing)
{
    Server_Card *prowler = put(players[0], "Test Prowler", ZoneNames::TABLE);
    ASSERT_EQ(resolve(offer(prowler)), Response::RespOk);
    EXPECT_EQ(prompt.options_size(), 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(exiledWith(prowler).isEmpty());
}

TEST_F(AnyGraveyardPickTest, YouOwnOffersOnlyYourGraveyard)
{
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(resolve(put(players[0], "Test Own", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(offeredPlayers(), QList<int>{players[0]->getPlayerId()});
    EXPECT_NE(prompt.text().find("your graveyard"), std::string::npos) << prompt.text();
}

TEST_F(AnyGraveyardPickTest, OppCtrlOffersOnlyTheOpponentsGraveyards)
{
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[2], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(resolve(put(players[0], "Test Opposing", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(offeredPlayers(), (QList<int>{players[1]->getPlayerId(), players[2]->getPlayerId()}));
}

TEST_F(AnyGraveyardPickTest, APickWithoutATypeStaysInYourGraveyard)
{
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(resolve(put(players[0], "Test Untyped", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE).size(), 1);
}

TEST_F(AnyGraveyardPickTest, TheHighestValueInYourGraveyardIsYourOwnCard)
{
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Giant", ZoneNames::GRAVE);
    ASSERT_EQ(resolve(put(players[0], "Test Highest", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE).size(), 2);
    EXPECT_EQ(cards(players[0], ZoneNames::TABLE).size(), 1);
}

TEST_F(AnyGraveyardPickTest, CardsMilledByEveryPlayerAreOffered)
{
    Server_Card *spell = put(players[0], "Test Stitcher", ZoneNames::STACK);
    for (const char *name : {"Test Prowler", "Test Own", "Test Opposing", "Test Untyped", "Test Highest"}) {
        for (Server_Player *player : players) {
            put(player, name, ZoneNames::EXILE); // so every library's top card is a creature
        }
    }
    put(players[1], "Test Stitcher", ZoneNames::EXILE);
    put(players[2], "Test Stitcher", ZoneNames::EXILE);
    put(players[1], "Test Giant", ZoneNames::GRAVE); // not milled: not offered
    ASSERT_EQ(resolve(spell), Response::RespOk);
    EXPECT_EQ(offeredPlayers(),
              (QList<int>{players[0]->getPlayerId(), players[1]->getPlayerId(), players[2]->getPlayerId()}));
}

} // namespace
