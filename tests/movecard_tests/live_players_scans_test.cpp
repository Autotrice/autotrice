/** @file live_players_scans_test.cpp
 *  @brief Scans that walked every seat now skip a player who left the game (CR 800.4a): the hand-played combat check,
 * the Championed derivation and the "state trigger already offered" check. The cards are made-up scripts.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"clique", "Name:Test Clique\nManaCost:3 U\nTypes:Creature Faerie Wizard\nPT:4/4\nK:Champion:Faerie\n"},
    {"faerie", "Name:Test Faerie\nManaCost:1 U\nTypes:Creature Faerie\nPT:1/1\n"},
    {"observer",
     "Name:Test Observer\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
     "T:Mode$ Championed | ValidCard$ Faerie | ValidSource$ Creature.YouDontCtrl | TriggerZones$ Battlefield | "
     "Execute$ TrigLife | TriggerDescription$ Gain 1.\n"
     "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"hermit", "Name:Test Landless Hermit\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
               "T:Mode$ Always | TriggerZones$ Battlefield | IsPresent$ Forest.YouCtrl | PresentCompare$ EQ0 | "
               "Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Clique", "Test Faerie", "Test Observer", "Test Landless Hermit"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class LivePlayersScansTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_Card *find(Server_Player *player, const char *zone, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(zone)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// The player's offered trigger on its stack.
    static Server_Card *triggerOffer(Server_Player *watcher)
    {
        for (Server_Card *card : watcher->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Resolves @p offer, answering each question: "Yes" to a may, else the option for @p cardId.
    void resolveAnswering(Server_Player *player, Server_Card *offer, int cardId)
    {
        ResponseContainer rc(0);
        GameCommand resolveCommand;
        resolveCommand.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
        GameEventStorage asked;
        ASSERT_EQ(player->processGameCommand(resolveCommand, rc, asked), Response::RespOk);
        asked.sendToGame(game);
        Event_PromptRequest request = requestOf(asked);
        for (int step = 0; step < 4 && request.has_prompt(); ++step) {
            int answer = -1;
            for (int i = 0; i < request.prompt().options_size(); ++i) {
                if (request.prompt().options(i).card_id() == cardId) {
                    answer = i;
                }
            }
            if (answer < 0 && request.prompt().options(0).label() == "Yes") {
                answer = 0;
            }
            ASSERT_GE(answer, 0) << "card " << cardId << " not offered";
            GameCommand replyCommand;
            auto *reply = replyCommand.MutableExtension(Command_PromptResponse::ext);
            reply->set_prompt_id(request.prompt().prompt_id());
            reply->add_option(answer);
            GameEventStorage done;
            ASSERT_EQ(player->processGameCommand(replyCommand, rc, done), Response::RespOk);
            done.sendToGame(game);
            request = requestOf(done);
        }
    }

    /// The Clique enters the way a client moves it from hand to the battlefield, so its enters trigger is offered.
    Server_Card *enterClique()
    {
        Server_Card *clique = put(players[0], "Test Clique", ZoneNames::HAND);
        EXPECT_NE(clique, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(clique->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return clique;
    }
};

} // namespace

// Fixed BUG: attackedByHandOnly read every seat's attacking flags, so a conceded player's leftover flag let a
// "only after blockers are declared" spell through as if a combat were being played by hand.
TEST_F(LivePlayersScansTest, HandPlayedCombatCheckIgnoresAConcededPlayersAttackFlags)
{
    startGame();
    rules::CardFace face;
    rules::ScriptAbility ability;
    ability.kind = QStringLiteral("SP");
    ability.api = QStringLiteral("GainLife");
    ability.params.append({QStringLiteral("ActivationAfterBlockers"), QStringLiteral("True")});
    face.abilities.append(ability);
    Server_Card *attacker = put(players[1], "Test Faerie", ZoneNames::TABLE);
    ASSERT_NE(attacker, nullptr);
    attacker->setAttacking(true);
    game->turn().setActivePhase(6); // declare blockers, no declared attack on record, blocks not locked
    EXPECT_TRUE(spellPhaseRefusal(game, face, "Test Trap").isEmpty())
        << "a live player's attacking flag means a combat played by hand, so it is let through";
    players[1]->setConceded(true);
    EXPECT_FALSE(spellPhaseRefusal(game, face, "Test Trap").isEmpty()) << "the conceded player's flag no longer counts";
}

// Fixed BUG: the Championed derivation scanned every seat's battlefield, so a conceded player's champion whose id
// matched the resolve's record raised a second Championed event.
TEST_F(LivePlayersScansTest, ChampionedIsNotDerivedForAConcededPlayersPermanent)
{
    startGame();
    Server_Card *faerie = put(players[0], "Test Faerie", ZoneNames::TABLE);
    ASSERT_NE(faerie, nullptr);
    ASSERT_NE(put(players[0], "Test Observer", ZoneNames::TABLE), nullptr);
    Server_Card *ghost = put(players[1], "Test Clique", ZoneNames::TABLE);
    ASSERT_NE(ghost, nullptr);
    players[1]->setConceded(true);
    Server_Card *clique = enterClique();
    ASSERT_NE(clique, nullptr);
    ASSERT_EQ(clique->getId(), ghost->getId()) << "the conceded champion must share the resolve record's champion id";
    Server_Card *champion = triggerOffer(players[0]);
    ASSERT_NE(champion, nullptr);
    resolveAnswering(players[0], champion, faerie->getId());
    int observerOffers = 0;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        observerOffers += (card->isOfferedTrigger() && card->getName() == QStringLiteral("Test Observer")) ? 1 : 0;
    }
    EXPECT_EQ(observerOffers, 0) << "the only other champion belongs to a player who left the game";
}

// Fixed BUG: the "state trigger already offered" check looked at every stack, so an offer left on a conceded
// player's stack kept a live player's state trigger from being offered.
TEST_F(LivePlayersScansTest, StateTriggerOfferOnAConcededPlayersStackDoesNotBlockTheNextOffer)
{
    startGame();
    Server_Card *hermit = put(players[0], "Test Landless Hermit", ZoneNames::TABLE);
    ASSERT_NE(hermit, nullptr);
    Server_Card *stale = put(players[1], "Test Faerie", ZoneNames::STACK);
    ASSERT_NE(stale, nullptr);
    stale->setOfferedTrigger(0, hermit);
    players[1]->setConceded(true);
    GameEventStorage ges;
    game->applyAdvisorySbas(ges);
    int offers = 0;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offers += card->isOfferedTrigger() ? 1 : 0;
    }
    EXPECT_EQ(offers, 1);
}
