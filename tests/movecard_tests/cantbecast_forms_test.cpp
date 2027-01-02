/** @file cantbecast_forms_test.cpp
 *  @brief CantBeCast statics: remaining Valid, Caster and Condition forms: CantBeCast statics: remaining Valid, Caster
 * and Condition forms Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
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
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::CAST_RESTRICTED) {
                ++castNotices;
            }
        }
    }
    int castNotices = 0;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"handlock", "Name:Hand Lock\nManaCost:1\nTypes:Enchantment\n"
                 "S:Mode$ CantBeCast | ValidCard$ Card.!wasCastFromTheirHand | Caster$ Opponent | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Hand Lock", "main");
    deck.addCard("Hand Lock", "main");
    return deck.writeToString_Native().toStdString();
}

class CantbecastFormsTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

    Response::ResponseCode play(Server_Player *player, const char *fromZone, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(CantbecastFormsTest, OnlyOpponentCastsFromOutsideTheHandAreRefused)
{
    startGame();
    Server_Player *owner = players[(game->turn().getActivePlayer() + 1) % 3];
    Server_Player *other = players[game->turn().getActivePlayer()];
    ASSERT_NE(put(owner, "Hand Lock"), nullptr);
    // The grave card is placed first: put() takes from the hand before the deck.
    Server_Card *graveBear = put(other, "Test Bear", ZoneNames::GRAVE);
    Server_Card *handBear = put(other, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(handBear, nullptr);
    ASSERT_NE(graveBear, nullptr);
    auto *ui = uis[other->getPlayerId()];

    EXPECT_EQ(play(other, ZoneNames::HAND, handBear), Response::RespOk);
    EXPECT_EQ(ui->castNotices, 0);

    EXPECT_EQ(play(other, ZoneNames::GRAVE, graveBear), Response::RespOk); // a manual play is never refused
    EXPECT_EQ(ui->castNotices, 1);
    Command_PayCost pay;
    pay.set_card_id(graveBear->getId());
    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_EQ(other->cmdPayCost(pay, rc, ges), Response::RespContextError);
}

TEST_F(CantbecastFormsTest, AutomationOffRefusesNothing)
{
    startGame(false, false);
    Server_Player *owner = players[(game->turn().getActivePlayer() + 1) % 3];
    Server_Player *other = players[game->turn().getActivePlayer()];
    ASSERT_NE(put(owner, "Hand Lock"), nullptr);
    Server_Card *graveBear = put(other, "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(graveBear, nullptr);
    EXPECT_EQ(play(other, ZoneNames::GRAVE, graveBear), Response::RespOk);
    EXPECT_EQ(uis[other->getPlayerId()]->castNotices, 0);
}

} // namespace
