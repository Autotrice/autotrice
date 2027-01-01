/** @file scrying_glass_test.cpp
 *  @brief Scrying Glass (ChooseNumber, ChooseColor, RevealHand with RememberRevealed, then a draw that counts the
 *         remembered cards of the chosen colour), run from its real script (#4241).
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

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"glass",
     "Name:Scrying Glass\nManaCost:2\nTypes:Artifact\n"
     "A:AB$ ChooseNumber | Cost$ 3 T | Min$ 1 | SubAbility$ DBScryingGlassChooseColor | SpellDescription$ Choose a "
     "number greater than 0 and a color. Target opponent reveals their hand. If that opponent reveals exactly the "
     "chosen number of cards of the chosen color, you draw a card.\n"
     "SVar:DBScryingGlassChooseColor:DB$ ChooseColor | SubAbility$ DBScryingGlassRevealHand\n"
     "SVar:DBScryingGlassRevealHand:DB$ RevealHand | RememberRevealed$ True | ValidTgts$ Opponent | SubAbility$ "
     "DBScryingGlassDraw\n"
     "SVar:DBScryingGlassDraw:DB$ Draw | ConditionCheckSVar$ ScryingGlassX | ConditionSVarCompare$ "
     "EQScryingGlassY | SubAbility$ DBScryingGlassCleanup\n"
     "SVar:DBScryingGlassCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:ScryingGlassX:Remembered$Valid Card.ChosenColor\n"
     "SVar:ScryingGlassY:Count$ChosenNumber\n"
     "Oracle:x\n"},
    {"red", "Name:Test Red\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"blue", "Name:Test Blue\nManaCost:U\nTypes:Creature Wizard\nPT:1/1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Scrying Glass", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Red", "main");
        deck.addCard("Test Blue", "main");
    }
    for (int i = 0; i < 14; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ScryingGlassTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        // Prefer the real Forge script so the test pins the actual card; the inline copy is the fallback.
        const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
        if (!folder.isEmpty()) {
            QFile file(QDir(QString::fromLocal8Bit(folder)).filePath("s/scrying_glass.txt"));
            if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
                server.library.addScript("glass", QString::fromUtf8(file.readAll()));
            }
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck()});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int count(Server_Player *p, const char *name)
    {
        return zone(p, name)->getCards().size();
    }

    /// Moves the first card called @p name from @p from to @p to.
    static Server_Card *move(Server_Player *player, const QString &name, const char *from, const char *to)
    {
        const QList<Server_Card *> cards = zone(player, from)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove m;
                m.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&m}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Gives the opponent a hand of @p reds red and @p blues blue creatures and nothing else.
    void setOpponentHand(int reds, int blues)
    {
        Server_Player *opp = players[1];
        while (count(opp, ZoneNames::HAND) > 0) {
            CardToMove m;
            m.set_card_id(zone(opp, ZoneNames::HAND)->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(opp->moveCard(ges, zone(opp, ZoneNames::HAND), {&m}, zone(opp, ZoneNames::DECK), 0, 0),
                      Response::RespOk);
        }
        for (int i = 0; i < reds; ++i) {
            move(opp, QStringLiteral("Test Red"), ZoneNames::DECK, ZoneNames::HAND);
        }
        for (int i = 0; i < blues; ++i) {
            move(opp, QStringLiteral("Test Blue"), ZoneNames::DECK, ZoneNames::HAND);
        }
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode promptCmd(const Command_PromptResponse &response, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_PromptResponse::ext)->CopyFrom(response);
        return send(players[0], command, ges);
    }

    /// Activates the glass and resolves the ability, answering each prompt: @p number for the amount, @p color for
    /// the colour, the first option for anything else. @p notice gets a refusal's text.
    Response::ResponseCode run(Server_Card *glass, int number, const QString &color, std::string &notice)
    {
        Command_ActivateAbility activate;
        activate.set_card_id(glass->getId());
        activate.set_ability_index(0);
        activate.set_pay_cost(false);
        ResponseContainer arc(0);
        GameEventStorage aes;
        EXPECT_EQ(players[0]->cmdActivateAbility(activate, arc, aes), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        EXPECT_FALSE(stack.isEmpty());
        if (stack.isEmpty()) {
            return Response::RespInternalError;
        }
        Command_ResolveCard resolve;
        resolve.set_card_id(stack.last()->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        Response::ResponseCode code = players[0]->cmdResolveCard(resolve, rc, ges);
        notice = refusal(ges);
        for (int guard = 0; guard < 8 && code == Response::RespOk && game->getPendingResolve(); ++guard) {
            const PendingResolve *pending = game->getPendingResolve();
            Command_PromptResponse response;
            response.set_prompt_id(pending->promptId);
            if (pending->spec.kind == PromptSpec::PickAmounts) {
                response.add_amount(number);
            } else {
                unsigned pick = 0;
                for (int i = 0; i < pending->spec.options.size(); ++i) {
                    if (pending->spec.options[i].label.compare(color, Qt::CaseInsensitive) == 0) {
                        pick = static_cast<unsigned>(i);
                    }
                }
                response.add_option(pick);
            }
            GameEventStorage step;
            code = promptCmd(response, step);
            notice += refusal(step);
        }
        return code;
    }

    static std::string refusal(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return event.GetExtension(Event_GameLogNotice::ext).reason();
            }
        }
        return {};
    }

    Server_Card *glassOnTable()
    {
        return move(players[0], QStringLiteral("Scrying Glass"), ZoneNames::DECK, ZoneNames::TABLE);
    }
};

TEST_F(ScryingGlassTest, AMatchingCountDrawsACard)
{
    Server_Card *glass = glassOnTable();
    ASSERT_NE(glass, nullptr);
    setOpponentHand(2, 3);
    const int hand = count(players[0], ZoneNames::HAND);
    std::string notice;
    ASSERT_EQ(run(glass, 2, QStringLiteral("red"), notice), Response::RespOk) << notice;
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 5); // nothing is taken from the opponent
}

TEST_F(ScryingGlassTest, AMismatchedCountDrawsNothing)
{
    Server_Card *glass = glassOnTable();
    ASSERT_NE(glass, nullptr);
    setOpponentHand(2, 3);
    const int hand = count(players[0], ZoneNames::HAND);
    std::string notice;
    ASSERT_EQ(run(glass, 3, QStringLiteral("red"), notice), Response::RespOk) << notice;
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
}

TEST_F(ScryingGlassTest, AnEmptyHandCountsZeroAndDrawsNothing)
{
    Server_Card *glass = glassOnTable();
    ASSERT_NE(glass, nullptr);
    setOpponentHand(0, 0);
    const int hand = count(players[0], ZoneNames::HAND);
    std::string notice;
    ASSERT_EQ(run(glass, 1, QStringLiteral("red"), notice), Response::RespOk) << notice;
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
}

TEST_F(ScryingGlassTest, TheColourDecidesWhichCardsAreCounted)
{
    Server_Card *glass = glassOnTable();
    ASSERT_NE(glass, nullptr);
    setOpponentHand(2, 3);
    const int hand = count(players[0], ZoneNames::HAND);
    std::string notice;
    ASSERT_EQ(run(glass, 3, QStringLiteral("blue"), notice), Response::RespOk) << notice;
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 1);
}

TEST_F(ScryingGlassTest, UndoPutsTheDrawnCardBack)
{
    Server_Card *glass = glassOnTable();
    ASSERT_NE(glass, nullptr);
    setOpponentHand(2, 3);
    const int hand = count(players[0], ZoneNames::HAND);
    const int library = count(players[0], ZoneNames::DECK);
    std::string notice;
    ASSERT_EQ(run(glass, 2, QStringLiteral("red"), notice), Response::RespOk) << notice;
    ASSERT_EQ(count(players[0], ZoneNames::HAND), hand + 1);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), library);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 5);
}

} // namespace
