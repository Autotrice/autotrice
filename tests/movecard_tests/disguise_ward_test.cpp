/** @file disguise_ward_test.cpp
 *  @brief A face-down Disguise permanent has ward {2}, offered without naming the hidden card (KW-MORPH).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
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
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:2\n"},
    {"shroud", "Name:Test Shrouded\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Shroud\n"},
    {"hex", "Name:Test Hexed\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Hexproof\n"},
    {"plain", "Name:Test Plain\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    {"disguiser", "Name:Test Disguiser\nManaCost:3 U\nTypes:Creature Illusion\nPT:3/3\nK:Disguise:3 U\n"},
    {"morpher", "Name:Test Morpher\nManaCost:3 U\nTypes:Creature Illusion\nPT:3/3\nK:Morph:3 U\n"},
    {"bolt",
     "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ Choose a creature\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Disguiser", "Test Morpher", "Test Warden", "Test Shrouded", "Test Hexed",
                             "Test Plain", "Test Bolt", "Test Bolt", "Test Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DisguiseWardTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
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
                move.set_card_id(index); // hidden zones address a card by position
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    void faceDown(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(true);
        ASSERT_EQ(send(player, command), Response::RespOk);
        ASSERT_TRUE(card->getFaceDown());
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
};

/// Puts a Bolt of @p caster on its stack, points it at @p target and resolves it.
#define CAST_AT(caster, target, out)                                                                                   \
    Server_Card *out = place(caster, "Test Bolt", ZoneNames::STACK);                                                   \
    ASSERT_NE(out, nullptr);                                                                                           \
    ASSERT_EQ(arrowCmd(caster, out, players[1], target), Response::RespOk)

TEST_F(DisguiseWardTest, FaceDownDisguiseOffersAnonymousWard)
{
    startGame();
    Server_Card *card = place(players[1], "Test Disguiser", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    faceDown(players[1], card);
    CAST_AT(players[0], card, bolt);
    ASSERT_EQ(offers(players[1]).size(), 1) << "the Ward {2} of the face-down Disguise permanent is offered";
    Server_Card *offer = offers(players[1])[0];
    EXPECT_NE(offer->getName(), QString("Test Disguiser")) << "the hidden name must not leak";
    EXPECT_TRUE(offer->getProviderId().isEmpty()) << "provider id must stay empty";
    ASSERT_EQ(resolveCmd(players[1], offer), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
    EXPECT_EQ(pending->spec.text.indexOf("Test Disguiser"), -1);

    // Declining Ward {2} counters the bolt, and undo puts it back on the stack.
    {
        GameCommand cmd;
        auto *ans = cmd.MutableExtension(Command_PromptResponse::ext);
        ans->set_prompt_id(pending->promptId);
        ans->add_option(1);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    {
        GameCommand undo;
        undo.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(players[1], undo), Response::RespOk);
    }
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(DisguiseWardTest, FaceDownMorphHasNoWard)
{
    startGame();
    Server_Card *card = place(players[1], "Test Morpher", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    faceDown(players[1], card);
    CAST_AT(players[0], card, bolt);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(DisguiseWardTest, ACloakedPermanentHasAnonymousWard)
{
    // #1986 (CR 701.58a): a cloaked permanent has ward {2}, whatever its hidden face says (here a vanilla creature).
    startGame();
    Server_Card *card = place(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    faceDown(players[1], card);
    card->setCloaked(true);
    CAST_AT(players[0], card, bolt);
    ASSERT_EQ(offers(players[1]).size(), 1) << "the cloaked permanent's Ward {2} is offered";
    EXPECT_NE(offers(players[1])[0]->getName(), QString("Test Plain")) << "the hidden name must not leak";
}

TEST_F(DisguiseWardTest, TurningACloakedPermanentFaceDownByHandAgainGivesNoWard)
{
    // #1986: once turned face up, a permanent turned face down again by hand is no longer cloaked.
    startGame();
    Server_Card *card = place(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    faceDown(players[1], card);
    card->setCloaked(true);
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(false);
        ASSERT_EQ(send(players[1], command), Response::RespOk);
    }
    faceDown(players[1], card);
    EXPECT_FALSE(card->isCloaked());
    CAST_AT(players[0], card, bolt);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(DisguiseWardTest, AnonymousWardStillAsksWhenItsSourceLeftBeforeResolve)
{
    startGame();
    Server_Card *first = place(players[1], "Test Disguiser", ZoneNames::TABLE);
    ASSERT_NE(first, nullptr);
    faceDown(players[1], first);
    CAST_AT(players[0], first, bolt1);
    ASSERT_EQ(offers(players[1]).size(), 1);
    Server_Card *offer1 = offers(players[1])[0];
    ASSERT_EQ(moveCmd(players[1], {first}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    // The trigger is independent of its source (CR 113.7a): the Ward {2} it had is still asked for.
    ASSERT_EQ(resolveCmd(players[1], offer1), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
    EXPECT_TRUE(pending->spec.text.contains("a face-down card")) << pending->spec.text.toStdString();
}

TEST_F(DisguiseWardTest, AnonymousWardStillAsksWhenItsSourceTurnedFaceUpBeforeResolve)
{
    startGame();
    Server_Card *second = place(players[1], "Test Disguiser", ZoneNames::TABLE);
    ASSERT_NE(second, nullptr);
    faceDown(players[1], second);
    CAST_AT(players[0], second, bolt2);
    ASSERT_EQ(offers(players[1]).size(), 1);
    Server_Card *offer2 = offers(players[1])[0];
    {
        GameCommand flip;
        auto *cmd = flip.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(second->getId());
        cmd->set_face_down(false);
        ASSERT_EQ(send(players[1], flip), Response::RespOk);
        ASSERT_FALSE(second->getFaceDown());
    }
    // Turning it face up drops its Ward {2}, but the trigger already on the stack keeps the cost it had.
    ASSERT_EQ(resolveCmd(players[1], offer2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
}

} // namespace

// cockatrice-commander#1220: an undone Ward resolve restores the spell and its Ward offer; pointing the spell at the
// permanent again must not add a second offer for the same spell, permanent and Ward.
TEST_F(DisguiseWardTest, RetargetingAfterAnUndoneWardResolveDoesNotOfferWardTwice)
{
    startGame();
    Server_Card *warden = place(players[1], "Test Warden", ZoneNames::TABLE);
    ASSERT_NE(warden, nullptr);
    CAST_AT(players[0], warden, bolt);
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(resolveCmd(players[1], offers(players[1])[0]), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    {
        GameCommand cmd;
        auto *ans = cmd.MutableExtension(Command_PromptResponse::ext);
        ans->set_prompt_id(pending->promptId);
        ans->add_option(1); // decline to pay: the bolt is countered
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    {
        GameCommand undo;
        undo.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(players[1], undo), Response::RespOk);
    }
    ASSERT_EQ(offers(players[1]).size(), 1) << "the undo restores the Ward offer";
    // The undo also restores the bolt's arrow at the Warden, and a second identical arrow is refused, so take the
    // arrow away and point the bolt at the Warden again.
    int arrowId = -1;
    for (Server_Arrow *arrow : players[0]->getArrows()) {
        if (arrow->getStartCard() == bolt && arrow->getTargetItem() == warden) {
            arrowId = arrow->getId();
        }
    }
    ASSERT_GE(arrowId, 0) << "the undo restores the bolt's target";
    {
        GameCommand del;
        del.MutableExtension(Command_DeleteArrow::ext)->set_arrow_id(arrowId);
        ASSERT_EQ(send(players[0], del), Response::RespOk);
    }
    ASSERT_EQ(arrowCmd(players[0], bolt, players[1], warden), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 1) << "no second offer for the same spell, permanent and Ward";
    // A different spell at the same permanent still gets its own offer.
    CAST_AT(players[0], warden, bolt2);
    EXPECT_EQ(offers(players[1]).size(), 2);
}
